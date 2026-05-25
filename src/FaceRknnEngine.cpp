#include "FaceRknnEngine.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include <QDebug>
#include <QString>

#include <opencv2/imgproc.hpp>

#ifdef HAS_RKNN
#  include <rknn/rknn_api.h>
#endif

namespace {

inline float sigm(float x)
{
    x = std::max(-50.f, std::min(50.f, x));
    return 1.f / (1.f + std::exp(-x));
}

inline bool faceBoxReasonable(const cv::Rect2f &b)
{
    const float a = b.width * b.height;
    return b.width >= 80.f && b.height >= 80.f && a >= 0.08f * 640.f * 640.f && a <= 0.92f * 640.f * 640.f;
}

inline void pickLargestFaceAfterNms(std::vector<cv::Rect2f> &boxes,
                                    std::vector<float> &scores,
                                    std::vector<std::array<cv::Point2f, 5>> *kpts)
{
    if (boxes.empty())
        return;
    int   bestIdx  = -1;
    float bestArea = 0.f;
    for (int i = 0; i < static_cast<int>(boxes.size()); ++i) {
        if (!faceBoxReasonable(boxes[i]))
            continue;
        const float a = boxes[i].width * boxes[i].height;
        if (a > bestArea) {
            bestArea = a;
            bestIdx  = i;
        }
    }
    if (bestIdx < 0) {
        boxes.clear();
        scores.clear();
        if (kpts)
            kpts->clear();
        return;
    }
    const cv::Rect2f bestBox = boxes[bestIdx];
    const float      bestSc  = scores[bestIdx];
    std::array<cv::Point2f, 5> bestKp{};
    const bool hasKp = kpts && static_cast<int>(kpts->size()) == static_cast<int>(boxes.size());
    if (hasKp)
        bestKp = (*kpts)[bestIdx];
    boxes  = {bestBox};
    scores = {bestSc};
    if (kpts && hasKp)
        *kpts = {bestKp};
}

inline void gridStride(int idx, int &gx, int &gy, int &stride)
{
    if (idx < 6400) {
        stride = 8;
        gx     = idx % 80;
        gy     = idx / 80;
    } else if (idx < 8000) {
        stride = 16;
        const int j = idx - 6400;
        gx           = j % 40;
        gy           = j / 40;
    } else {
        stride = 32;
        const int j = idx - 8000;
        gx            = j % 20;
        gy            = j / 20;
    }
}

} // namespace

FaceRknnEngine::FaceRknnEngine() = default;

FaceRknnEngine::~FaceRknnEngine()
{
    release();
}

void FaceRknnEngine::release()
{
#ifdef HAS_RKNN
    if (m_detCtx) {
        rknn_destroy(m_detCtx);
        m_detCtx = 0;
    }
    if (m_recCtx) {
        rknn_destroy(m_recCtx);
        m_recCtx = 0;
    }
#endif
    m_detReady = false;
    m_recReady = false;
}

bool FaceRknnEngine::loadDetector(const QString &rknnPath)
{
#ifdef HAS_RKNN
    if (m_detCtx) {
        rknn_destroy(m_detCtx);
        m_detCtx = 0;
    }
    m_detReady = false;
    const QByteArray p = rknnPath.toUtf8();
    if (rknn_init(&m_detCtx, const_cast<char *>(p.constData()), 0, 0, nullptr) != RKNN_SUCC) {
        m_detCtx = 0;
        qWarning() << "[FaceRknnEngine] rknn_init(det) failed:" << rknnPath
                     << "若内核日志含 \"Invalid RKNN model version 6\"，表示当前 .rknn 为 Toolkit2≥2.3 格式，"
                        "板上 librknnrt/NPU 栈过旧：请升级 buildroot 的 rknpu2（与 external/rknpu2 同步）"
                        "或从 Rockchip 发布包替换 /usr/lib/librknnrt.so；备选为用与板上 runtime 同代的旧 toolkit 重新 export。";
        return false;
    }
    m_detInputU8.resize(static_cast<size_t>(1 * 3 * 640 * 640));

    rknn_tensor_attr inAttr;
    std::memset(&inAttr, 0, sizeof(inAttr));
    inAttr.index = 0;
    if (rknn_query(m_detCtx, RKNN_QUERY_INPUT_ATTR, &inAttr, sizeof(inAttr)) == RKNN_SUCC)
        qDebug() << "[FaceRknnEngine] det input type=" << inAttr.type << "fmt=" << inAttr.fmt
                 << "dims" << inAttr.dims[0] << inAttr.dims[1] << inAttr.dims[2] << inAttr.dims[3];

    rknn_tensor_attr outAttr;
    std::memset(&outAttr, 0, sizeof(outAttr));
    outAttr.index = 0;
    if (rknn_query(m_detCtx, RKNN_QUERY_OUTPUT_ATTR, &outAttr, sizeof(outAttr)) == RKNN_SUCC
        && outAttr.n_dims >= 2) {
        if (outAttr.n_dims == 3) {
            const int d1 = static_cast<int>(outAttr.dims[1]);
            const int d2 = static_cast<int>(outAttr.dims[2]);
            if (d2 == 8400) {
                m_outChannels = d1;
                m_outAnchors  = d2;
                m_outChMajor  = true;
            } else if (d1 == 8400) {
                m_outAnchors  = d1;
                m_outChannels = d2;
                m_outChMajor  = false;
            }
        }
        qDebug() << "[FaceRknnEngine] det output dims C=" << m_outChannels << "N=" << m_outAnchors
                 << "chMajor=" << m_outChMajor;
    }

    m_detReady = true;
    return true;
#else
    Q_UNUSED(rknnPath)
    return false;
#endif
}

bool FaceRknnEngine::loadRecognizer(const QString &rknnPath)
{
#ifdef HAS_RKNN
    if (m_recCtx) {
        rknn_destroy(m_recCtx);
        m_recCtx = 0;
    }
    const QByteArray p = rknnPath.toUtf8();
    if (rknn_init(&m_recCtx, const_cast<char *>(p.constData()), 0, 0, nullptr) != RKNN_SUCC) {
        m_recCtx = 0;
        qWarning() << "[FaceRknnEngine] rknn_init(rec) failed:" << rknnPath
                     << "（同上：model version 6 与旧 librknnrt 不匹配时请升级 runtime 或降级转换工具链）";
        return false;
    }
    m_recInput.resize(1 * 3 * 112 * 112);
    m_recReady = true;
    return true;
#else
    Q_UNUSED(rknnPath)
    return false;
#endif
}

void FaceRknnEngine::letterbox(const cv::Mat &src, cv::Mat &dst, int targetSize,
                              float &scale, int &padX, int &padY)
{
    scale = std::min(targetSize / static_cast<float>(src.cols),
                     targetSize / static_cast<float>(src.rows));
    const int nw = std::max(1, static_cast<int>(std::round(src.cols * scale)));
    const int nh = std::max(1, static_cast<int>(std::round(src.rows * scale)));
    padX = (targetSize - nw) / 2;
    padY = (targetSize - nh) / 2;
    dst  = cv::Mat(targetSize, targetSize, CV_8UC3, cv::Scalar(114, 114, 114));
    cv::Mat rsz;
    cv::resize(src, rsz, cv::Size(nw, nh), 0, 0, cv::INTER_LINEAR);
    rsz.copyTo(dst(cv::Rect(padX, padY, nw, nh)));
}

void FaceRknnEngine::nms(std::vector<cv::Rect2f> &boxes,
                         std::vector<float> &scores,
                         std::vector<std::array<cv::Point2f, 5>> *kpts,
                         float iouThresh)
{
    const int n = static_cast<int>(boxes.size());
    if (n == 0)
        return;
    std::vector<int> ord(n);
    for (int i = 0; i < n; ++i)
        ord[i] = i;
    std::sort(ord.begin(), ord.end(),
              [&scores](int a, int b) { return scores[a] > scores[b]; });

    std::vector<char> removed(n, 0);
    std::vector<cv::Rect2f> outB;
    std::vector<float> outS;
    std::vector<std::array<cv::Point2f, 5>> outK;
    for (int ii = 0; ii < n; ++ii) {
        const int i = ord[ii];
        if (removed[i])
            continue;
        outB.push_back(boxes[i]);
        outS.push_back(scores[i]);
        if (kpts && static_cast<int>(kpts->size()) == n)
            outK.push_back((*kpts)[i]);
        for (int jj = ii + 1; jj < n; ++jj) {
            const int j = ord[jj];
            if (removed[j])
                continue;
            const cv::Rect2f a = boxes[i];
            const cv::Rect2f b = boxes[j];
            const float inter = (a & b).area();
            const float u     = a.area() + b.area() - inter;
            if (u > 1e-6f && inter / u > iouThresh)
                removed[j] = 1;
        }
    }
    boxes  = std::move(outB);
    scores = std::move(outS);
    if (kpts && static_cast<int>(kpts->size()) == n)
        *kpts = std::move(outK);
    pickLargestFaceAfterNms(boxes, scores, kpts);
}

bool FaceRknnEngine::decodeLindevsExport(const float *feat,
                                         cv::Rect2f &boxLb,
                                         float &score,
                                         std::array<cv::Point2f, 5> *kptsLb) const
{
    constexpr float kConfThresh = 0.25f;
    const int       N           = m_outAnchors;
    const int       C           = m_outChannels;

    auto at = [&](int c, int i) -> float {
        return m_outChMajor ? feat[c * N + i] : feat[i * C + c];
    };

    std::vector<cv::Rect2f> boxes;
    std::vector<float>      scoresVec;
    std::vector<std::array<cv::Point2f, 5>> kptsVec;
    boxes.reserve(64);
    scoresVec.reserve(64);

    for (int i = 0; i < N; ++i) {
        const float cx = at(0, i);
        const float cy = at(1, i);
        const float w  = at(2, i);
        const float h  = at(3, i);
        if (w <= 1.f || h <= 1.f)
            continue;

        float conf = at(4, i);
        for (int c = 5; c < C; ++c)
            conf = std::max(conf, at(c, i));
        if (conf < kConfThresh)
            continue;

        const float x1 = cx - 0.5f * w;
        const float y1 = cy - 0.5f * h;
        boxes.emplace_back(x1, y1, w, h);
        scoresVec.push_back(conf);

        if (kptsLb && C >= 15) {
            std::array<cv::Point2f, 5> kp{};
            for (int k = 0; k < 5; ++k) {
                kp[k].x = at(5 + k * 2, i);
                kp[k].y = at(5 + k * 2 + 1, i);
            }
            kptsVec.push_back(kp);
        }
    }

    std::vector<std::array<cv::Point2f, 5>> *kptsPtr = nullptr;
    if (kptsLb && C >= 15 && kptsVec.size() == boxes.size())
        kptsPtr = &kptsVec;
    nms(boxes, scoresVec, kptsPtr, 0.45f);
    if (boxes.empty())
        return false;

    boxLb = boxes[0];
    score = scoresVec[0];
    if (kptsLb && kptsPtr && !kptsVec.empty())
        *kptsLb = kptsVec[0];
    return true;
}

bool FaceRknnEngine::pickBetterFaceBox(const cv::Rect2f &boxA, float scoreA, const cv::Rect2f &boxB,
                                       float scoreB, cv::Rect2f &outBox, float &outScore)
{
    const bool okA = faceBoxReasonable(boxA);
    const bool okB = faceBoxReasonable(boxB);
    if (okA && !okB) {
        outBox = boxA;
        outScore = scoreA;
        return true;
    }
    if (!okA && okB) {
        outBox = boxB;
        outScore = scoreB;
        return true;
    }
    if (!okA && !okB)
        return false;
    if (boxA.width * boxA.height >= boxB.width * boxB.height) {
        outBox = boxA;
        outScore = scoreA;
    } else {
        outBox = boxB;
        outScore = scoreB;
    }
    return true;
}

bool FaceRknnEngine::decodeYoloV8ChMajor(const float *feat, cv::Rect2f &boxLb, float &score) const
{
    constexpr float kConfThresh = 0.25f;
    const int       N           = m_outAnchors;

    std::vector<cv::Rect2f> boxes;
    std::vector<float>      scoresVec;
    boxes.reserve(128);

    for (int i = 0; i < N; ++i) {
        int gx = 0, gy = 0, stride = 8;
        gridStride(i, gx, gy, stride);

        const float conf = sigm(feat[4 * N + i]);
        if (conf < kConfThresh)
            continue;

        const float cx = (sigm(feat[0 * N + i]) * 2.f - 0.5f + static_cast<float>(gx)) * static_cast<float>(stride);
        const float cy = (sigm(feat[1 * N + i]) * 2.f - 0.5f + static_cast<float>(gy)) * static_cast<float>(stride);
        const float w  = std::pow(sigm(feat[2 * N + i]) * 2.f, 2.f) * static_cast<float>(stride);
        const float h  = std::pow(sigm(feat[3 * N + i]) * 2.f, 2.f) * static_cast<float>(stride);

        boxes.emplace_back(cx - w * 0.5f, cy - h * 0.5f, w, h);
        scoresVec.push_back(conf);
    }

    nms(boxes, scoresVec, nullptr, 0.45f);
    if (boxes.empty())
        return false;

    boxLb = boxes[0];
    score = scoresVec[0];
    return true;
}

bool FaceRknnEngine::decodeYoloV8RowMajor(const float *feat, cv::Rect2f &boxLb, float &score) const
{
    constexpr float kConfThresh = 0.25f;
    const int       N           = m_outAnchors;
    const int       C           = m_outChannels;

    std::vector<cv::Rect2f> boxes;
    std::vector<float>      scoresVec;
    boxes.reserve(128);

    for (int i = 0; i < N; ++i) {
        int gx = 0, gy = 0, stride = 8;
        gridStride(i, gx, gy, stride);

        const float conf = sigm(feat[i * C + 4]);
        if (conf < kConfThresh)
            continue;

        const float cx = (sigm(feat[i * C + 0]) * 2.f - 0.5f + static_cast<float>(gx)) * static_cast<float>(stride);
        const float cy = (sigm(feat[i * C + 1]) * 2.f - 0.5f + static_cast<float>(gy)) * static_cast<float>(stride);
        const float w  = std::pow(sigm(feat[i * C + 2]) * 2.f, 2.f) * static_cast<float>(stride);
        const float h  = std::pow(sigm(feat[i * C + 3]) * 2.f, 2.f) * static_cast<float>(stride);

        boxes.emplace_back(cx - w * 0.5f, cy - h * 0.5f, w, h);
        scoresVec.push_back(conf);
    }

    nms(boxes, scoresVec, nullptr, 0.45f);
    if (boxes.empty())
        return false;

    boxLb = boxes[0];
    score = scoresVec[0];
    return true;
}

bool FaceRknnEngine::runDetectorInternal(const cv::Mat &bgr640,
                                         cv::Rect2f &boxLb,
                                         float &score,
                                         std::array<cv::Point2f, 5> *kptsLb)
{
#ifdef HAS_RKNN
    if (!m_detReady)
        return false;

    // 转换脚本 mean=0 std=255 → 由 RKNN 做 x/255；勿再传已归一化 float
    uchar *dst = m_detInputU8.data();
    for (int y = 0; y < 640; ++y) {
        const uchar *row = bgr640.ptr<uchar>(y);
        for (int x = 0; x < 640; ++x) {
            const int base = (y * 640 + x) * 3;
            dst[base + 0] = row[x * 3 + 2];
            dst[base + 1] = row[x * 3 + 1];
            dst[base + 2] = row[x * 3 + 0];
        }
    }

    rknn_input inputs[1];
    std::memset(inputs, 0, sizeof(inputs));
    inputs[0].index        = 0;
    inputs[0].buf          = m_detInputU8.data();
    inputs[0].size         = static_cast<uint32_t>(m_detInputU8.size());
    inputs[0].pass_through = 0;
    inputs[0].type         = RKNN_TENSOR_UINT8;
    inputs[0].fmt          = RKNN_TENSOR_NHWC;

    if (rknn_inputs_set(m_detCtx, 1, inputs) != RKNN_SUCC)
        return false;
    if (rknn_run(m_detCtx, nullptr) != RKNN_SUCC)
        return false;

    rknn_output outputs[1];
    std::memset(outputs, 0, sizeof(outputs));
    outputs[0].want_float  = 1;
    outputs[0].is_prealloc = 0;
    outputs[0].index       = 0;
    if (rknn_outputs_get(m_detCtx, 1, outputs, nullptr) != RKNN_SUCC)
        return false;

    const float *feat = reinterpret_cast<const float *>(outputs[0].buf);

    bool ok = false;
    if (m_outChannels > 5) {
        ok = decodeLindevsExport(feat, boxLb, score, kptsLb);
    } else {
        // lindevs 导出多为已解码 cx,cy,w,h；与 YOLOv8 原始头并行解码后取更合理的大框
        cv::Rect2f boxLin, boxCh, boxRow;
        float      sLin = 0.f, sCh = 0.f, sRow = 0.f;
        const bool okLin = decodeLindevsExport(feat, boxLin, sLin, kptsLb);
        const bool okCh  = decodeYoloV8ChMajor(feat, boxCh, sCh);
        const bool okRow = decodeYoloV8RowMajor(feat, boxRow, sRow);

        cv::Rect2f acc;
        float      accS = 0.f;
        bool       have = false;
        auto mergeCand = [&](bool candOk, const cv::Rect2f &b, float s) {
            if (!candOk)
                return;
            if (!have) {
                acc   = b;
                accS  = s;
                have  = true;
                return;
            }
            cv::Rect2f out;
            float      outS = 0.f;
            if (pickBetterFaceBox(acc, accS, b, s, out, outS)) {
                acc  = out;
                accS = outS;
            }
        };
        mergeCand(okLin, boxLin, sLin);
        mergeCand(okCh, boxCh, sCh);
        mergeCand(okRow, boxRow, sRow);
        if (have) {
            boxLb = acc;
            score = accS;
            ok    = true;
        }
        static int s_logDec = 0;
        if (ok && ++s_logDec % 45 == 1)
            qDebug() << "[FaceRknnEngine] det box lb" << boxLb.x << boxLb.y << boxLb.width << boxLb.height
                     << "score" << score << "lin" << okLin << "ch" << okCh << "row" << okRow;
    }

    rknn_outputs_release(m_detCtx, 1, outputs);
    return ok;
#else
    Q_UNUSED(bgr640);
    Q_UNUSED(boxLb);
    Q_UNUSED(score);
    Q_UNUSED(kptsLb);
    return false;
#endif
}

bool FaceRknnEngine::detectBestFace(const cv::Mat &bgr, cv::Rect2f &outBoxLetterbox, float &outScore,
                                    float &outLetterScale, int &outPadX, int &outPadY,
                                    std::array<cv::Point2f, 5> *outKptsLetterbox)
{
    if (bgr.empty() || bgr.cols < 8 || bgr.rows < 8)
        return false;

    cv::Mat lb;
    letterbox(bgr, lb, 640, outLetterScale, outPadX, outPadY);

    if (!runDetectorInternal(lb, outBoxLetterbox, outScore, outKptsLetterbox))
        return false;

    constexpr float kMinDetScore = 0.50f;
    if (!faceBoxReasonable(outBoxLetterbox) || outScore < kMinDetScore)
        return false;
    return true;
}

bool FaceRknnEngine::extractEmbedding(const cv::Mat &alignedBgr112, std::array<float, 512> &out)
{
#ifdef HAS_RKNN
    if (!m_recReady || alignedBgr112.cols != 112 || alignedBgr112.rows != 112
        || alignedBgr112.type() != CV_8UC3)
        return false;

    float *dst = m_recInput.data();
    for (int y = 0; y < 112; ++y) {
        const uchar *row = alignedBgr112.ptr<uchar>(y);
        for (int x = 0; x < 112; ++x) {
            const int base   = (y * 112 + x) * 3;
            const float b    = static_cast<float>(row[x * 3 + 0]);
            const float g    = static_cast<float>(row[x * 3 + 1]);
            const float r    = static_cast<float>(row[x * 3 + 2]);
            dst[base + 0]      = (r - 127.5f) / 128.f;
            dst[base + 1]      = (g - 127.5f) / 128.f;
            dst[base + 2]      = (b - 127.5f) / 128.f;
        }
    }

    rknn_input inputs[1];
    std::memset(inputs, 0, sizeof(inputs));
    inputs[0].index        = 0;
    inputs[0].buf          = m_recInput.data();
    inputs[0].size         = static_cast<uint32_t>(m_recInput.size() * sizeof(float));
    inputs[0].pass_through = 0;
    inputs[0].type         = RKNN_TENSOR_FLOAT32;
    inputs[0].fmt          = RKNN_TENSOR_NHWC;

    if (rknn_inputs_set(m_recCtx, 1, inputs) != RKNN_SUCC)
        return false;
    if (rknn_run(m_recCtx, nullptr) != RKNN_SUCC)
        return false;

    rknn_output outputs[1];
    std::memset(outputs, 0, sizeof(outputs));
    outputs[0].want_float  = 1;
    outputs[0].is_prealloc = 0;
    outputs[0].index       = 0;
    if (rknn_outputs_get(m_recCtx, 1, outputs, nullptr) != RKNN_SUCC)
        return false;

    const float *feat = reinterpret_cast<const float *>(outputs[0].buf);
    std::memcpy(out.data(), feat, 512 * sizeof(float));
    rknn_outputs_release(m_recCtx, 1, outputs);

    double sum2 = 0.0;
    for (float v : out)
        sum2 += static_cast<double>(v) * static_cast<double>(v);
    const float invn = static_cast<float>(1.0 / (std::sqrt(sum2) + 1e-6));
    for (float &v : out)
        v *= invn;
    return true;
#else
    Q_UNUSED(alignedBgr112);
    Q_UNUSED(out);
    return false;
#endif
}
