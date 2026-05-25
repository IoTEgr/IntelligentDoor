#ifndef FACERKNNENGINE_H
#define FACERKNNENGINE_H

#include <array>
#include <QString>
#include <vector>

#include <opencv2/core.hpp>

#ifdef HAS_RKNN
#  include <rknn/rknn_api.h>
#endif

/**
 * RKNN 封装：YOLOv8n-face 检测 + w600k_r50 ArcFace 特征（各独立 rknn_context）。
 * 仅在定义 HAS_RKNN 时链接 librknnrt；头文件内对 rknn 类型做最小前向声明以便 IDE 解析。
 */
class FaceRknnEngine
{
public:
    FaceRknnEngine();
    ~FaceRknnEngine();

    FaceRknnEngine(const FaceRknnEngine &) = delete;
    FaceRknnEngine &operator=(const FaceRknnEngine &) = delete;

    bool loadDetector(const QString &rknnPath);
    bool loadRecognizer(const QString &rknnPath);
    bool ready() const { return m_detReady && m_recReady; }

    /// 在 letterbox 640 坐标系返回置信度最高的人脸框；若模型含关键点则填充 outKptsLetterbox（5 点，letterbox 像素坐标）
    bool detectBestFace(const cv::Mat &bgr,
                        cv::Rect2f &outBoxLetterbox,
                        float &outScore,
                        float &outLetterScale,
                        int &outPadX,
                        int &outPadY,
                        std::array<cv::Point2f, 5> *outKptsLetterbox = nullptr);

    /// aligned: 112×112 BGR uint8，人脸已对齐
    bool extractEmbedding(const cv::Mat &alignedBgr112, std::array<float, 512> &out);

    void release();

private:
#ifdef HAS_RKNN
    rknn_context m_detCtx = 0;
    rknn_context m_recCtx = 0;
#endif
    bool m_detReady = false;
    bool m_recReady = false;

    std::vector<uint8_t> m_detInputU8;
    std::vector<float>    m_recInput;

    bool runDetectorInternal(const cv::Mat &bgrLetterbox640,
                             cv::Rect2f &boxLb,
                             float &score,
                             std::array<cv::Point2f, 5> *kptsLb);
    bool decodeLindevsExport(const float *feat,
                             cv::Rect2f &boxLb,
                             float &score,
                             std::array<cv::Point2f, 5> *kptsLb) const;
    bool decodeYoloV8ChMajor(const float *feat, cv::Rect2f &boxLb, float &score) const;
    bool decodeYoloV8RowMajor(const float *feat, cv::Rect2f &boxLb, float &score) const;
    static bool pickBetterFaceBox(const cv::Rect2f &boxA, float scoreA, const cv::Rect2f &boxB,
                                  float scoreB, cv::Rect2f &outBox, float &outScore);

    int  m_outAnchors   = 8400;
    int  m_outChannels  = 5;
    bool m_outChMajor   = true; // [1,C,N]
    static void letterbox(const cv::Mat &src, cv::Mat &dst, int targetSize,
                          float &scale, int &padX, int &padY);
    static void nms(std::vector<cv::Rect2f> &boxes,
                    std::vector<float> &scores,
                    std::vector<std::array<cv::Point2f, 5>> *kpts,
                    float iouThresh);
};

#endif
