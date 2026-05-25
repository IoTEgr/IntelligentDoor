#include "IntercomService.h"
#include <QDebug>
#include <QtEndian>

#ifdef Q_OS_LINUX
#include <gst/gst.h>

namespace {

/**
 * 解析 GStreamer 管道描述；失败时打印原因并返回 nullptr。
 */
GstElement *parsePipelineOrNull(const QString &desc, const char *labelForLog)
{
    GError *err = nullptr;
    GstElement *pipeline =
        gst_parse_launch(desc.toUtf8().constData(), &err);
    if (!pipeline || err) {
        qWarning() << "[Intercom]" << labelForLog << "pipeline parse failed:"
                   << (err ? QString::fromUtf8(err->message) : QStringLiteral("unknown"));
        if (pipeline) {
            gst_object_unref(pipeline);
            pipeline = nullptr;
        }
        if (err)
            g_error_free(err);
        return nullptr;
    }
    return pipeline;
}

} // namespace

#endif

IntercomService::IntercomService(QObject *parent)
    : QObject(parent)
{
    m_server = new QTcpServer(this);
    connect(m_server, &QTcpServer::newConnection, this, &IntercomService::onNewConnection);

#ifdef Q_OS_LINUX
    if (!gst_is_initialized())
        gst_init(nullptr, nullptr);
#endif
}

IntercomService::~IntercomService()
{
    hangUp();
    stopRtpPipelines();
    stopServer();
}

// ── 属性 ──────────────────────────────────────────────────

bool IntercomService::connected() const
{
    return m_peerSocket && m_peerSocket->state() == QAbstractSocket::ConnectedState;
}

void IntercomService::setTargetHost(const QString &host)
{
    if (m_targetHost == host) return;
    m_targetHost = host;
    emit targetHostChanged();
}

// ── TCP 控制服务端 ────────────────────────────────────────

bool IntercomService::startServer(int port)
{
    if (m_server->isListening())
        m_server->close();

    m_serverPort = port;
    bool ok = m_server->listen(QHostAddress::Any, port);
    if (ok) {
        setStatus(QStringLiteral("TCP 控制监听端口 %1").arg(port));
        qDebug() << "[Intercom] TCP server listening on port" << port;
    } else {
        setStatus("监听失败: " + m_server->errorString());
        qWarning() << "[Intercom] Listen failed:" << m_server->errorString();
    }
    return ok;
}

void IntercomService::stopServer()
{
    if (m_server->isListening())
        m_server->close();
    setStatus("服务已停止");
}

// ── TCP 客户端连接 ────────────────────────────────────────

void IntercomService::connectToHost(const QString &host, int port)
{
    if (m_peerSocket && m_peerSocket->state() == QAbstractSocket::ConnectedState) {
        m_peerSocket->disconnectFromHost();
    }

    auto *socket = new QTcpSocket(this);
    setPeerSocket(socket);
    setStatus("正在连接 " + host + "...");
    socket->connectToHost(host, port);
}

void IntercomService::disconnect()
{
    hangUp();
    if (m_peerSocket) {
        m_peerSocket->disconnectFromHost();
    }
}

// ── 通话控制 ──────────────────────────────────────────────

void IntercomService::startCall()
{
    // 门禁机点击电话后：先建立 TCP 连接，再发送呼叫请求
    if (!connected()) {
        // 主动连接到室内机
        connectToHost(m_targetHost, m_serverPort);
        // 等待连接成功后再发呼叫请求
        if (m_peerSocket) {
            auto *connPtr = new QMetaObject::Connection();
            *connPtr = QObject::connect(m_peerSocket, &QTcpSocket::connected, this, [this, connPtr]() {
                QObject::disconnect(*connPtr);
                delete connPtr;
                m_calling = true;
                emit callingChanged();
                sendControl(CTRL_CALL_REQUEST);
                setStatus("呼叫中...");
            });
        }
        return;
    }

    m_calling = true;
    emit callingChanged();
    sendControl(CTRL_CALL_REQUEST);
    setStatus("呼叫中...");
}

void IntercomService::acceptCall()
{
    if (!connected()) return;
    m_calling = false;
    m_inCall = true;
    emit callingChanged();
    emit inCallChanged();
    sendControl(CTRL_CALL_ACCEPT);
    setStatus("通话中");
    emit callAccepted();

    // 室内机同意后，启动 RTP 音视频管道
    startRtpPipelines();
}

void IntercomService::rejectCall()
{
    if (!connected()) return;
    m_calling = false;
    emit callingChanged();
    sendControl(CTRL_CALL_REJECT);
    setStatus("已拒绝");
    emit callRejected();
}

void IntercomService::hangUp()
{
    if (m_inCall || m_calling) {
        // 停止 RTP 管道
        stopRtpPipelines();

        if (connected())
            sendControl(CTRL_CALL_HANGUP);
        m_inCall = false;
        m_calling = false;
        emit inCallChanged();
        emit callingChanged();
        emit callEnded();
        setStatus("通话结束");
    }
}

void IntercomService::sendUnlockCommand()
{
    if (!connected()) return;
    sendControl(CTRL_UNLOCK);
    qDebug() << "[Intercom] Sent unlock command via TCP";
}

// ── RTP GStreamer 管道 ────────────────────────────────────

void IntercomService::startRtpPipelines()
{
#ifdef Q_OS_LINUX
    qDebug() << "[Intercom] Starting RTP pipelines to" << m_targetHost;

    GError *error = nullptr;

    // ── 视频发送：优先 RK MPP 硬编（mpph264enc），解析失败则回退 x264enc ──
    // INTERCOM_H264_ENCODER=mpp | x264 | auto（默认 auto）
    const QByteArray encChoice = qgetenv("INTERCOM_H264_ENCODER").trimmed().toLower();

    const QString mppPipeline = QStringLiteral(
        "v4l2src device=/dev/video0 "
        "! video/x-raw,width=640,height=480,framerate=25/1 "
        "! videoconvert ! video/x-raw,format=NV12 "
        "! mpph264enc rc-mode=cbr bps=800000 gop=30 profile=baseline "
        "! h264parse ! rtph264pay config-interval=1 pt=96 "
        "! udpsink host=%1 port=%2 sync=false"
    ).arg(m_targetHost).arg(RTP_VIDEO_PORT);

    const QString x264Pipeline = QStringLiteral(
        "v4l2src device=/dev/video0 "
        "! video/x-raw,width=640,height=480,framerate=25/1 "
        "! videoconvert "
        "! x264enc tune=zerolatency bitrate=800 speed-preset=ultrafast "
            "key-int-max=30 "
        "! video/x-h264,profile=baseline "
        "! rtph264pay config-interval=1 pt=96 "
        "! udpsink host=%1 port=%2 sync=false"
    ).arg(m_targetHost).arg(RTP_VIDEO_PORT);

    GstElement *videoPipe = nullptr;
    if (encChoice == "x264") {
        videoPipe = parsePipelineOrNull(x264Pipeline, "x264enc");
    } else if (encChoice == "mpp") {
        videoPipe = parsePipelineOrNull(mppPipeline, "mpph264enc");
    } else {
        if (encChoice != "auto" && !encChoice.isEmpty())
            qWarning() << "[Intercom] Unknown INTERCOM_H264_ENCODER=" << encChoice
                       << "using auto (mpp then x264)";
        videoPipe = parsePipelineOrNull(mppPipeline, "mpph264enc");
        if (!videoPipe)
            videoPipe = parsePipelineOrNull(x264Pipeline, "x264enc(fallback)");
    }

    m_videoSendPipeline = videoPipe;
    if (m_videoSendPipeline) {
        gst_element_set_state(static_cast<GstElement*>(m_videoSendPipeline), GST_STATE_PLAYING);
        qDebug() << "[Intercom] Video send pipeline started";
    } else {
        qWarning() << "[Intercom] Video send pipeline could not be created";
    }

    // ── 音频发送管道：alsasrc → Opus 编码 → RTP → UDP ──
    QString audioSendPipeline = QStringLiteral(
        "alsasrc device=hw:3,0 "
        "! audio/x-raw,rate=48000,channels=1,format=S16LE "
        "! audioconvert "
        "! opusenc bitrate=64000 frame-size=20 "
        "! rtpopuspay pt=111 "
        "! udpsink host=%1 port=%2 sync=false"
    ).arg(m_targetHost).arg(RTP_AUDIO_SEND_PORT);

    m_audioSendPipeline = gst_parse_launch(audioSendPipeline.toUtf8().constData(), &error);
    if (error) {
        qWarning() << "[Intercom] Audio send pipeline error:" << error->message;
        g_error_free(error);
        error = nullptr;
    } else {
        gst_element_set_state(static_cast<GstElement*>(m_audioSendPipeline), GST_STATE_PLAYING);
        qDebug() << "[Intercom] Audio send pipeline started";
    }

    // ── 音频接收管道：UDP → RTP 解包 → Opus 解码 → 播放 ──
    QString audioRecvPipeline = QStringLiteral(
        "udpsrc port=%1 "
        "caps=\"application/x-rtp,media=audio,encoding-name=OPUS,payload=111\" "
        "! rtpopusdepay "
        "! opusdec "
        "! audioconvert "
        "! alsasink device=default sync=false"
    ).arg(RTP_AUDIO_RECV_PORT);

    m_audioRecvPipeline = gst_parse_launch(audioRecvPipeline.toUtf8().constData(), &error);
    if (error) {
        qWarning() << "[Intercom] Audio recv pipeline error:" << error->message;
        g_error_free(error);
        error = nullptr;
    } else {
        gst_element_set_state(static_cast<GstElement*>(m_audioRecvPipeline), GST_STATE_PLAYING);
        qDebug() << "[Intercom] Audio recv pipeline started";
    }

    qDebug() << "[Intercom] All RTP pipelines started";
#else
    qDebug() << "[Intercom] RTP pipelines not available on non-Linux platform";
#endif
}

void IntercomService::stopRtpPipelines()
{
#ifdef Q_OS_LINUX
    auto stopAndFree = [](void *&pipeline) {
        if (pipeline) {
            gst_element_set_state(static_cast<GstElement*>(pipeline), GST_STATE_NULL);
            gst_object_unref(static_cast<GstElement*>(pipeline));
            pipeline = nullptr;
        }
    };

    stopAndFree(m_videoSendPipeline);
    stopAndFree(m_audioSendPipeline);
    stopAndFree(m_audioRecvPipeline);

    qDebug() << "[Intercom] All RTP pipelines stopped";
#endif
}

// ── TCP 数据发送 ──────────────────────────────────────────

void IntercomService::sendPacket(quint32 type, const QByteArray &payload)
{
    if (!m_peerSocket || m_peerSocket->state() != QAbstractSocket::ConnectedState)
        return;

    QByteArray header(8, 0);
    qToBigEndian(type, header.data());
    qToBigEndian(static_cast<quint32>(payload.size()), header.data() + 4);

    m_peerSocket->write(header);
    m_peerSocket->write(payload);
}

void IntercomService::sendControl(quint8 cmd)
{
    QByteArray payload;
    payload.append(static_cast<char>(cmd));
    sendPacket(TYPE_CONTROL, payload);
}

// ── TCP 连接管理 ──────────────────────────────────────────

void IntercomService::onNewConnection()
{
    QTcpSocket *socket = m_server->nextPendingConnection();
    if (!socket) return;

    if (m_peerSocket && m_peerSocket->state() == QAbstractSocket::ConnectedState) {
        socket->disconnectFromHost();
        socket->deleteLater();
        return;
    }

    setPeerSocket(socket);
    setStatus("已连接: " + socket->peerAddress().toString());
    qDebug() << "[Intercom] Peer connected:" << socket->peerAddress().toString();
}

void IntercomService::setPeerSocket(QTcpSocket *socket)
{
    if (m_peerSocket) {
        m_peerSocket->disconnectFromHost();
        m_peerSocket->deleteLater();
    }

    m_peerSocket = socket;
    m_readBuffer.clear();

    connect(socket, &QTcpSocket::readyRead, this, &IntercomService::onPeerReadyRead);
    connect(socket, &QTcpSocket::disconnected, this, &IntercomService::onPeerDisconnected);
    connect(socket, &QTcpSocket::errorOccurred, this, &IntercomService::onPeerError);
    connect(socket, &QTcpSocket::connected, this, [this]() {
        setStatus("已连接: " + m_peerSocket->peerAddress().toString());
        emit connectedChanged();
    });

    emit connectedChanged();
}

void IntercomService::onPeerReadyRead()
{
    m_readBuffer.append(m_peerSocket->readAll());

    // 解析数据帧: [4B type][4B size][payload]
    while (m_readBuffer.size() >= 8) {
        quint32 type = qFromBigEndian<quint32>(m_readBuffer.constData());
        quint32 size = qFromBigEndian<quint32>(m_readBuffer.constData() + 4);

        if (size > 1024 * 1024) {
            qWarning() << "[Intercom] Frame too large, resetting buffer";
            m_readBuffer.clear();
            return;
        }

        if (static_cast<quint32>(m_readBuffer.size()) < 8 + size)
            return;

        QByteArray payload = m_readBuffer.mid(8, size);
        m_readBuffer.remove(0, 8 + size);

        processPacket(type, payload);
    }
}

void IntercomService::processPacket(quint32 type, const QByteArray &payload)
{
    switch (type) {
    case TYPE_CONTROL:
        if (payload.isEmpty()) break;
        switch (static_cast<quint8>(payload[0])) {
        case CTRL_CALL_REQUEST:
            m_calling = true;
            emit callingChanged();
            emit incomingCall(peerAddress());
            setStatus("来电: " + peerAddress());
            break;
        case CTRL_CALL_ACCEPT:
            m_calling = false;
            m_inCall = true;
            emit callingChanged();
            emit inCallChanged();
            emit callAccepted();
            setStatus("通话中");
            // 对方接听，启动 RTP 管道
            startRtpPipelines();
            break;
        case CTRL_CALL_REJECT:
            m_calling = false;
            emit callingChanged();
            emit callRejected();
            setStatus("对方已拒绝");
            break;
        case CTRL_CALL_HANGUP:
            stopRtpPipelines();
            m_calling = false;
            m_inCall = false;
            emit callingChanged();
            emit inCallChanged();
            emit callEnded();
            setStatus("通话结束");
            break;
        case CTRL_UNLOCK:
            emit unlockRequested();
            qDebug() << "[Intercom] Unlock requested by peer";
            break;
        }
        break;

    default:
        qWarning() << "[Intercom] Unknown packet type:" << type;
    }
}

void IntercomService::onPeerDisconnected()
{
    stopRtpPipelines();

    if (m_inCall || m_calling) {
        m_inCall = false;
        m_calling = false;
        emit inCallChanged();
        emit callingChanged();
        emit callEnded();
    }
    setStatus("连接已断开");
    emit connectedChanged();
    qDebug() << "[Intercom] Peer disconnected";
}

void IntercomService::onPeerError(QAbstractSocket::SocketError error)
{
    Q_UNUSED(error)
    QString msg = m_peerSocket ? m_peerSocket->errorString() : "未知错误";
    setStatus("连接错误: " + msg);
    emit errorOccurred(msg);
}

QString IntercomService::peerAddress() const
{
    if (m_peerSocket && m_peerSocket->state() == QAbstractSocket::ConnectedState)
        return m_peerSocket->peerAddress().toString();
    return {};
}

void IntercomService::setStatus(const QString &text)
{
    if (m_statusText != text) {
        m_statusText = text;
        emit statusTextChanged();
    }
}
