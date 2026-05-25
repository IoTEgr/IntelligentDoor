/**
 * @file CameraService.cpp
 * @brief GStreamer 摄像头服务 — 双路径（GL / CPU 回退）
 *
 * GL 路径（HAS_GST_GL）：
 *   v4l2src NV12 1920×1080
 *     ├─ aspectratiocrop → videoscale(546×568) → videoflip(180°) → glupload → qmlglsink  [显示]
 *     └─ aspectratiocrop → videoscale(546×568) → videoflip(180°) → videoconvert BGR → appsink  [AI，与显示同视野]
 *
 * CPU 回退：v4l2src → videoconvert BGR 640×360 → appsink → QImage → image provider
 *
 * GL 路径须在 Qt 渲染线程（beforeRendering）中构建，确保 EGL 上下文 current。
 * 若 qmlglsink widget 绑定时 SIGSEGV（Rockchip BSP 缺陷），自动降级 CPU 路径。
 */

#include "CameraService.h"

#include <QDebug>
#include <QFile>
#include <QDateTime>
#include <QQuickItem>
#include <csignal>
#include <csetjmp>

#include <gst/gst.h>
#include <gst/app/gstappsink.h>
#include <gst/video/video.h>

#ifdef HAS_OPENCV
#include <opencv2/core.hpp>
#include <opencv2/imgproc.hpp>
#endif

// ─────────────────────────────────────────────────────────────────────────────
// 模块内常量与工具
// ─────────────────────────────────────────────────────────────────────────────

namespace {

// SIGSEGV 恢复：针对 Rockchip BSP qmlglsink widget 绑定时的已知崩溃
static sigjmp_buf            g_gl_jmpbuf;
static volatile sig_atomic_t g_gl_build_active = 0;

static void glBuildSigSegvHandler(int sig)
{
    if (g_gl_build_active) {
        g_gl_build_active = 0;
        siglongjmp(g_gl_jmpbuf, sig);
    }
    struct sigaction sa = {};
    sa.sa_handler = SIG_DFL;
    sigemptyset(&sa.sa_mask);
    sigaction(SIGSEGV, &sa, nullptr);
    raise(sig);
}

constexpr const char *kDefaultDevice    = "/dev/video0";
constexpr int         kDefaultWidth     = 1920;
constexpr int         kDefaultHeight    = 1080;
constexpr int         kDefaultFramerate = 30;
constexpr const char *kQmlSinkName      = "my_qml_sink";
constexpr const char *kAppSinkName      = "my_appsink";

// 相机卡片显示尺寸（MainLayout：1024×600 窗口，16px gutter，55% 左栏）
// cameraCard.width  = Math.round((1024-32) * 0.55) = 546
// cameraCard.height = 600 - 32                      = 568
constexpr int kDisplayWidth  = 546;
constexpr int kDisplayHeight = 568;

// AI 推理分辨率（原始 1/3，保持 16:9）
constexpr int kAiWidth  = 640;
constexpr int kAiHeight = 360;

int envInt(const char *name, int defaultVal)
{
    const QByteArray v = qgetenv(name);
    if (v.isEmpty()) return defaultVal;
    bool ok = false;
    int  n  = v.toInt(&ok);
    return ok ? n : defaultVal;
}

// CAMERA_V4L2_IO_MODE=dmabuf 时返回 " io-mode=dmabuf"，否则返回空串
QString v4l2IoModeSuffix()
{
    if (qgetenv("CAMERA_V4L2_IO_MODE").toLower() == "dmabuf")
        return QStringLiteral(" io-mode=dmabuf");
    return {};
}

} // anonymous namespace

// ─────────────────────────────────────────────────────────────────────────────
// 构造 / 析构
// ─────────────────────────────────────────────────────────────────────────────

CameraService::CameraService(QObject *parent)
    : QObject(parent)
{
    m_device    = qgetenv("CAMERA_DEVICE");
    if (m_device.isEmpty()) m_device = kDefaultDevice;
    m_width     = envInt("CAMERA_WIDTH",     kDefaultWidth);
    m_height    = envInt("CAMERA_HEIGHT",    kDefaultHeight);
    m_framerate = envInt("CAMERA_FRAMERATE", kDefaultFramerate);

#ifdef HAS_GST_GL
    m_useGlPath = (qEnvironmentVariableIntValue("CAMERA_FORCE_CPU") != 1);
#else
    m_useGlPath = false;
#endif

    qDebug() << "[CameraService] device=" << m_device
             << "resolution=" << m_width << "x" << m_height
             << "@" << m_framerate << "fps"
             << "glPath=" << m_useGlPath;

    if (!gst_is_initialized()) {
        int    argc = 0;
        char **argv = nullptr;
        GError *err = nullptr;
        if (!gst_init_check(&argc, &argv, &err)) {
            QString msg = err ? QString::fromUtf8(err->message) : "gst_init failed";
            g_clear_error(&err);
            setStatus("GStreamer 初始化失败: " + msg);
            qCritical() << "[CameraService] GStreamer init failed:" << msg;
            return;
        }
    }

    if (!QFile::exists(m_device)) {
        setStatus(QStringLiteral("摄像头设备不存在: ") + m_device);
        qWarning() << "[CameraService] Device not found:" << m_device;
        return;
    }

    m_hasCamera = true;
    setStatus(QStringLiteral("摄像头就绪（未启动）"));
    emit hasCameraChanged();
}

CameraService::~CameraService()
{
    stop();
    destroyPipeline();
}

// ─────────────────────────────────────────────────────────────────────────────
// 公共接口
// ─────────────────────────────────────────────────────────────────────────────

QObject *CameraService::videoSink() const
{
#ifdef HAS_GST_GL
    return reinterpret_cast<QObject *>(m_qmlSink);
#else
    return nullptr;
#endif
}

QImage CameraService::latestImage() const
{
    QMutexLocker locker(&m_imageMutex);
    return m_lastImage;
}

int CameraService::aiFrameWidth() const
{
    return m_useGlPath ? kDisplayWidth : kAiWidth;
}

int CameraService::aiFrameHeight() const
{
    return m_useGlPath ? kDisplayHeight : kAiHeight;
}

void CameraService::tickFpsCounter()
{
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    if (m_fpsSampleStartMs == 0)
        m_fpsSampleStartMs = now;
    ++m_fpsSampleFrames;
    if (now - m_fpsSampleStartMs < 500)
        return;

    const double elapsedSec = (now - m_fpsSampleStartMs) / 1000.0;
    const double fps = elapsedSec > 1e-6
                           ? static_cast<double>(m_fpsSampleFrames) / elapsedSec
                           : 0.0;
    m_fpsSampleFrames  = 0;
    m_fpsSampleStartMs = now;

    if (qAbs(m_measuredFps - fps) > 0.25 || m_measuredFps < 1e-6) {
        m_measuredFps = fps;
        emit measuredFpsChanged();
    }
}

void CameraService::bindVideoItem(QObject *qmlItem)
{
    if (!m_useGlPath) {
        Q_UNUSED(qmlItem)
        return;
    }

#ifdef HAS_GST_GL
    if (!qmlItem) {
        qWarning() << "[CameraService] bindVideoItem: qmlItem is null";
        return;
    }
    m_boundQmlItem = qmlItem;

    // 获取宿主窗口，供 beforeRendering 在渲染线程构建 GL 管道时使用
    if (auto *item = qobject_cast<QQuickItem *>(qmlItem)) {
        if (QQuickWindow *win = item->window())
            m_quickWindow = win;
    }

    if (m_qmlSink)
        applyWidgetBinding();
    else
        qDebug() << "[CameraService] bindVideoItem called before pipeline build, will apply at build time";
#endif
}

void CameraService::start()
{
    if (m_active || !m_hasCamera) return;

    if (!m_pipeline) {
#ifdef HAS_GST_GL
        // GL 元素（qmlglsink/glupload）须在渲染线程（EGL 上下文 current）创建
        if (m_useGlPath && m_quickWindow && !m_pipelineBuildPending) {
            m_pipelineBuildPending = true;
            connect(m_quickWindow, &QQuickWindow::beforeRendering,
                    this, &CameraService::onBeforeRendering,
                    Qt::DirectConnection);
            m_quickWindow->update();
            setStatus(QStringLiteral("初始化 GL 管道..."));
            return;
        }
#endif
        if (!buildPipeline()) return;
    }

    GstStateChangeReturn ret = gst_element_set_state(m_pipeline, GST_STATE_PLAYING);
    if (ret == GST_STATE_CHANGE_FAILURE) {
        setStatus(QStringLiteral("管道启动失败"));
        qCritical() << "[CameraService] Failed to set pipeline to PLAYING";
        destroyPipeline();
        return;
    }
    setStatus(QStringLiteral("摄像头启动中..."));
}

void CameraService::stop()
{
    if (!m_pipeline) return;
    gst_element_set_state(m_pipeline, GST_STATE_NULL);
    setActive(false);
    setStatus(QStringLiteral("摄像头已停止"));
}

// 在渲染线程中构建 GL 管道（DirectConnection，EGL 上下文 current）
void CameraService::onBeforeRendering()
{
    if (!m_pipelineBuildPending) return;
    m_pipelineBuildPending = false;

    if (m_quickWindow)
        disconnect(m_quickWindow, &QQuickWindow::beforeRendering,
                   this, &CameraService::onBeforeRendering);

    // 安装临时 SIGSEGV 保护，应对 Rockchip BSP qmlglsink widget 绑定崩溃
    struct sigaction sa_new, sa_old;
    sa_new.sa_handler = glBuildSigSegvHandler;
    sigemptyset(&sa_new.sa_mask);
    sa_new.sa_flags = 0;
    sigaction(SIGSEGV, &sa_new, &sa_old);

    g_gl_build_active = 1;
    if (sigsetjmp(g_gl_jmpbuf, 1) != 0) {
        // 捕获崩溃 → 降级 CPU 路径
        sigaction(SIGSEGV, &sa_old, nullptr);
        qWarning() << "[CameraService] GL pipeline crashed, falling back to CPU";
        destroyPipeline();
        m_useGlPath = false;
        emit hasGlPathChanged();
        QMetaObject::invokeMethod(this, [this]() {
            if (buildPipeline()) {
                if (gst_element_set_state(m_pipeline, GST_STATE_PLAYING) == GST_STATE_CHANGE_FAILURE) {
                    setStatus(QStringLiteral("CPU 管道启动失败"));
                    destroyPipeline();
                }
            }
        }, Qt::QueuedConnection);
        return;
    }

    if (!buildPipeline()) {
        g_gl_build_active = 0;
        sigaction(SIGSEGV, &sa_old, nullptr);
        return;
    }

    applyWidgetBinding();

    g_gl_build_active = 0;
    sigaction(SIGSEGV, &sa_old, nullptr);

    // gst_element_set_state 依赖 GLib 主循环，回主线程执行
    QMetaObject::invokeMethod(this, [this]() {
        if (!m_pipeline) return;
        if (gst_element_set_state(m_pipeline, GST_STATE_PLAYING) == GST_STATE_CHANGE_FAILURE) {
            setStatus(QStringLiteral("管道启动失败"));
            qCritical() << "[CameraService] Failed to set pipeline to PLAYING";
            destroyPipeline();
        } else {
            setStatus(QStringLiteral("摄像头启动中..."));
        }
    }, Qt::QueuedConnection);
}

#ifdef HAS_OPENCV
cv::Mat CameraService::grabFrameMat() const
{
    QMutexLocker locker(&m_frameMutex);
    return m_lastFrame.empty() ? cv::Mat{} : m_lastFrame.clone();
}
#endif

// ─────────────────────────────────────────────────────────────────────────────
// 管道构建
// ─────────────────────────────────────────────────────────────────────────────

bool CameraService::buildPipeline()
{
    GError *err = nullptr;

#if defined(HAS_GST_GL)
    if (m_useGlPath) {
        // ── GL 路径 ───────────────────────────────────────────────────────────
        // 显示分支：
        //   NV12 1920×1080
        //   → aspectratiocrop（中心裁剪为 546:568 比例）
        //   → videoscale → videoflip(rotate-180)
        //   → glupload → glcolorconvert → qmlglsink
        //
        // AI 分支（与显示分支同裁剪/分辨率，便于 QML 人脸框与画面像素对齐）：
        //   NV12 1920×1080
        //   → aspectratiocrop（与显示相同 546:568）
        //   → videoscale → videoflip(rotate-180)
        //   → videoconvert BGR → appsink
        const QString ioSuffix = v4l2IoModeSuffix();
        const QString pipelineDesc = QStringLiteral(
            "v4l2src device=%1%2 "
            "! video/x-raw,format=NV12,width=%3,height=%4,framerate=%5/1 "
            "! tee name=t "

            "t. ! queue name=q_display leaky=downstream max-size-buffers=2 max-size-bytes=0 max-size-time=0 "
            "   ! aspectratiocrop aspect-ratio=%6/%7 "
            "   ! videoscale "
            "   ! video/x-raw,format=NV12,width=%6,height=%7 "
            "   ! videoflip method=rotate-180 "
            "   ! glupload ! glcolorconvert "
            "   ! qmlglsink name=my_qml_sink sync=false "

            "t. ! queue name=q_ai leaky=downstream max-size-buffers=2 max-size-bytes=0 max-size-time=0 "
            "   ! aspectratiocrop aspect-ratio=%6/%7 "
            "   ! videoscale "
            "   ! video/x-raw,format=NV12,width=%6,height=%7 "
            "   ! videoflip method=rotate-180 "
            "   ! videoconvert ! video/x-raw,format=BGR "
            "   ! appsink name=my_appsink emit-signals=true drop=true max-buffers=1 sync=false"
        )
        .arg(m_device).arg(ioSuffix)
        .arg(m_width).arg(m_height).arg(m_framerate)
        .arg(kDisplayWidth).arg(kDisplayHeight);

        qDebug() << "[CameraService] GL pipeline:" << pipelineDesc;

        m_pipeline = gst_parse_launch(pipelineDesc.toUtf8().constData(), &err);
        if (!m_pipeline || err) {
            QString msg = err ? QString::fromUtf8(err->message) : "gst_parse_launch failed";
            g_clear_error(&err);
            setStatus(QStringLiteral("管道创建失败: ") + msg);
            qCritical() << "[CameraService] Pipeline parse error:" << msg;
            m_pipeline = nullptr;
            return false;
        }

        m_qmlSink = gst_bin_get_by_name(GST_BIN(m_pipeline), kQmlSinkName);
        m_appSink = gst_bin_get_by_name(GST_BIN(m_pipeline), kAppSinkName);

        if (!m_qmlSink || !m_appSink) {
            qCritical() << "[CameraService] Required sink element not found:"
                        << "qmlSink=" << (void*)m_qmlSink
                        << "appSink=" << (void*)m_appSink;
            setStatus(QStringLiteral("管道元素缺失，请检查 GStreamer 插件"));
            destroyPipeline();
            return false;
        }
    } else
#endif
    {
        // ── CPU 回退路径 ──────────────────────────────────────────────────────
        const QString ioSuffix = v4l2IoModeSuffix();
        const QString pipelineDesc = QStringLiteral(
            "v4l2src device=%1%2 "
            "! video/x-raw,width=%3,height=%4,framerate=%5/1 "
            "! videoconvert ! video/x-raw,format=BGR "
            "! appsink name=my_appsink emit-signals=true drop=true max-buffers=1 sync=false"
        )
        .arg(m_device).arg(ioSuffix)
        .arg(kAiWidth).arg(kAiHeight).arg(m_framerate);

        qDebug() << "[CameraService] CPU pipeline:" << pipelineDesc;

        m_pipeline = gst_parse_launch(pipelineDesc.toUtf8().constData(), &err);
        if (!m_pipeline || err) {
            QString msg = err ? QString::fromUtf8(err->message) : "gst_parse_launch failed";
            g_clear_error(&err);
            setStatus(QStringLiteral("管道创建失败: ") + msg);
            qCritical() << "[CameraService] Pipeline parse error:" << msg;
            m_pipeline = nullptr;
            return false;
        }
        m_appSink = gst_bin_get_by_name(GST_BIN(m_pipeline), kAppSinkName);
        m_qmlSink = nullptr;
    }

    if (!m_appSink) {
        qCritical() << "[CameraService] appsink not found in pipeline";
        setStatus(QStringLiteral("appsink 元素未找到"));
        destroyPipeline();
        return false;
    }

    g_signal_connect(m_appSink, "new-sample",
                     G_CALLBACK(CameraService::onNewSampleStatic), this);

    GstBus *bus = gst_element_get_bus(m_pipeline);
    gst_bus_add_watch(bus, CameraService::onBusMessageStatic, this);
    gst_object_unref(bus);

    emit videoSinkChanged();
    qDebug() << "[CameraService] Pipeline built successfully";
    return true;
}

void CameraService::destroyPipeline()
{
    if (m_appSink) { gst_object_unref(m_appSink); m_appSink = nullptr; }
#ifdef HAS_GST_GL
    if (m_qmlSink) { gst_object_unref(m_qmlSink); m_qmlSink = nullptr; }
#endif
    if (m_pipeline) {
        gst_element_set_state(m_pipeline, GST_STATE_NULL);
        gst_object_unref(m_pipeline);
        m_pipeline = nullptr;
    }
}

void CameraService::applyWidgetBinding()
{
#ifdef HAS_GST_GL
    if (!m_qmlSink || !m_boundQmlItem) return;
    if (!qobject_cast<QQuickItem *>(m_boundQmlItem)) {
        qWarning() << "[CameraService] bindVideoItem: target is not QQuickItem";
        return;
    }
    g_object_set(m_qmlSink, "widget", m_boundQmlItem, nullptr);
    qDebug() << "[CameraService] qmlglsink widget bound to" << m_boundQmlItem;
#endif
}

// ─────────────────────────────────────────────────────────────────────────────
// GStreamer 回调
// ─────────────────────────────────────────────────────────────────────────────

GstFlowReturn CameraService::onNewSampleStatic(GstElement *appsink, gpointer userData)
{
    return static_cast<CameraService *>(userData)->onNewSample(appsink);
}

GstFlowReturn CameraService::onNewSample(GstElement *appsink)
{
    GstSample *sample = gst_app_sink_pull_sample(GST_APP_SINK(appsink));
    if (!sample) return GST_FLOW_OK;

    GstBuffer *buffer = gst_sample_get_buffer(sample);
    if (!buffer) { gst_sample_unref(sample); return GST_FLOW_OK; }

    GstVideoInfo vinfo;
    if (!gst_video_info_from_caps(&vinfo, gst_sample_get_caps(sample))) {
        gst_sample_unref(sample);
        return GST_FLOW_OK;
    }

    GstMapInfo mapInfo;
    if (!gst_buffer_map(buffer, &mapInfo, GST_MAP_READ)) {
        gst_sample_unref(sample);
        return GST_FLOW_OK;
    }

    const int width  = GST_VIDEO_INFO_WIDTH(&vinfo);
    const int height = GST_VIDEO_INFO_HEIGHT(&vinfo);
    const int stride = GST_VIDEO_INFO_PLANE_STRIDE(&vinfo, 0);

#ifdef HAS_OPENCV
    cv::Mat bgrFrame = cv::Mat(height, width, CV_8UC3,
                               mapInfo.data, static_cast<size_t>(stride)).clone();
#endif

    // CPU 显示路径：GL 未编译，或运行时降级后 m_useGlPath=false
    QImage rgb;
    if (!m_useGlPath) {
        rgb = QImage(mapInfo.data, width, height, stride, QImage::Format_RGB888).rgbSwapped();
    }

    gst_buffer_unmap(buffer, &mapInfo);
    gst_sample_unref(sample);

    tickFpsCounter();

#ifdef HAS_OPENCV
    {
        QMutexLocker locker(&m_frameMutex);
        m_lastFrame = bgrFrame;
    }
    emit frameReady(bgrFrame);
#endif

    if (!m_useGlPath && !rgb.isNull()) {
        {
            QMutexLocker locker(&m_imageMutex);
            m_lastImage = std::move(rgb);
            m_frameUrl  = QStringLiteral("image://camera/%1").arg(++m_frameSeq);
        }
        QMetaObject::invokeMethod(this, [this]() {
            emit frameUrlChanged();
        }, Qt::QueuedConnection);
    }

    return GST_FLOW_OK;
}

gboolean CameraService::onBusMessageStatic(GstBus *bus, GstMessage *msg, gpointer userData)
{
    static_cast<CameraService *>(userData)->onBusMessage(bus, msg);
    return TRUE;
}

void CameraService::onBusMessage(GstBus * /*bus*/, GstMessage *msg)
{
    switch (GST_MESSAGE_TYPE(msg)) {

    case GST_MESSAGE_STATE_CHANGED: {
        if (GST_MESSAGE_SRC(msg) != GST_OBJECT(m_pipeline)) break;
        GstState oldSt, newSt, pending;
        gst_message_parse_state_changed(msg, &oldSt, &newSt, &pending);
        qDebug() << "[CameraService] State:"
                 << gst_element_state_get_name(oldSt) << "->"
                 << gst_element_state_get_name(newSt);
        if (newSt == GST_STATE_PLAYING) {
            QMetaObject::invokeMethod(this, [this]() {
                setActive(true);
                setStatus(QStringLiteral("摄像头运行中"));
            }, Qt::QueuedConnection);
        } else if (newSt == GST_STATE_NULL || newSt == GST_STATE_READY) {
            QMetaObject::invokeMethod(this, [this]() {
                setActive(false);
            }, Qt::QueuedConnection);
        }
        break;
    }

    case GST_MESSAGE_ERROR: {
        GError *err = nullptr; gchar *dbg = nullptr;
        gst_message_parse_error(msg, &err, &dbg);
        QString errMsg = err ? QString::fromUtf8(err->message) : "Unknown error";
        g_clear_error(&err); g_free(dbg);
        qCritical() << "[CameraService] GST_ERROR:" << errMsg;
        QMetaObject::invokeMethod(this, [this, errMsg]() {
            setActive(false);
            setStatus(QStringLiteral("管道错误: ") + errMsg);
            emit errorOccurred(errMsg);
        }, Qt::QueuedConnection);
        break;
    }

    case GST_MESSAGE_WARNING: {
        GError *err = nullptr; gchar *dbg = nullptr;
        gst_message_parse_warning(msg, &err, &dbg);
        qWarning() << "[CameraService] GST_WARNING:" << (err ? err->message : "?");
        g_clear_error(&err); g_free(dbg);
        break;
    }

    case GST_MESSAGE_EOS:
        qWarning() << "[CameraService] EOS (unexpected for live source)";
        QMetaObject::invokeMethod(this, [this]() {
            setActive(false);
            setStatus(QStringLiteral("摄像头流结束"));
        }, Qt::QueuedConnection);
        break;

    default: break;
    }
}

// ─────────────────────────────────────────────────────────────────────────────

void CameraService::setStatus(const QString &text)
{
    if (m_statusText != text) {
        m_statusText = text;
        emit statusTextChanged();
    }
}

void CameraService::setActive(bool active)
{
    if (m_active != active) {
        m_active = active;
        emit activeChanged();
        if (!active) {
            m_measuredFps      = 0.0;
            m_fpsSampleFrames  = 0;
            m_fpsSampleStartMs = 0;
            emit measuredFpsChanged();
        }
    }
}
