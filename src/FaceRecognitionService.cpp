/**
 * @file FaceRecognitionService.cpp
 * @brief RKNN 人脸检测 + ArcFace 特征 + SQLite 1:N 比对
 */

#include "FaceRecognitionService.h"
#include "CameraService.h"
#include "FaceRknnEngine.h"

#include <QDateTime>
#include <QDebug>
#include <QDir>
#include <QMetaObject>
#include <QMetaType>
#include <QMutex>
#include <QStandardPaths>
#include <QTimer>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>

#ifdef HAS_OPENCV
#  include <opencv2/imgproc.hpp>
#endif

#ifdef HAS_OPENCV
Q_DECLARE_METATYPE(cv::Mat)
#endif

namespace {

const QString kRknnFaceDetectPath = QStringLiteral("/userdata/yolov8n-face-lindevs.rknn");
const QString kRknnFaceRecPath    = QStringLiteral("/userdata/w600k_r50.rknn");
constexpr int kEnrollFramesNeeded = 4;

#ifdef HAS_OPENCV

cv::Rect2f clampRect2f(const cv::Rect2f &r, float W, float H)
{
    float x = std::max(0.f, std::min(r.x, W - 1.f));
    float y = std::max(0.f, std::min(r.y, H - 1.f));
    float w = std::max(1.f, std::min(r.width, W - x));
    float h = std::max(1.f, std::min(r.height, H - y));
    return {x, y, w, h};
}

bool mapLetterboxToOriginal(const cv::Rect2f &boxLb, float scale, int padX, int padY,
                            int origW, int origH, cv::Rect2f &outOrig)
{
    if (scale <= 1e-6f)
        return false;
    float x1 = (boxLb.x - static_cast<float>(padX)) / scale;
    float y1 = (boxLb.y - static_cast<float>(padY)) / scale;
    float w  = boxLb.width / scale;
    float h  = boxLb.height / scale;
    outOrig = clampRect2f({x1, y1, w, h}, static_cast<float>(origW), static_cast<float>(origH));
    return outOrig.width >= 16.f && outOrig.height >= 16.f;
}

bool mapLetterboxPointsToOriginal(const std::array<cv::Point2f, 5> &ptsLb,
                                  float scale, int padX, int padY,
                                  int origW, int origH,
                                  std::array<cv::Point2f, 5> &outOrig)
{
    if (scale <= 1e-6f)
        return false;
    for (int i = 0; i < 5; ++i) {
        float ox = (ptsLb[i].x - static_cast<float>(padX)) / scale;
        float oy = (ptsLb[i].y - static_cast<float>(padY)) / scale;
        ox       = std::max(0.f, std::min(ox, static_cast<float>(origW - 1)));
        oy       = std::max(0.f, std::min(oy, static_cast<float>(origH - 1)));
        outOrig[i] = {ox, oy};
    }
    return true;
}

bool warpArcFace112(const cv::Mat &bgr, const std::array<cv::Point2f, 5> &kptsOrig, cv::Mat &out112)
{
    const std::vector<cv::Point2f> src = {kptsOrig[0], kptsOrig[1], kptsOrig[2]};
    const std::vector<cv::Point2f> dst = {
        {38.2946f, 51.6963f},
        {73.5318f, 51.5014f},
        {56.0252f, 71.7366f},
    };
    const cv::Mat M = cv::getAffineTransform(src, dst);
    cv::warpAffine(bgr, out112, M, cv::Size(112, 112), cv::INTER_LINEAR, cv::BORDER_CONSTANT,
                   cv::Scalar(0, 0, 0));
    return !out112.empty();
}

bool warpArcFace112(const cv::Mat &bgr, const cv::Rect2f &faceOrig, cv::Mat &out112)
{
    const float x = faceOrig.x;
    const float y = faceOrig.y;
    const float w = faceOrig.width;
    const float h = faceOrig.height;
    const std::array<cv::Point2f, 5> approx = {
        cv::Point2f{x + 0.30f * w, y + 0.36f * h},
        cv::Point2f{x + 0.70f * w, y + 0.36f * h},
        cv::Point2f{x + 0.50f * w, y + 0.56f * h},
        cv::Point2f{x + 0.35f * w, y + 0.70f * h},
        cv::Point2f{x + 0.65f * w, y + 0.70f * h},
    };
    return warpArcFace112(bgr, approx, out112);
}

float matchCosineBest(const std::array<float, 512> &q, const std::vector<FaceGalleryEntry> &gal,
                      int &bestUserId, QString *bestName)
{
    bestUserId = -1;
    float best   = -1.f;
    QString name;
    for (const FaceGalleryEntry &e : gal) {
        float d = 0.f;
        for (int i = 0; i < 512; ++i)
            d += q[i] * e.vec[i];
        if (d > best) {
            best       = d;
            bestUserId = e.userId;
            name       = e.name;
        }
    }
    if (bestName)
        *bestName = name;
    return best;
}

constexpr float kEnrollMinDetScore       = 0.55f;
constexpr float kEnrollMinOrigAreaRatio  = 0.04f;
constexpr float kEnrollMaxOrigAreaRatio  = 0.72f;

bool letterboxFaceOkForEnroll(const cv::Rect2f &boxLb, float score)
{
    const float a = boxLb.width * boxLb.height;
    if (score < kEnrollMinDetScore)
        return false;
    return boxLb.width >= 80.f && boxLb.height >= 80.f && a >= 0.08f * 640.f * 640.f
           && a <= 0.92f * 640.f * 640.f;
}

bool origFaceOkForEnroll(const cv::Rect2f &faceOrig, int frameW, int frameH)
{
    if (frameW < 8 || frameH < 8)
        return false;
    const float ar =
        (faceOrig.width * faceOrig.height) / static_cast<float>(frameW) / static_cast<float>(frameH);
    return faceOrig.width >= 48.f && faceOrig.height >= 48.f && ar >= kEnrollMinOrigAreaRatio
           && ar <= kEnrollMaxOrigAreaRatio;
}

struct DetFaceOut {
    bool                         ok = false;
    QRectF                       normRect;
    cv::Rect2f                   faceOrig;
    std::array<cv::Point2f, 5> kptsOrig{};
    bool                         useLandmarks = false;
};

bool detectFaceInFrame(FaceRknnEngine &rknn, const cv::Mat &bgr, DetFaceOut &out)
{
    out = {};
    if (bgr.empty() || !rknn.ready())
        return false;

    cv::Rect2f boxLb;
    float      detScore    = 0.f;
    float      letterScale = 1.f;
    int        padX = 0, padY = 0;
    std::array<cv::Point2f, 5> kptsLb{};
    if (!rknn.detectBestFace(bgr, boxLb, detScore, letterScale, padX, padY, &kptsLb))
        return false;

    if (!mapLetterboxToOriginal(boxLb, letterScale, padX, padY, bgr.cols, bgr.rows, out.faceOrig))
        return false;

    std::array<cv::Point2f, 5> kptsLbCopy = kptsLb;
    out.useLandmarks =
        mapLetterboxPointsToOriginal(kptsLbCopy, letterScale, padX, padY, bgr.cols, bgr.rows, out.kptsOrig)
        && out.kptsOrig[0].x > 1.f && out.kptsOrig[1].x > out.kptsOrig[0].x;

    out.normRect = QRectF(
        static_cast<double>(out.faceOrig.x) / static_cast<double>(bgr.cols),
        static_cast<double>(out.faceOrig.y) / static_cast<double>(bgr.rows),
        static_cast<double>(out.faceOrig.width) / static_cast<double>(bgr.cols),
        static_cast<double>(out.faceOrig.height) / static_cast<double>(bgr.rows));
    out.ok = out.normRect.width() > 0.01 && out.normRect.height() > 0.01;
    return out.ok;
}

#endif // HAS_OPENCV

} // namespace

// ─────────────────────────────────────────────────────────────────────────────
// InferenceWorker::Impl
// ─────────────────────────────────────────────────────────────────────────────

struct InferenceWorker::Impl {
#ifdef HAS_OPENCV
    FaceRknnEngine rknn;
#endif
    QMutex galleryMutex;
    std::vector<FaceGalleryEntry> gallery;
    std::vector<std::array<float, 512>> enrollBuffer;
};

InferenceWorker::InferenceWorker(QObject *parent)
    : QObject(parent)
    , d(new Impl)
{
#ifdef HAS_OPENCV
    m_verifyDetTimer = new QTimer(this);
    m_verifyDetTimer->setInterval(kVerifyDetectIntervalMs);
    m_verifyDetTimer->setTimerType(Qt::PreciseTimer);
    connect(m_verifyDetTimer, &QTimer::timeout, this, &InferenceWorker::tickVerifyDetect);

    m_verifyRecTimer = new QTimer(this);
    m_verifyRecTimer->setInterval(kVerifyRecIntervalMs);
    m_verifyRecTimer->setTimerType(Qt::PreciseTimer);
    connect(m_verifyRecTimer, &QTimer::timeout, this, &InferenceWorker::tickVerifyRecognize);
#endif
}

InferenceWorker::~InferenceWorker()
{
    delete d;
}

void InferenceWorker::initialize(const QString &detRknnPath, const QString &recRknnPath)
{
#ifdef HAS_OPENCV
    const bool okDet = detRknnPath.isEmpty() ? false : d->rknn.loadDetector(detRknnPath);
    const bool okRec = recRknnPath.isEmpty() ? false : d->rknn.loadRecognizer(recRknnPath);
    qDebug() << "[InferenceWorker] RKNN init det=" << okDet << "rec=" << okRec
             << "detPath=" << detRknnPath << "recPath=" << recRknnPath;
#else
    Q_UNUSED(detRknnPath);
    Q_UNUSED(recRknnPath);
    qWarning() << "[InferenceWorker] Built without OpenCV";
#endif
}

void InferenceWorker::setDetecting(bool detecting)
{
    m_detecting = detecting;
}

void InferenceWorker::setEnrolling(bool enrolling, int faceId)
{
    m_enrolling         = enrolling;
    m_targetFaceId      = faceId;
    m_enrollGoodStreak  = 0;
    m_enrollFinishing   = false;
    d->enrollBuffer.clear();
    m_lastEnrollSampleMs = 0;
}

void InferenceWorker::setVerifying(bool verifying)
{
    m_verifying.store(verifying, std::memory_order_release);
}

bool InferenceWorker::rknnModelsReady() const
{
#ifdef HAS_OPENCV
    return d->rknn.ready();
#else
    return false;
#endif
}

void InferenceWorker::setFaceGallery(std::vector<FaceGalleryEntry> gallery)
{
    QMutexLocker locker(&d->galleryMutex);
    d->gallery = std::move(gallery);
}

void InferenceWorker::preparePassiveDetect()
{
    m_uiSuspend.store(false, std::memory_order_release);
    m_verifyDone.store(false, std::memory_order_release);
    m_passiveDetectOnly.store(true, std::memory_order_release);
    m_verifying.store(false, std::memory_order_release);
#ifdef HAS_OPENCV
    if (m_verifyRecTimer)
        m_verifyRecTimer->stop();
    if (m_verifyDetTimer)
        m_verifyDetTimer->start();
#endif
}

void InferenceWorker::prepareVerify(std::vector<FaceGalleryEntry> gallery)
{
    m_uiSuspend.store(false, std::memory_order_release);
    m_verifyDone.store(false, std::memory_order_release);
    m_passiveDetectOnly.store(false, std::memory_order_release);
    {
        QMutexLocker locker(&m_latestFrameMutex);
        m_latestBgr.release();
    }
    setFaceGallery(std::move(gallery));
    m_verifying.store(true, std::memory_order_release);
#ifdef HAS_OPENCV
    if (m_verifyDetTimer)
        m_verifyDetTimer->start();
    if (m_verifyRecTimer)
        m_verifyRecTimer->stop();
#endif
}

void InferenceWorker::prepareEnroll(int faceId)
{
    m_uiSuspend.store(false, std::memory_order_release);
    m_detecting = true;
    setEnrolling(true, faceId);
}

void InferenceWorker::applyUiSuspend()
{
    m_uiSuspend.store(true, std::memory_order_release);
    m_detecting        = false;
    m_enrolling        = false;
    m_enrollFinishing  = false;
    m_enrollGoodStreak = 0;
    m_verifying.store(false, std::memory_order_release);
    m_passiveDetectOnly.store(false, std::memory_order_release);
    d->enrollBuffer.clear();
    m_lastEnrollSampleMs = 0;
    m_verifyDone.store(false, std::memory_order_release);
#ifdef HAS_OPENCV
    if (m_verifyDetTimer)
        m_verifyDetTimer->stop();
    if (m_verifyRecTimer)
        m_verifyRecTimer->stop();
    QMutexLocker locker(&m_latestFrameMutex);
    m_latestBgr.release();
#endif
}

void InferenceWorker::clearUiSuspend()
{
    m_uiSuspend.store(false, std::memory_order_release);
}

void InferenceWorker::markVerifyDone()
{
    m_verifyDone.store(true, std::memory_order_release);
#ifdef HAS_OPENCV
    if (m_verifyDetTimer)
        m_verifyDetTimer->stop();
    if (m_verifyRecTimer)
        m_verifyRecTimer->stop();
#endif
}

#ifdef HAS_OPENCV
void InferenceWorker::pushLatestFrame(const cv::Mat &bgrFrame)
{
    if (m_uiSuspend.load(std::memory_order_acquire) || bgrFrame.empty())
        return;
    QMutexLocker locker(&m_latestFrameMutex);
    m_latestBgr = bgrFrame.clone();
}

cv::Mat InferenceWorker::copyLatestFrame() const
{
    QMutexLocker locker(&m_latestFrameMutex);
    return m_latestBgr.empty() ? cv::Mat() : m_latestBgr.clone();
}

void InferenceWorker::tickVerifyDetect()
{
    if (m_uiSuspend.load(std::memory_order_acquire)
        || m_verifyDone.load(std::memory_order_acquire))
        return;

    const bool passiveOnly = m_passiveDetectOnly.load(std::memory_order_acquire);
    const bool verifying   = m_verifying.load(std::memory_order_acquire);
    if (!passiveOnly && !verifying)
        return;

    const cv::Mat frame = copyLatestFrame();
    if (frame.empty() || !d->rknn.ready()) {
        emit faceNotDetected();
        return;
    }

    DetFaceOut det;
    if (!detectFaceInFrame(d->rknn, frame, det)) {
        emit faceNotDetected();
        return;
    }
    emit faceDetected(det.normRect);

    if (passiveOnly && !verifying)
        return;

    cv::Mat aligned112;
    bool    useLm = det.useLandmarks;
    if (useLm) {
        if (!warpArcFace112(frame, det.kptsOrig, aligned112))
            useLm = false;
    }
    if (!useLm && !warpArcFace112(frame, det.faceOrig, aligned112))
        return;

    std::array<float, 512> emb{};
    if (!d->rknn.extractEmbedding(aligned112, emb))
        return;

    std::vector<FaceGalleryEntry> galCopy;
    {
        QMutexLocker locker(&d->galleryMutex);
        galCopy = d->gallery;
    }
    if (galCopy.empty()) {
        emit verifyResult(-1, 0.0);
        return;
    }

    int     bestUser = -1;
    QString bestName;
    float   sim = matchCosineBest(emb, galCopy, bestUser, &bestName);
    Q_UNUSED(bestName);
    constexpr float kUnknownCosine = 0.28f;
    if (sim < kUnknownCosine)
        bestUser = -1;
    emit verifyResult(bestUser, static_cast<double>(sim));
}

void InferenceWorker::tickVerifyRecognize()
{
  // 保留槽：识别已合并到 tickVerifyDetect（2s 周期）
}

void InferenceWorker::onFrameReceived(const cv::Mat &bgrFrame)
{
    if (m_uiSuspend.load(std::memory_order_acquire))
        return;

    const bool verifying = m_verifying.load(std::memory_order_acquire);
    if (verifying && !m_enrolling) {
        pushLatestFrame(bgrFrame);
        return;
    }

    if (!m_detecting && !m_enrolling && !verifying)
        return;
    if (bgrFrame.empty())
        return;

    const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
    if (nowMs - m_lastInferMs < kInferIntervalMs)
        return;
    m_lastInferMs = nowMs;

    if (!d->rknn.ready()) {
        emit faceNotDetected();
        return;
    }

    if (m_enrolling && m_enrollFinishing)
        return;

    cv::Rect2f boxLb;
    float detScore = 0.f;
    float letterScale = 1.f;
    int padX = 0, padY = 0;
    std::array<cv::Point2f, 5> kptsLb{};
    const bool detOk =
        d->rknn.detectBestFace(bgrFrame, boxLb, detScore, letterScale, padX, padY, &kptsLb);
    if (!detOk) {
        if (m_enrolling)
            m_enrollGoodStreak = 0;
        emit faceNotDetected();
        return;
    }

    cv::Rect2f faceOrig;
    if (!mapLetterboxToOriginal(boxLb, letterScale, padX, padY, bgrFrame.cols, bgrFrame.rows, faceOrig)) {
        if (m_enrolling)
            m_enrollGoodStreak = 0;
        emit faceNotDetected();
        return;
    }

    if (m_enrolling) {
        if (!letterboxFaceOkForEnroll(boxLb, detScore) || !origFaceOkForEnroll(faceOrig, bgrFrame.cols, bgrFrame.rows)) {
            m_enrollGoodStreak = 0;
            emit faceNotDetected();
            return;
        }
        m_enrollGoodStreak++;
        if (d->enrollBuffer.empty() && m_enrollGoodStreak < kEnrollStableFramesNeeded) {
            emit faceNotDetected();
            return;
        }
    }

    std::array<cv::Point2f, 5> kptsOrig{};
    bool useDetLandmarks =
        mapLetterboxPointsToOriginal(kptsLb, letterScale, padX, padY, bgrFrame.cols, bgrFrame.rows, kptsOrig)
        && kptsOrig[0].x > 1.f && kptsOrig[1].x > kptsOrig[0].x;

    const QRectF normRect(
        static_cast<double>(faceOrig.x) / static_cast<double>(bgrFrame.cols),
        static_cast<double>(faceOrig.y) / static_cast<double>(bgrFrame.rows),
        static_cast<double>(faceOrig.width) / static_cast<double>(bgrFrame.cols),
        static_cast<double>(faceOrig.height) / static_cast<double>(bgrFrame.rows));

    if (!m_enrolling)
        emit faceDetected(normRect);

    if (m_enrolling) {
        if (!d->enrollBuffer.empty()
            && (nowMs - m_lastEnrollSampleMs) < kEnrollMinIntervalMs) {
            return;
        }
    }

    cv::Mat aligned112;
    if (useDetLandmarks) {
        if (!warpArcFace112(bgrFrame, kptsOrig, aligned112))
            useDetLandmarks = false;
    }
    if (!useDetLandmarks && !warpArcFace112(bgrFrame, faceOrig, aligned112)) {
        emit faceNotDetected();
        return;
    }

    std::array<float, 512> emb{};
    if (!d->rknn.extractEmbedding(aligned112, emb)) {
        emit faceNotDetected();
        return;
    }

    if (m_enrolling) {
        m_lastEnrollSampleMs = nowMs;
        d->enrollBuffer.push_back(emb);
        emit enrollProgress(static_cast<int>(d->enrollBuffer.size()), kEnrollFramesNeeded);
        if (static_cast<int>(d->enrollBuffer.size()) >= kEnrollFramesNeeded) {
            if (m_enrollFinishing)
                return;
            if (!m_enrolling) {
                d->enrollBuffer.clear();
                return;
            }
            m_enrollFinishing = true;

            std::array<float, 512> mean{};
            for (const auto &e : d->enrollBuffer) {
                for (int i = 0; i < 512; ++i)
                    mean[i] += e[i];
            }
            const float invn = 1.f / static_cast<float>(d->enrollBuffer.size());
            for (float &v : mean)
                v *= invn;
            double s2 = 0.0;
            for (float v : mean)
                s2 += static_cast<double>(v) * static_cast<double>(v);
            const float invl2 = static_cast<float>(1.0 / (std::sqrt(s2) + 1e-6));
            for (float &v : mean)
                v *= invl2;

            QByteArray bytes;
            bytes.resize(512 * static_cast<int>(sizeof(float)));
            std::memcpy(bytes.data(), mean.data(), bytes.size());

            d->enrollBuffer.clear();
            m_enrollGoodStreak = 0;
            const int        faceSlot  = m_targetFaceId;
            const QByteArray embCopy   = bytes;
            qDebug() << "[InferenceWorker] enroll" << kEnrollFramesNeeded << "/" << kEnrollFramesNeeded
                     << "done slot=" << faceSlot << "bytes=" << embCopy.size();
            QMetaObject::invokeMethod(
                this,
                [this, faceSlot, embCopy]() { emit enrollDone(faceSlot, embCopy); },
                Qt::QueuedConnection);
        }
        return;
    }
}
#endif

// ─────────────────────────────────────────────────────────────────────────────
// FaceRecognitionService
// ─────────────────────────────────────────────────────────────────────────────

int FaceRecognitionService::enrollFrameCount() const
{
    return kEnrollFramesNeeded;
}

FaceRecognitionService::FaceRecognitionService(QObject *parent)
    : QObject(parent)
{
    qRegisterMetaType<std::vector<FaceGalleryEntry>>("std::vector<FaceGalleryEntry>");
#ifdef HAS_OPENCV
    qRegisterMetaType<cv::Mat>("cv::Mat");
#endif

    m_workerThread = new QThread(this);
    m_workerThread->setObjectName("FaceInferenceThread");
    m_worker = new InferenceWorker;
    m_worker->moveToThread(m_workerThread);

    connect(m_worker, &InferenceWorker::faceDetected, this,
            &FaceRecognitionService::onWorkerFaceDetected, Qt::QueuedConnection);
    connect(m_worker, &InferenceWorker::faceNotDetected, this,
            &FaceRecognitionService::onWorkerFaceNotDetected, Qt::QueuedConnection);
    connect(m_worker, &InferenceWorker::enrollProgress, this,
            &FaceRecognitionService::onWorkerEnrollProgress, Qt::QueuedConnection);
    connect(m_worker, &InferenceWorker::enrollDone, this,
            &FaceRecognitionService::onWorkerEnrollDone, Qt::QueuedConnection);
    connect(m_worker, &InferenceWorker::verifyResult, this,
            &FaceRecognitionService::onWorkerVerifyResult, Qt::QueuedConnection);

    connect(m_workerThread, &QThread::finished, m_worker, &QObject::deleteLater);
    m_workerThread->start();

    QMetaObject::invokeMethod(m_worker, "initialize", Qt::QueuedConnection,
                              Q_ARG(QString, kRknnFaceDetectPath), Q_ARG(QString, kRknnFaceRecPath));

    qDebug() << "[FaceRecognitionService] Started worker; det=" << kRknnFaceDetectPath
             << "rec=" << kRknnFaceRecPath;
}

FaceRecognitionService::~FaceRecognitionService()
{
    stopDetection();
    m_workerThread->quit();
    m_workerThread->wait(3000);
}

QString FaceRecognitionService::storagePath() const
{
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    QDir().mkpath(dir);
    return dir;
}

void FaceRecognitionService::setCameraService(QObject *service)
{
    m_camera = qobject_cast<CameraService *>(service);
    if (!m_camera)
        qWarning() << "[FaceRecognitionService] Invalid camera service";
}

void FaceRecognitionService::setUserService(QObject *service)
{
    m_users = qobject_cast<UserService *>(service);
    if (!m_users)
        qWarning() << "[FaceRecognitionService] Invalid user service";
}

void FaceRecognitionService::startDetection()
{
    if (m_detecting)
        return;
    m_detecting = true;
    QMetaObject::invokeMethod(m_worker, "setDetecting", Qt::QueuedConnection, Q_ARG(bool, true));
#ifdef HAS_OPENCV
    if (m_camera && !m_cameraFrameConnection) {
        m_cameraFrameConnection = connect(m_camera, &CameraService::frameReady, this,
                                          &FaceRecognitionService::deliverCameraFrame,
                                          Qt::QueuedConnection);
        qDebug() << "[FaceRecognitionService] frameReady → worker connected";
    }
#endif
    emit detectingChanged();
    setStatus(QStringLiteral("人脸检测中..."));
}

#ifdef HAS_OPENCV
void FaceRecognitionService::deliverCameraFrame(const cv::Mat &frame)
{
    if (!m_detecting && !m_enrolling && !m_verifying && !m_passiveWatch)
        return;
    if ((m_verifying || m_passiveWatch) && !m_enrolling) {
        QMetaObject::invokeMethod(m_worker, "pushLatestFrame", Qt::QueuedConnection,
                                  Q_ARG(cv::Mat, frame.clone()));
        return;
    }
    QMetaObject::invokeMethod(m_worker, "onFrameReceived", Qt::QueuedConnection,
                              Q_ARG(cv::Mat, frame.clone()));
}
#endif

void FaceRecognitionService::shutdownFacePipeline(bool clearStatusText, bool blockWorker)
{
#ifdef HAS_OPENCV
    if (m_cameraFrameConnection) {
        QObject::disconnect(m_cameraFrameConnection);
        m_cameraFrameConnection = {};
        qDebug() << "[FaceRecognitionService] frameReady → worker disconnected";
    }
#endif
    const Qt::ConnectionType workerSync =
        blockWorker ? Qt::BlockingQueuedConnection : Qt::QueuedConnection;
    QMetaObject::invokeMethod(m_worker, "applyUiSuspend", workerSync);

    const bool wasDetecting = m_detecting;
    m_detecting = false;
    QMetaObject::invokeMethod(m_worker, "setDetecting", Qt::QueuedConnection, Q_ARG(bool, false));
    if (wasDetecting)
        emit detectingChanged();
    m_faceRect = {};
    emit faceRectChanged();
    if (clearStatusText)
        setStatus(QString());
}

void FaceRecognitionService::stopVerifyInference()
{
#ifdef HAS_OPENCV
    if (m_cameraFrameConnection) {
        QObject::disconnect(m_cameraFrameConnection);
        m_cameraFrameConnection = {};
        qDebug() << "[FaceRecognitionService] verify done → frameReady disconnected";
    }
#endif
    const bool wasDetecting = m_detecting;
    m_detecting             = false;
    if (wasDetecting)
        emit detectingChanged();
    QMetaObject::invokeMethod(m_worker, "applyUiSuspend", Qt::QueuedConnection);
    QMetaObject::invokeMethod(m_worker, "setDetecting", Qt::QueuedConnection, Q_ARG(bool, false));
}

void FaceRecognitionService::clearVerifyResultHud()
{
    clearVerifyPreview();
    if (m_faceRect.isValid()) {
        m_faceRect = {};
        emit faceRectChanged();
    }
}

void FaceRecognitionService::stopDetection(bool clearStatusText)
{
    shutdownFacePipeline(clearStatusText, false);
}

void FaceRecognitionService::setFaceInView(bool inView)
{
    if (m_faceInView == inView)
        return;
    m_faceInView = inView;
    emit faceInViewChanged();
}

void FaceRecognitionService::beginPassiveDetectOnly()
{
    if (!m_camera || !m_worker->rknnModelsReady())
        return;
    QMetaObject::invokeMethod(m_worker, "preparePassiveDetect", Qt::QueuedConnection);
    if (!m_detecting)
        startDetection();
}

void FaceRecognitionService::suspendForUserManagement()
{
    m_passiveWatchPaused = true;
    setFaceInView(false);
    if (m_verifying) {
        m_verifying = false;
        QMetaObject::invokeMethod(m_worker, "setVerifying", Qt::QueuedConnection, Q_ARG(bool, false));
        emit verifyingChanged();
    }
    if (m_enrolling) {
        m_acceptEnrollResult    = false;
        m_enrolling             = false;
        m_enrollProgressCurrent = 0;
        QMetaObject::invokeMethod(m_worker, "applyUiSuspend", Qt::QueuedConnection);
        emit enrollingChanged();
    }
    clearVerifyPreview();
    stopDetection(true);
}

void FaceRecognitionService::startEnroll(int faceId)
{
    if (!m_camera) {
        emit enrollFailed(QStringLiteral("摄像头未初始化"));
        return;
    }
    if (!m_worker->rknnModelsReady()) {
        emit enrollFailed(QStringLiteral("RKNN 模型未就绪，请检查 .rknn 路径"));
        return;
    }
    m_targetFaceId          = faceId;
    m_enrollUserId          = faceId;
    m_enrollFaceSlot        = faceId;
    m_enrollProgressCurrent = 0;
    m_acceptEnrollResult    = true;
    m_enrolling             = true;
    emit enrollingChanged();
    setStatus(QStringLiteral("请正对摄像头（需稳定检测到人脸）"));
    QMetaObject::invokeMethod(m_worker, "prepareEnroll", Qt::QueuedConnection, Q_ARG(int, faceId));
    if (!m_detecting)
        startDetection();
    qDebug() << "[FaceRecognitionService] startEnroll userId=" << faceId;
}

void FaceRecognitionService::cancelEnroll()
{
    const bool wasEnrolling = m_enrolling;
    m_acceptEnrollResult    = false;
    m_enrolling             = false;
    m_enrollProgressCurrent = 0;
    QMetaObject::invokeMethod(m_worker, "applyUiSuspend", Qt::QueuedConnection);
    if (wasEnrolling)
        emit enrollingChanged();
    setStatus(QStringLiteral("录入已取消"));
    if (!m_verifying)
        shutdownFacePipeline(false, false);
    qDebug() << "[FaceRecognitionService] cancelEnroll (worker suspended until next face op)";
}

bool FaceRecognitionService::beginVerifyPipeline()
{
    if (!m_camera) {
        emit verifyFailed(QStringLiteral("摄像头未初始化"));
        return false;
    }
    if (!m_users || !m_users->hasFaceEmbeddings()) {
        if (!m_passiveWatch)
            emit verifyFailed(QStringLiteral("人脸库为空，请先录入人脸"));
        return false;
    }
    if (!m_worker->rknnModelsReady()) {
        if (!m_passiveWatch)
            emit verifyFailed(QStringLiteral("RKNN 模型未就绪"));
        return false;
    }
    std::vector<FaceGalleryEntry> gal;
    m_users->loadFaceGallery(gal);
    if (gal.empty()) {
        if (!m_passiveWatch)
            emit verifyFailed(QStringLiteral("人脸库为空（无有效向量）"));
        return false;
    }
    clearVerifyPreview();
    m_verifying = true;
    QMetaObject::invokeMethod(m_worker, "prepareVerify", Qt::QueuedConnection,
                              Q_ARG(std::vector<FaceGalleryEntry>, gal));
    emit verifyingChanged();
    setStatus(QStringLiteral("请面对摄像头进行验证..."));
    if (!m_detecting)
        startDetection();
    return true;
}

void FaceRecognitionService::startVerify()
{
    if (!beginVerifyPipeline())
        return;
}

void FaceRecognitionService::startPassiveWatch()
{
    if (m_passiveWatch && !m_passiveWatchPaused)
        return;
    m_passiveWatch       = true;
    m_passiveWatchPaused = false;
    setFaceInView(false);
    emit passiveWatchChanged();
    beginPassiveDetectOnly();
    qDebug() << "[FaceRecognitionService] passive watch: 2s detect, verify on face";
}

void FaceRecognitionService::stopPassiveWatch()
{
    if (!m_passiveWatch)
        return;
    m_passiveWatch = false;
    emit passiveWatchChanged();
    if (m_verifying && !m_enrolling)
        cancelVerify();
}

void FaceRecognitionService::resumePassiveWatch()
{
    if (!m_passiveWatch) {
        startPassiveWatch();
        return;
    }
    m_passiveWatchPaused = false;
    if (!m_enrolling && !m_verifying)
        beginPassiveDetectOnly();
}

void FaceRecognitionService::schedulePassiveWatchRestart(int delayMs)
{
    if (!m_passiveWatch || m_passiveWatchPaused || m_enrolling)
        return;
    QTimer::singleShot(delayMs, this, [this]() {
        if (!m_passiveWatch || m_passiveWatchPaused || m_enrolling)
            return;
        qDebug() << "[FaceRecognitionService] passive detect restart";
        setFaceInView(false);
        if (m_verifying) {
            m_verifying = false;
            emit verifyingChanged();
        }
        stopVerifyInference();
        beginPassiveDetectOnly();
    });
}

void FaceRecognitionService::cancelVerify()
{
    if (!m_verifying)
        return;
    m_verifying = false;
    QMetaObject::invokeMethod(m_worker, "setVerifying", Qt::QueuedConnection, Q_ARG(bool, false));
    emit verifyingChanged();
    clearVerifyResultHud();
    if (m_passiveWatch && !m_enrolling) {
        setStatus(QString());
        beginPassiveDetectOnly();
        return;
    }
    if (!m_enrolling)
        stopDetection(false);
    setStatus(QStringLiteral("验证已取消"));
}

void FaceRecognitionService::onWorkerFaceDetected(const QRectF &rect)
{
    if (m_passiveWatch && !m_enrolling) {
        setFaceInView(true);
        m_faceRect = rect;
        emit faceRectChanged();
        if (!m_verifying)
            beginVerifyPipeline();
        return;
    }

    if (!m_verifying && !m_verifyPreviewPass)
        return;

    m_faceRect = rect;
    emit faceRectChanged();
    emit faceDetected(rect);
}

void FaceRecognitionService::onWorkerFaceNotDetected()
{
    if (m_passiveWatch && !m_enrolling) {
        setFaceInView(false);
        if (m_faceRect.isValid()) {
            m_faceRect = {};
            emit faceRectChanged();
        }
        if (m_verifying)
            cancelVerify();
        return;
    }

    if (m_faceRect.isValid()) {
        m_faceRect = {};
        emit faceRectChanged();
    }
    if (m_verifying) {
        clearVerifyPreview();
        return;
    }
    if (m_enrolling) {
        const int cur = m_enrollProgressCurrent;
        const int tot = enrollFrameCount();
        if (cur <= 0)
            setStatus(QStringLiteral("请正对摄像头（需稳定检测到人脸）"));
        else
            setStatus(QStringLiteral("采集中 %1/%2 — 请保持正对").arg(cur).arg(tot));
    }
}

void FaceRecognitionService::onWorkerEnrollProgress(int current, int total)
{
    m_enrollProgressCurrent = current;
    setStatus(QStringLiteral("采集中 %1/%2").arg(current).arg(total));
    emit enrollProgress(current, total);
}

void FaceRecognitionService::onWorkerEnrollDone(int faceId, const QByteArray &embedding)
{
    qDebug() << "[FaceRecognitionService] onWorkerEnrollDone slot=" << faceId
             << "embBytes=" << embedding.size() << "accept=" << m_acceptEnrollResult;
    QMetaObject::invokeMethod(m_worker, "setEnrolling", Qt::QueuedConnection,
                              Q_ARG(bool, false), Q_ARG(int, 0));

    if (!m_acceptEnrollResult) {
        qDebug() << "[FaceRecognitionService] ignore stale enrollDone (canceled)";
        return;
    }

    if (faceId < 0 || embedding.isEmpty()) {
        m_enrolling = false;
        emit enrollingChanged();
        if (!m_verifying)
            shutdownFacePipeline(false, false);
        emit enrollFailed(QStringLiteral("人脸特征提取失败"));
        setStatus(QStringLiteral("录入失败"));
        return;
    }

    const int uidCopy  = m_enrollUserId;
    const int slotCopy = m_enrollFaceSlot;
    QMetaObject::invokeMethod(this,
                              "finalizeFaceEnroll",
                              Qt::QueuedConnection,
                              Q_ARG(int, faceId),
                              Q_ARG(QByteArray, embedding),
                              Q_ARG(int, uidCopy),
                              Q_ARG(int, slotCopy));
}

void FaceRecognitionService::finalizeFaceEnroll(int faceId, QByteArray embedding, int userId, int faceSlot)
{
    if (!m_acceptEnrollResult) {
        qDebug() << "[FaceRecognitionService] finalizeFaceEnroll skipped (canceled)";
        return;
    }
    qDebug() << "[FaceRecognitionService] finalizeFaceEnroll userId=" << userId << "slot=" << faceSlot;
    m_enrolling             = false;
    m_enrollProgressCurrent = 0;
    emit enrollingChanged();
    m_faceRect = {};
    emit faceRectChanged();

    setStatus(QStringLiteral("人脸录入成功 #%1").arg(faceId));
    emit enrollSuccess(faceId);

    const QByteArray embCopy = embedding;
    QTimer::singleShot(700, this, [this, userId, faceSlot, embCopy]() {
        qDebug() << "[FaceRecognitionService] enroll persist timer fired userId=" << userId
                 << "slot=" << faceSlot;
        if (m_users) {
            const bool ok = m_users->upsertUserFaceEmbedding(userId, faceSlot, embCopy);
            qDebug() << "[FaceRecognitionService] upsert embedding ok=" << ok;
        }
        if (!m_verifying && !m_enrolling)
            shutdownFacePipeline(false, false);
        qDebug() << "[FaceRecognitionService] enrollUiFinishRequested userId=" << userId;
        emit enrollUiFinishRequested();
    });
}

void FaceRecognitionService::onWorkerVerifyResult(int userId, double similarity)
{
    if (!m_verifying)
        return;

    QString matchedName;
    if (userId >= 0 && m_users)
        matchedName = m_users->getUser(userId).value(QStringLiteral("name")).toString();

    const float simf = static_cast<float>(similarity);
    const bool framePass =
        (userId >= 0 && simf >= static_cast<float>(kMinVerifyCosine) && simf >= static_cast<float>(kMinVerifyMatchScore));

    if (framePass) {
        setVerifyPreview(userId, matchedName, similarity, static_cast<double>(simf), true, 1);
        setStatus(QStringLiteral("验证通过"));
        qDebug() << "[FaceRecognitionService] verify pass userId=" << userId << "sim=" << similarity;

        QMetaObject::invokeMethod(m_worker, "markVerifyDone", Qt::QueuedConnection);
        m_verifying = false;
        emit verifyingChanged();
        if (!m_enrolling)
            stopVerifyInference();

        // 勿在此处 setFaceInView(false)，否则 QML 会立刻关掉成功浮层
        emit verifySuccess(userId, similarity);
        if (m_passiveWatch)
            schedulePassiveWatchRestart(8000);
    } else {
        setVerifyPreview(-1, QStringLiteral("未知人员"), similarity, static_cast<double>(simf), false, 0);
        qDebug() << "[FaceRecognitionService] verify unknown sim=" << similarity;
        if (!m_passiveWatch)
            setStatus(QStringLiteral("未知人员"));
        else
            schedulePassiveWatchRestart(2000);
    }
}

void FaceRecognitionService::setStatus(const QString &text)
{
    if (m_statusText != text) {
        m_statusText = text;
        emit statusTextChanged();
    }
}

void FaceRecognitionService::clearVerifyPreview()
{
    if (m_verifyPreviewSimilarity < 0.0 && m_verifyPreviewUserId < 0)
        return;
    m_verifyPreviewUserId       = -1;
    m_verifyPreviewMatchedName.clear();
    m_verifyPreviewMatchScore   = 0.0;
    m_verifyPreviewSimilarity   = -1.0;
    m_verifyPreviewPass         = false;
    m_verifyPreviewStreak       = 0;
    emit verifyPreviewChanged();
}

void FaceRecognitionService::setVerifyPreview(int userId, const QString &matchedName, double similarity,
                                              double matchScore, bool pass, int streakCount)
{
    if (m_verifyPreviewUserId == userId
        && m_verifyPreviewMatchedName == matchedName
        && std::fabs(m_verifyPreviewSimilarity - similarity) < 0.02
        && m_verifyPreviewPass == pass && m_verifyPreviewStreak == streakCount) {
        return;
    }
    m_verifyPreviewUserId       = userId;
    m_verifyPreviewMatchedName  = matchedName;
    m_verifyPreviewSimilarity   = similarity;
    m_verifyPreviewMatchScore   = matchScore;
    m_verifyPreviewPass         = pass;
    m_verifyPreviewStreak       = streakCount;
    emit verifyPreviewChanged();
}
