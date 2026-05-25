#ifndef INTERCOMSERVICE_H
#define INTERCOMSERVICE_H

#include <QObject>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTimer>
#include <QByteArray>
#include <QProcess>

/**
 * @brief 对讲/可视电话服务 (RTP 音视频 + TCP 控制)
 *
 * 架构设计：
 * - TCP 线（端口 9900）：控制指令（呼叫/接听/挂断/开锁）
 * - RTP 线：
 *   · 单向视频：门禁机 → 室内机 (端口 5004)
 *   · 双向音频：门禁机 ↔ 室内机 (端口 5006/5008)
 *
 * 使用 GStreamer 管道实现 RTP 传输：
 * - 视频发送：v4l2src → mpph264enc（RK MPP 硬编，失败则 x264enc）→ rtph264pay → udpsink
 *   环境变量 INTERCOM_H264_ENCODER：mpp | x264 | auto（默认 auto：先试 MPP）
 * - 音频发送：alsasrc → opusenc → rtpopuspay → udpsink
 * - 音频接收：udpsrc → rtpopusdepay → opusdec → alsasink
 *
 * 目标开发板 IP: 192.168.31.180
 */
class IntercomService : public QObject
{
    Q_OBJECT

    Q_PROPERTY(bool connected    READ connected    NOTIFY connectedChanged)
    Q_PROPERTY(bool calling      READ calling       NOTIFY callingChanged)
    Q_PROPERTY(bool inCall       READ inCall        NOTIFY inCallChanged)
    Q_PROPERTY(QString statusText READ statusText   NOTIFY statusTextChanged)
    Q_PROPERTY(QString peerAddress READ peerAddress NOTIFY connectedChanged)
    Q_PROPERTY(int serverPort    READ serverPort    CONSTANT)
    Q_PROPERTY(QString targetHost READ targetHost   WRITE setTargetHost NOTIFY targetHostChanged)

public:
    explicit IntercomService(QObject *parent = nullptr);
    ~IntercomService() override;

    bool connected() const;
    bool calling() const { return m_calling; }
    bool inCall() const { return m_inCall; }
    QString statusText() const { return m_statusText; }
    QString peerAddress() const;
    int serverPort() const { return m_serverPort; }
    QString targetHost() const { return m_targetHost; }
    void setTargetHost(const QString &host);

    /// 启动 TCP 控制服务器监听
    Q_INVOKABLE bool startServer(int port = 9900);
    Q_INVOKABLE void stopServer();

    /// 连接到室内机 TCP 控制端口
    Q_INVOKABLE void connectToHost(const QString &host, int port = 9900);
    Q_INVOKABLE void disconnect();

    /// 发起呼叫（门禁机点击电话后调用）
    Q_INVOKABLE void startCall();
    /// 接听来电
    Q_INVOKABLE void acceptCall();
    /// 挂断
    Q_INVOKABLE void hangUp();
    /// 拒接
    Q_INVOKABLE void rejectCall();

    /// 发送开门指令
    Q_INVOKABLE void sendUnlockCommand();

signals:
    void connectedChanged();
    void callingChanged();
    void inCallChanged();
    void statusTextChanged();
    void targetHostChanged();

    void incomingCall(const QString &from);
    void callAccepted();
    void callRejected();
    void callEnded();
    void unlockRequested();

    void errorOccurred(const QString &message);

private slots:
    void onNewConnection();
    void onPeerReadyRead();
    void onPeerDisconnected();
    void onPeerError(QAbstractSocket::SocketError error);

private:
    // ── TCP 控制协议 ─────────────────────────────────────
    // 帧格式: [4B type][4B size][payload]
    static constexpr quint32 TYPE_CONTROL = 0x03;

    // 控制指令
    static constexpr quint8 CTRL_CALL_REQUEST = 0x10;
    static constexpr quint8 CTRL_CALL_ACCEPT  = 0x11;
    static constexpr quint8 CTRL_CALL_REJECT  = 0x12;
    static constexpr quint8 CTRL_CALL_HANGUP  = 0x13;
    static constexpr quint8 CTRL_UNLOCK       = 0x20;

    void sendPacket(quint32 type, const QByteArray &payload);
    void processPacket(quint32 type, const QByteArray &payload);
    void sendControl(quint8 cmd);
    void setStatus(const QString &text);
    void setPeerSocket(QTcpSocket *socket);

    // ── RTP GStreamer 管道 ────────────────────────────────
    void startRtpPipelines();
    void stopRtpPipelines();

    void *m_videoSendPipeline = nullptr;   // GstElement*
    void *m_audioSendPipeline = nullptr;   // GstElement*
    void *m_audioRecvPipeline = nullptr;   // GstElement*

    // ── RTP 端口配置 ─────────────────────────────────────
    static constexpr int RTP_VIDEO_PORT     = 5004;  // 视频发送到室内机
    static constexpr int RTP_AUDIO_SEND_PORT = 5006; // 音频发送到室内机
    static constexpr int RTP_AUDIO_RECV_PORT = 5008; // 从室内机接收音频

    // ── 成员变量 ─────────────────────────────────────────
    QTcpServer *m_server     = nullptr;
    QTcpSocket *m_peerSocket = nullptr;
    QByteArray  m_readBuffer;
    int         m_serverPort = 9900;
    QString     m_targetHost = "192.168.31.180";

    bool    m_calling = false;
    bool    m_inCall  = false;
    QString m_statusText;
};

#endif // INTERCOMSERVICE_H
