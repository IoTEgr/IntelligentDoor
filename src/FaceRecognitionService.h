#ifndef FACERECOGNITIONSERVICE_H
#define FACERECOGNITIONSERVICE_H

/**
 * @file FaceRecognitionService.h
 * @brief 人脸识别 —— GStreamer 帧 → OpenCV → RKNN（YOLOv8n-face + w600k_r50）→ SQLite 向量 1:N
 *
 * 流水线：检测（无人脸即返回）→ 仿射对齐 112×112 → ArcFace 512 维 → CPU 余弦相似度比对
 * 录入：多帧特征均值 + L2 归一化后 upsert 至 user_faces.embedding。
 */

#include <atomic>
#include <vector>

#include <QMetaObject>
#include <QObject>
#include <QThread>
#include <QTimer>
#include <QMutex>
#include <QRectF>
#include <QVariantMap>
#include <QString>

#ifdef HAS_OPENCV
#  include <opencv2/core/mat.hpp>
#endif

#include "UserService.h"

class CameraService;

class InferenceWorker : public QObject
{
    Q_OBJECT

public:
    explicit InferenceWorker(QObject *parent = nullptr);
    ~InferenceWorker() override;

    Q_INVOKABLE void initialize(const QString &detRknnPath, const QString &recRknnPath);

    bool rknnModelsReady() const;

public slots:
    void setEnrolling(bool enrolling, int faceId);
    void setVerifying(bool verifying);
    void setDetecting(bool detecting);
    void setFaceGallery(std::vector<FaceGalleryEntry> gallery);
    void prepareVerify(std::vector<FaceGalleryEntry> gallery);
    void preparePassiveDetect();
    void prepareEnroll(int faceId);
    void applyUiSuspend();
    void clearUiSuspend();
    void markVerifyDone();
#ifdef HAS_OPENCV
    void onFrameReceived(const cv::Mat &bgrFrame);
    void pushLatestFrame(const cv::Mat &bgrFrame);
    void tickVerifyDetect();
    void tickVerifyRecognize();
#endif

signals:
    void faceDetected(const QRectF &normalizedRect);
    void faceNotDetected();
    void enrollProgress(int current, int total);
    /// faceId 为录入目标槽位；embedding 为 2048 字节 float×512，失败时 faceId<0 或 embedding 空
    void enrollDone(int faceId, const QByteArray &embedding);
    /// userId：最佳匹配用户（余弦相似度最高），无有效匹配时为 -1；similarity 为 0~1
    void verifyResult(int userId, double similarity);

private:
    struct Impl;
    Impl *d = nullptr;

    bool m_detecting  = false;
    bool m_enrolling  = false;
    std::atomic<bool> m_verifying{false};
    std::atomic<bool> m_uiSuspend{false};
    int m_targetFaceId = 0;

    static constexpr int kInferIntervalMs            = 66;
    static constexpr int kVerifyDetectIntervalMs     = 2000;
    static constexpr int kVerifyRecIntervalMs        = 200;
    static constexpr int kEnrollMinIntervalMs        = 380;
    static constexpr int kEnrollStableFramesNeeded   = 2;
    qint64 m_lastInferMs         = 0;
    qint64 m_lastEnrollSampleMs  = 0;
    int    m_enrollGoodStreak    = 0;
    bool   m_enrollFinishing     = false;
    std::atomic<bool> m_verifyDone{false};
    std::atomic<bool> m_passiveDetectOnly{false};

#ifdef HAS_OPENCV
    QTimer *m_verifyDetTimer  = nullptr;
    QTimer *m_verifyRecTimer  = nullptr;
    mutable QMutex m_latestFrameMutex;
    cv::Mat        m_latestBgr;
    cv::Mat        copyLatestFrame() const;
#endif
};

class FaceRecognitionService : public QObject
{
    Q_OBJECT

    Q_PROPERTY(bool    detecting   READ detecting   NOTIFY detectingChanged)
    Q_PROPERTY(bool    enrolling   READ enrolling   NOTIFY enrollingChanged)
    Q_PROPERTY(bool    verifying   READ verifying   NOTIFY verifyingChanged)
    Q_PROPERTY(bool    passiveWatch READ passiveWatch NOTIFY passiveWatchChanged)
    Q_PROPERTY(bool    faceInView READ faceInView NOTIFY faceInViewChanged)
    Q_PROPERTY(QString statusText  READ statusText  NOTIFY statusTextChanged)
    Q_PROPERTY(QRectF  faceRect    READ faceRect    NOTIFY faceRectChanged)
    Q_PROPERTY(int     verifyPreviewUserId READ verifyPreviewUserId NOTIFY verifyPreviewChanged)
    Q_PROPERTY(QString verifyPreviewMatchedName READ verifyPreviewMatchedName NOTIFY verifyPreviewChanged)
    Q_PROPERTY(double  verifyPreviewMatchScore READ verifyPreviewMatchScore NOTIFY verifyPreviewChanged)
    Q_PROPERTY(double  verifyPreviewSimilarity READ verifyPreviewSimilarity NOTIFY verifyPreviewChanged)
    Q_PROPERTY(bool    verifyPreviewPass READ verifyPreviewPass NOTIFY verifyPreviewChanged)
    Q_PROPERTY(int     verifyPreviewStreak READ verifyPreviewStreak NOTIFY verifyPreviewChanged)
    Q_PROPERTY(int     verifyPassStreakNeeded READ verifyPassStreakNeeded CONSTANT)
    Q_PROPERTY(int     enrollFrameCount READ enrollFrameCount CONSTANT)

public:
    explicit FaceRecognitionService(QObject *parent = nullptr);
    ~FaceRecognitionService() override;

    bool    detecting()  const { return m_detecting; }
    bool    enrolling()  const { return m_enrolling; }
    bool    verifying()  const { return m_verifying; }
    bool    passiveWatch() const { return m_passiveWatch; }
    bool    faceInView() const { return m_faceInView; }
    QString statusText() const { return m_statusText; }
    QRectF  faceRect()   const { return m_faceRect; }
    int     verifyPreviewUserId() const { return m_verifyPreviewUserId; }
    QString verifyPreviewMatchedName() const { return m_verifyPreviewMatchedName; }
    double  verifyPreviewMatchScore() const { return m_verifyPreviewMatchScore; }
    double  verifyPreviewSimilarity() const { return m_verifyPreviewSimilarity; }
    bool    verifyPreviewPass() const { return m_verifyPreviewPass; }
    int     verifyPreviewStreak() const { return m_verifyPreviewStreak; }
    int     verifyPassStreakNeeded() const { return kVerifyPassStreakNeeded; }
    int     enrollFrameCount() const;

    Q_INVOKABLE void setCameraService(QObject *service);
    Q_INVOKABLE void setUserService(QObject *service);

    Q_INVOKABLE void startDetection();
    Q_INVOKABLE void stopDetection(bool clearStatusText = true);

    Q_INVOKABLE void startEnroll(int faceId);
    Q_INVOKABLE void cancelEnroll();

    Q_INVOKABLE void startVerify();
    Q_INVOKABLE void cancelVerify();
    /// 启动后每 2s YOLO 检测，检测到人脸即 1:N 识别（被动开锁）
    Q_INVOKABLE void startPassiveWatch();
    Q_INVOKABLE void stopPassiveWatch();
    Q_INVOKABLE void resumePassiveWatch();
    /// 验证结束关浮层后清除绿框/姓名 HUD
    Q_INVOKABLE void clearVerifyResultHud();
    /// 打开用户管理/列表时调用：断开摄像头帧并挂起推理线程，避免误识别与 NPU 异常
    Q_INVOKABLE void suspendForUserManagement();

signals:
    void detectingChanged();
    void enrollingChanged();
    void verifyingChanged();
    void passiveWatchChanged();
    void faceInViewChanged();
    void statusTextChanged();
    void faceRectChanged();
    void verifyPreviewChanged();

    void faceDetected(const QRectF &rect);
    void enrollProgress(int current, int total);
    void enrollSuccess(int faceId);
    /// 录入 UI 应收尾（关浮层、回用户管理）；由 C++ 定时器在写库后发出，避免 upsert 阻塞 QML Timer
    void enrollUiFinishRequested();
    void enrollFailed(const QString &reason);
    /// 首参数为匹配到的 userId（非 LBPH face 标签）
    void verifySuccess(int userId, double similarity);
    void verifyFailed(const QString &reason);

private slots:
    void deliverCameraFrame(const cv::Mat &frame);
    void onWorkerFaceDetected(const QRectF &rect);
    void onWorkerFaceNotDetected();
    void onWorkerEnrollProgress(int current, int total);
    void onWorkerEnrollDone(int faceId, const QByteArray &embedding);
    void onWorkerVerifyResult(int userId, double similarity);
    void finalizeFaceEnroll(int faceId, QByteArray embedding, int userId, int faceSlot);

private:
    void setFaceInView(bool inView);
    void setStatus(const QString &text);
    QString storagePath() const;
    /// 先断开 frameReady，再阻塞等待 worker 挂起，避免录入/验证收尾时 RKNN 与停流竞态
    void shutdownFacePipeline(bool clearStatusText, bool blockWorker = false);
    /// 验证成功：停推理但保留 faceRect / verifyPreview 供绿框与姓名展示（非阻塞）
    void stopVerifyInference();
    void schedulePassiveWatchRestart(int delayMs = 5000);
    void beginPassiveDetectOnly();
    bool beginVerifyPipeline();

    CameraService   *m_camera = nullptr;
    UserService     *m_users  = nullptr;
    InferenceWorker *m_worker = nullptr;
    QThread         *m_workerThread = nullptr;
    QMetaObject::Connection m_cameraFrameConnection{};

    bool    m_detecting  = false;
    bool    m_enrolling  = false;
    bool    m_verifying  = false;
    bool    m_passiveWatch       = false;
    bool    m_passiveWatchPaused = false;
    bool    m_faceInView         = false;
    QString m_statusText;
    QRectF  m_faceRect;
    int     m_targetFaceId   = 0;
    int     m_enrollUserId   = 0;
    int     m_enrollFaceSlot = 0;

    int     m_verifyPreviewUserId = -1;
    QString m_verifyPreviewMatchedName;
    double  m_verifyPreviewMatchScore   = 0.0;
    double  m_verifyPreviewSimilarity     = -1.0;
    bool    m_verifyPreviewPass           = false;
    int     m_verifyPreviewStreak         = 0;

    void clearVerifyPreview();
    void setVerifyPreview(int userId, const QString &matchedName, double similarity,
                          double matchScore, bool pass, int streakCount);

    static constexpr double kMinVerifyCosine        = 0.40;
    static constexpr double kMinVerifyMatchScore    = 0.40;
    static constexpr int    kVerifyPassStreakNeeded = 1;
    int m_enrollProgressCurrent = 0;
    /// cancelEnroll 后置 false，丢弃 worker 队列里迟到的 enrollDone
    bool m_acceptEnrollResult = false;
};

#endif
