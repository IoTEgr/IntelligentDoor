#include <QGuiApplication>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QFile>
#include <QFileInfo>
#include <QDir>
#include <QString>

#include <algorithm>
#include <cerrno>
#include <cstring>

#include <sys/stat.h>
#include <unistd.h>

#include "NtpService.h"
#include "FingerprintService.h"
#include "UserService.h"
#include "CameraService.h"
#include "FaceRecognitionService.h"
#include "IntercomService.h"
#include "GpioService.h"
#include "Zw101TouchService.h"
#include "TtsService.h"

// OpenCV 元类型注册（跨线程 cv::Mat 信号传递必须）
#ifdef HAS_OPENCV
#include <QMetaType>
#include <opencv2/core/mat.hpp>
Q_DECLARE_METATYPE(cv::Mat)
#endif

// GStreamer 全局初始化
#ifdef HAS_GSTREAMER
#include <gst/gst.h>
#endif

namespace {

/** 用 POSIX 判断 Unix domain socket（用 stat 跟随符号链接，wayland-0 常为链接）。 */
static bool pathIsUnixSocket(const QString &path)
{
    struct stat st;
    if (::stat(path.toUtf8().constData(), &st) != 0)
        return false;
    return S_ISSOCK(st.st_mode);
}

/** Qt 要求 XDG_RUNTIME_DIR 为「真实目录」；/var/run、/run 常为 symlink 或非会话目录，会触发 QStandardPaths 告警并易与 GL 冲突。 */
static bool isBadWaylandRuntimeDir(const QString &rtIn)
{
    const QString rt = rtIn.trimmed();
    if (rt.isEmpty())
        return true;
    if (rt == QLatin1String("/var/run") || rt == QLatin1String("/run"))
        return true;
    if (rt.startsWith(QLatin1String("/run")) && !rt.startsWith(QLatin1String("/run/user/")))
        return true;
    return false;
}

/**
 * 供 XDG_RUNTIME_DIR。
 * - socket 在 /run/user/<uid>/ 下（含指向 /run/wayland-0 的 symlink）时必须用「逻辑路径」父目录，
 *   勿用 canonical：否则会变成 /run，Qt+qmlglsink 仍易异常。
 * - 其它情况再用 canonical（如 /var/run/... 解析到真实会话目录）。
 */
static QString runtimeDirFromSocketPath(const QString &sockPath)
{
    if (sockPath.isEmpty())
        return {};
    const QString absParent = QFileInfo(sockPath).absolutePath();
    if (absParent.startsWith(QLatin1String("/run/user/")))
        return absParent;

    const QString canon = QFileInfo(sockPath).canonicalFilePath();
    if (!canon.isEmpty()) {
        const QString d = QFileInfo(canon).path();
        if (!d.isEmpty() && !isBadWaylandRuntimeDir(d))
            return d;
    }
    return absParent;
}

/**
 * 无 elogind 时套接字常在 /run/wayland-0 或仅 /var/run/wayland-0（仍导致 XDG=/var/run，Qt 报错）。
 * 建 /run/user/<euid> 并 symlink 到实际套接字（绝对路径），便于 XDG=/run/user/<euid> + GPU。
 */
static void ensureSessionWaylandBridge()
{
    // 部分嵌入式镜像不预建 /run/user；mkdir 只能创建最后一级，
    // 父目录不存在时会返回 ENOENT（非 EEXIST），导致后续无法建立 symlink。
    ::mkdir("/run/user", 0755); // 忽略错误（已存在则无害）

    const QString ru = QStringLiteral("/run/user/") + QString::number(static_cast<qint64>(::geteuid()));
    const QString userWl = ru + QStringLiteral("/wayland-0");

    if (::mkdir(ru.toUtf8().constData(), 0700) != 0 && errno != EEXIST)
        return;
    if (pathIsUnixSocket(userWl))
        return;

    static const QStringList kSources = {
        QStringLiteral("/run/wayland-0"),
        QStringLiteral("/var/run/wayland-0"),
        QStringLiteral("/tmp/wayland-0"),
    };
    QString targetAbs;
    for (const QString &src : kSources) {
        if (!pathIsUnixSocket(src))
            continue;
        targetAbs = QFileInfo(src).canonicalFilePath();
        if (targetAbs.isEmpty())
            targetAbs = src;
        break;
    }
    if (targetAbs.isEmpty())
        return;

    ::unlink(userWl.toUtf8().constData());
    if (::symlink(targetAbs.toUtf8().constData(), userWl.toUtf8().constData()) != 0)
        qWarning() << "[Main] ensureSessionWaylandBridge: symlink failed:"
                   << QString::fromLocal8Bit(::strerror(errno));
}

/**
 * 查找 Wayland compositor socket。
 * 必须先扫 /run/user/<uid>/wayland-0：Weston 会话目录在此，XDG_RUNTIME_DIR 应为 /run/user/0 而非 /run。
 * /run/wayland-0 仅作兜底（且会导致 XDG=/run，Qt/Wayland 与 qmlglsink 易异常）。
 */
static QString findWaylandSocketPath()
{
    if (!qEnvironmentVariableIsEmpty("WAYLAND_DISPLAY")) {
        const QString name = QString::fromUtf8(qgetenv("WAYLAND_DISPLAY"));
        const QString rtStr = QString::fromUtf8(qgetenv("XDG_RUNTIME_DIR")).trimmed();
        // 勿信任 WAYLAND_DISPLAY + XDG=/var/run：socket 可能存在但 Qt 拒绝该 runtime 目录
        if (!isBadWaylandRuntimeDir(rtStr)) {
            const QString p = rtStr + QLatin1Char('/') + name;
            if (pathIsUnixSocket(p))
                return p;
        }
    }

    QDir runUser(QStringLiteral("/run/user"));
    if (runUser.exists()) {
        QStringList uids = runUser.entryList(QDir::Dirs | QDir::NoDotAndDotDot);
        std::sort(uids.begin(), uids.end(), [](const QString &a, const QString &b) {
            return a.toInt() < b.toInt();
        });
        for (const QString &uid : uids) {
            const QString p = runUser.filePath(uid + QStringLiteral("/wayland-0"));
            if (pathIsUnixSocket(p))
                return p;
        }
    }

    static const QStringList fixed = {
        QStringLiteral("/var/run/wayland-0"),
        QStringLiteral("/tmp/wayland-0"),
        QStringLiteral("/run/wayland-0"), // 最后：对应 XDG 常为 /run，非 Weston 首选
    };
    for (const QString &p : fixed) {
        if (pathIsUnixSocket(p))
            return p;
    }

    const QString rtStr = QString::fromUtf8(qgetenv("XDG_RUNTIME_DIR")).trimmed();
    if (!isBadWaylandRuntimeDir(rtStr)) {
        const QString p = rtStr + QStringLiteral("/wayland-0");
        if (pathIsUnixSocket(p))
            return p;
    }
    return {};
}

/**
 * profile 可能只 export QT_QPA_PLATFORM=wayland，未带 WAYLAND_DISPLAY；或 XDG_RUNTIME_DIR=/var/run
 * 与 Qt 不兼容。此时根据 socket 补全，否则 Wayland EGL + qmlglsink 易崩溃。
 */
static void syncWaylandEnvFromSocket()
{
    const QByteArray qpa = qgetenv("QT_QPA_PLATFORM");
    if (!qpa.startsWith("wayland"))
        return;

    ensureSessionWaylandBridge();

    const QByteArray wd = qgetenv("WAYLAND_DISPLAY");
    const QByteArray rt = qgetenv("XDG_RUNTIME_DIR");
    const QString rtStr = QString::fromUtf8(rt).trimmed();

    bool needFix = wd.isEmpty();
    if (!needFix && !rtStr.isEmpty() && !wd.isEmpty()) {
        const QString full = rtStr + QLatin1Char('/') + QString::fromUtf8(wd);
        if (!pathIsUnixSocket(full))
            needFix = true;
    }
    if (!needFix && isBadWaylandRuntimeDir(rtStr))
        needFix = true;

    if (!needFix)
        return;

    QString sock = findWaylandSocketPath();
    if (sock.isEmpty()) {
        qWarning() << "[Main] QT_QPA_PLATFORM=wayland but no compositor socket found; "
                      "check Weston is running and /run/user/*/wayland-0 exists";
        return;
    }
    QFileInfo fi(sock);
    QString runtimeStr = runtimeDirFromSocketPath(sock);
    if (isBadWaylandRuntimeDir(runtimeStr)) {
        QDir ru(QStringLiteral("/run/user"));
        if (ru.exists()) {
            QStringList uids = ru.entryList(QDir::Dirs | QDir::NoDotAndDotDot);
            std::sort(uids.begin(), uids.end(), [](const QString &a, const QString &b) {
                return a.toInt() < b.toInt();
            });
            for (const QString &uid : uids) {
                const QString p = ru.filePath(uid + QStringLiteral("/wayland-0"));
                if (pathIsUnixSocket(p)) {
                    sock = p;
                    fi.setFile(sock);
                    runtimeStr = runtimeDirFromSocketPath(sock);
                    break;
                }
            }
        }
    }
    if (isBadWaylandRuntimeDir(runtimeStr)) {
        ensureSessionWaylandBridge();
        sock = findWaylandSocketPath();
        if (!sock.isEmpty()) {
            fi.setFile(sock);
            runtimeStr = runtimeDirFromSocketPath(sock);
        }
    }
    qputenv("WAYLAND_DISPLAY", fi.fileName().toUtf8());
    qputenv("XDG_RUNTIME_DIR", runtimeStr.toUtf8());
}

/** 清理旧镜像 / profile 里遗留的环境，避免 v4l2 dmabuf + qmlglsink 组合崩溃与 Qt runtime 警告。 */
static void sanitizeLaunchEnvironment()
{
    const QByteArray home = qgetenv("HOME");
    const QString homeStr = QString::fromUtf8(home).trimmed();
    // HOME=/ 时 Qt 会得到 //.local/share/...；桌面启动也常空 HOME
    if (homeStr.isEmpty() || homeStr == QLatin1String("/"))
        qputenv("HOME", "/root");

    // 旧版曾建议 export CAMERA_V4L2_IO_MODE=dmabuf；在 RK3568 + qmlglsink 上极易 segfault
    if (qEnvironmentVariableIntValue("CAMERA_FORCE_DMABUF") != 1) {
        const QByteArray io = qgetenv("CAMERA_V4L2_IO_MODE").toLower();
        if (io == "dmabuf") {
            qunsetenv("CAMERA_V4L2_IO_MODE");
            qWarning() << "[Main] Cleared inherited CAMERA_V4L2_IO_MODE=dmabuf "
                          "(set CAMERA_FORCE_DMABUF=1 to keep it)";
        }
    }
    qunsetenv("GST_V4L2_IO_MODE");

    const QByteArray xdg = qgetenv("XDG_RUNTIME_DIR");
    const QByteArray qpa = qgetenv("QT_QPA_PLATFORM");
    if (qEnvironmentVariableIsEmpty("XDG_RUNTIME_DIR") && qpa.startsWith("eglfs"))
        qputenv("XDG_RUNTIME_DIR", "/tmp");
}

} // namespace

int main(int argc, char *argv[])
{
    ensureSessionWaylandBridge();

    // Weston 已占用 DRM/KMS 时，必须用 Qt Wayland 客户端 + wayland-egl，
    // 再与 qmlglsink 共用合成器的 EGL；强制 eglfs 会与 Weston 争显存/设备节点并易 segfault。
    if (qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM")) {
        const QString sockPath = findWaylandSocketPath();
        if (!sockPath.isEmpty()) {
            qputenv("QT_QPA_PLATFORM", "wayland");
            const QFileInfo fi(sockPath);
            const QByteArray runtime = runtimeDirFromSocketPath(sockPath).toUtf8();
            const QByteArray display = fi.fileName().toUtf8();
            if (qEnvironmentVariableIsEmpty("WAYLAND_DISPLAY"))
                qputenv("WAYLAND_DISPLAY", display);
            // 板子上常把 XDG_RUNTIME_DIR 指到 /var/run，与 Weston 实际 socket 目录不一致，必须对齐
            if (qgetenv("XDG_RUNTIME_DIR") != runtime)
                qputenv("XDG_RUNTIME_DIR", runtime);
        } else {
            qputenv("QT_QPA_PLATFORM", "eglfs");
        }
    }

    syncWaylandEnvFromSocket();

    const QByteArray qpa = qgetenv("QT_QPA_PLATFORM");
    if (qpa == "eglfs" || qpa.startsWith("eglfs:")) {
        qunsetenv("WAYLAND_DISPLAY");
        qunsetenv("DISPLAY");
    }

    sanitizeLaunchEnvironment();

#ifdef HAS_QT_VIRTUALKEYBOARD
    // Wayland 下 Qt 官方提示：qtvirtualkeyboard 应在合成器侧配置 IM 模块；
    // 客户端强设（含 profile.d 继承）易与旋转 UI 冲突并触发异常。姓名输入用 QML 自建键盘。
    {
        const QByteArray qpaIm = qgetenv("QT_QPA_PLATFORM");
        if (qpaIm.startsWith("wayland")) {
            if (qgetenv("QT_IM_MODULE") == QByteArray("qtvirtualkeyboard"))
                qunsetenv("QT_IM_MODULE");
        } else if (qEnvironmentVariableIsEmpty("QT_IM_MODULE")) {
            qputenv("QT_IM_MODULE", QByteArray("qtvirtualkeyboard"));
        }
    }
#endif

    qDebug() << "[Main] QPA=" << qgetenv("QT_QPA_PLATFORM")
             << "WAYLAND_DISPLAY=" << qgetenv("WAYLAND_DISPLAY")
             << "XDG_RUNTIME_DIR=" << qgetenv("XDG_RUNTIME_DIR")
             << "CAMERA_FORCE_CPU=" << qgetenv("CAMERA_FORCE_CPU")
             << "CAMERA_V4L2_IO_MODE=" << qgetenv("CAMERA_V4L2_IO_MODE");

    // ── GStreamer 初始化 ────────────────────────────────────────────────────
    // 在 QApplication 之前初始化，确保 GStreamer GL 上下文与 Qt GL 协调
    // CameraService 构造函数中也会调用 gst_init_check（幂等）
#ifdef HAS_GSTREAMER
    gst_init(&argc, &argv);
#endif

#ifdef HAS_GST_GL
    // qmlglsink 插件懒加载（gst_parse_launch 时），但 QML 解析阶段就需要
    // GstGLVideoItem 类型已注册（import org.freedesktop.gstreamer.GLVideoItem 1.0）。
    // 在 QQmlApplicationEngine 创建之前主动 preload，确保类型注册时机正确。
    {
        GstElementFactory *qmlglFactory = gst_element_factory_find("qmlglsink");
        if (qmlglFactory) {
            gst_plugin_feature_load(GST_PLUGIN_FEATURE(qmlglFactory));
            gst_object_unref(qmlglFactory);
            qDebug() << "[Main] qmlgl plugin preloaded, GstGLVideoItem QML type registered";
        } else {
            qWarning() << "[Main] qmlglsink not found in GStreamer registry; "
                          "forcing CPU path (CAMERA_FORCE_CPU=1)";
            qputenv("CAMERA_FORCE_CPU", "1");
        }
    }
#endif

    QGuiApplication app(argc, argv);
    app.setOrganizationName("SmartHome");
    app.setApplicationName("IntelligentDoor");

    // 设置全局默认字体：Noto Sans CJK SC 在主流嵌入式 Linux 上均有中文支持
    // 若未安装则 Qt 自动回退到系统 sans-serif 字体
    {
        QFont f = app.font();
        f.setFamily(QStringLiteral("Noto Sans CJK SC"));
        app.setFont(f);
    }

    // ── 注册跨线程元类型 ────────────────────────────────────────────────────
#ifdef HAS_OPENCV
    qRegisterMetaType<cv::Mat>("cv::Mat");
#endif

    // ── 创建 C++ 单例服务 ───────────────────────────────────────────────────
    NtpService             ntpService;
    FingerprintService     fingerprintService;
    UserService            userService;
    CameraService          cameraService;
    FaceRecognitionService faceRecognitionService;
    IntercomService        intercomService;
    GpioService        gpioService;
    Zw101TouchService  zw101TouchService;
    TtsService         ttsService;

    // 关联人脸识别与摄像头（GStreamer appsink 信号驱动）
    faceRecognitionService.setCameraService(&cameraService);
    faceRecognitionService.setUserService(&userService);

    // 启动 TCP 控制服务器监听
    intercomService.startServer(9900);

    // 连接开锁信号：对讲开锁 → GPIO 继电器
    QObject::connect(&intercomService, &IntercomService::unlockRequested,
                     &gpioService, &GpioService::unlock);

    // 人脸验证成功后的开锁与播报由 QML（ButtonPanel）统一处理，避免与 C++ 重复开锁/重复 TTS

    // 指纹验证成功：开锁 / 灵动岛 / TTS 由 ButtonPanel.qml 统一处理

    // ZW101 / AS608 类模块默认 57600；可用环境变量覆盖：FINGERPRINT_PORT、FINGERPRINT_BAUD
    {
        const QByteArray portEnv = qgetenv("FINGERPRINT_PORT");
        const QByteArray baudEnv = qgetenv("FINGERPRINT_BAUD");
        const QString port = portEnv.isEmpty() ? QStringLiteral("/dev/ttyS0") : QString::fromUtf8(portEnv);
        int baud = 57600;
        if (!baudEnv.isEmpty()) {
            bool ok = false;
            const int b = QString::fromUtf8(baudEnv).toInt(&ok);
            if (ok && b > 0)
                baud = b;
        }
        if (!fingerprintService.open(port, baud))
            qWarning() << "[Main] fingerprint open failed" << port << baud
                       << "(try FINGERPRINT_PORT=/dev/ttyS1 FINGERPRINT_BAUD=57600)";
    }

    zw101TouchService.setFingerprintService(&fingerprintService);
    zw101TouchService.startWatching();

    QQmlApplicationEngine engine;

    // ── 注册摄像头 image provider（CPU 路径下 QML Image 通过此拉帧）─────────
    // image://camera/<seq>  seq 由 CameraService 每帧自增，QML Image source 变更
    // 即触发重新 request，从而获取最新帧
    engine.addImageProvider(QStringLiteral("camera"),
                            new CameraImageProvider(&cameraService));

    // ── 注册单例到 QML 上下文（Qt5 用 setContextProperty）───────────────────
    engine.rootContext()->setContextProperty("NtpService",             &ntpService);
    engine.rootContext()->setContextProperty("FingerprintService",     &fingerprintService);
    engine.rootContext()->setContextProperty("UserService",            &userService);
    engine.rootContext()->setContextProperty("CameraService",          &cameraService);
    engine.rootContext()->setContextProperty("FaceRecognitionService", &faceRecognitionService);
    engine.rootContext()->setContextProperty("IntercomService",        &intercomService);
    engine.rootContext()->setContextProperty("GpioService",            &gpioService);
    engine.rootContext()->setContextProperty("Zw101TouchService",      &zw101TouchService);
    engine.rootContext()->setContextProperty("TtsService",             &ttsService);

    // Qt5 用 load(QUrl) 而非 loadFromModule()
    engine.load(QUrl(QStringLiteral("qrc:/qml/Main.qml")));
    if (engine.rootObjects().isEmpty()) {
        qCritical() << "[Main] Failed to load QML root object, exiting";
        return -1;
    }

    return QCoreApplication::exec();
}
