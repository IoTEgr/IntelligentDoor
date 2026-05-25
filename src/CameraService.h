#ifndef CAMERASERVICE_H
#define CAMERASERVICE_H

#include <QQuickImageProvider>

/**
 * @file CameraService.h
 * @brief GStreamer 摄像头服务 —— RK3568 RGA 硬件加速版
 *
 * GL 路径管道（HAS_GST_GL）：
 *   v4l2src NV12 1920×1080
 *     ├─ [显示] aspectratiocrop → videoscale(546×568) → videoflip(rotate-180) → glupload → qmlglsink
 *     └─ [AI]   aspectratiocrop → videoscale(546×568) → videoflip(rotate-180) → videoconvert BGR → appsink
 *
 * CPU 回退：v4l2src → videoconvert BGR 640×360 → appsink → QImage → image provider
 *
 * GL 管道须在 Qt 渲染线程（beforeRendering，EGL 上下文 current）中构建。
 * 若 qmlglsink widget 绑定崩溃（Rockchip BSP 缺陷），SIGSEGV 捕获后自动降级 CPU。
 */

#include <QObject>
#include <QMutex>
#include <QSize>
#include <QImage>
#include <QQuickItem>
#include <QQuickWindow>

// 直接 include GStreamer 头：GstFlowReturn 是 enum、gboolean 是 typedef，
// 无法仅靠前向声明使用它们作为函数返回类型。
#include <gst/gst.h>

#ifdef HAS_OPENCV
#include <opencv2/core/mat.hpp>
#endif

class CameraService : public QObject
{
    Q_OBJECT

    /// QML 通过此属性获取 qmlglsink 元素 (仅当 HAS_GST_GL)。CPU 路径下为 nullptr。
    Q_PROPERTY(QObject* videoSink  READ videoSink  NOTIFY videoSinkChanged)
    /// QML 用 Image source 渲染最新帧（CPU 路径），形如 "image://camera/<seq>"
    Q_PROPERTY(QString  frameUrl   READ frameUrl   NOTIFY frameUrlChanged)
    Q_PROPERTY(bool     hasGlPath  READ hasGlPath  NOTIFY hasGlPathChanged)
    Q_PROPERTY(bool     active     READ active     NOTIFY activeChanged)
    Q_PROPERTY(bool     hasCamera  READ hasCamera  NOTIFY hasCameraChanged)
    Q_PROPERTY(QString  statusText READ statusText NOTIFY statusTextChanged)
    /// appsink 实测帧率（约每 500ms 更新）
    Q_PROPERTY(double measuredFps READ measuredFps NOTIFY measuredFpsChanged)
    /// v4l2src 采集分辨率（与 AI 分支缩放无关）
    Q_PROPERTY(int captureWidth  READ captureWidth  CONSTANT)
    Q_PROPERTY(int captureHeight READ captureHeight CONSTANT)
    /// AI 分支分辨率（与人脸检测归一化坐标一致）
    Q_PROPERTY(int aiFrameWidth  READ aiFrameWidth  CONSTANT)
    Q_PROPERTY(int aiFrameHeight READ aiFrameHeight CONSTANT)

public:
    explicit CameraService(QObject *parent = nullptr);
    ~CameraService() override;

    QObject* videoSink()  const;
    QString  frameUrl()   const { return m_frameUrl; }
    bool     hasGlPath()  const { return m_useGlPath; }
    bool     active()     const { return m_active; }
    bool     hasCamera()  const { return m_hasCamera; }
    QString  statusText() const { return m_statusText; }
    double   measuredFps() const { return m_measuredFps; }
    int      captureWidth()  const { return m_width; }
    int      captureHeight() const { return m_height; }
    int      aiFrameWidth()  const;
    int      aiFrameHeight() const;

    /// 取最新一帧 QImage（线程安全，CPU 路径用，供 QQuickImageProvider 使用）
    QImage   latestImage() const;

    Q_INVOKABLE void start();
    Q_INVOKABLE void stop();

    Q_INVOKABLE void bindVideoItem(QObject *qmlItem);

#ifdef HAS_OPENCV
    cv::Mat grabFrameMat() const;
#endif

signals:
    void videoSinkChanged();
    void frameUrlChanged();
    void activeChanged();
    void hasCameraChanged();
    void hasGlPathChanged();
    void statusTextChanged();
    void measuredFpsChanged();
    void errorOccurred(const QString &message);
#ifdef HAS_OPENCV
    void frameReady(const cv::Mat &bgrFrame);
#endif

private slots:
    void onBeforeRendering(); // DirectConnection：在渲染线程（EGL 上下文 current）构建 GL 管道

private:
    // GStreamer 回调（静态，转发到实例方法）
    static GstFlowReturn onNewSampleStatic(GstElement *appsink, gpointer userData);
    static gboolean      onBusMessageStatic(GstBus *bus, GstMessage *msg, gpointer userData);

    GstFlowReturn onNewSample(GstElement *appsink);
    void          onBusMessage(GstBus *bus, GstMessage *msg);

    bool buildPipeline();
    void destroyPipeline();
    void applyWidgetBinding();
    void setStatus(const QString &text);
    void setActive(bool active);
    void tickFpsCounter();

    GstElement   *m_pipeline   = nullptr;
    GstElement   *m_qmlSink    = nullptr;
    GstElement   *m_appSink    = nullptr;

    QObject      *m_boundQmlItem         = nullptr;
    QQuickWindow *m_quickWindow          = nullptr;
    bool          m_pipelineBuildPending = false;

#ifdef HAS_OPENCV
    mutable QMutex m_frameMutex;
    cv::Mat        m_lastFrame;
#endif

    mutable QMutex m_imageMutex;
    QImage         m_lastImage;
    QString        m_frameUrl;
    quint64        m_frameSeq = 0;

    double  m_measuredFps       = 0.0;
    quint64 m_fpsSampleFrames   = 0;
    qint64  m_fpsSampleStartMs  = 0;

    bool    m_active     = false;
    bool    m_hasCamera  = false;
    QString m_statusText = QStringLiteral("摄像头未启动");

    QString m_device;
    int     m_width;
    int     m_height;
    int     m_framerate;
    bool    m_useGlPath = false;
};

// ─────────────────────────────────────────────────────────────────────────────
// QQuickImageProvider：CPU 路径下让 QML Image 通过 image://camera/<seq> 拉帧
// ─────────────────────────────────────────────────────────────────────────────
class CameraImageProvider : public QQuickImageProvider
{
public:
    explicit CameraImageProvider(CameraService *service)
        : QQuickImageProvider(QQuickImageProvider::Image)
        , m_service(service) {}

    QImage requestImage(const QString &id, QSize *size, const QSize &requestedSize) override
    {
        Q_UNUSED(id)
        Q_UNUSED(requestedSize)
        QImage img = m_service ? m_service->latestImage() : QImage();
        if (size) *size = img.size();
        return img;
    }

private:
    CameraService *m_service;
};

#endif // CAMERASERVICE_H
