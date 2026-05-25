#ifndef FINGERPRINTSERVICE_H
#define FINGERPRINTSERVICE_H

#include <QObject>
#include <QQmlEngine>
#include <QTimer>
#include <QByteArray>

#ifdef HAS_SERIALPORT
#include <QSerialPort>
#else
// 前置声明，桌面开发无 SerialPort 时也能编译
class QSerialPort;
#endif

/**
 * @brief ZW101 指纹传感器通信服务
 *
 * 通过串口与 ZW101 指纹模块通信，支持：
 * - 指纹录入（enroll）
 * - 指纹验证（verify）
 * - 指纹删除（remove）
 * - 查询已注册指纹数量
 *
 * ZW101 使用自定义协议帧：
 *   帧头(2B) + 地址(4B) + 标识(1B) + 长度(2B) + 数据(N) + 校验(2B)
 */
class FingerprintService : public QObject
{
    Q_OBJECT

    Q_PROPERTY(bool connected    READ connected    NOTIFY connectedChanged)
    Q_PROPERTY(bool enrolling    READ enrolling    NOTIFY enrollingChanged)
    Q_PROPERTY(bool verifying    READ verifying    NOTIFY verifyingChanged)
    Q_PROPERTY(int  enrollStep   READ enrollStep   NOTIFY enrollStepChanged)
    Q_PROPERTY(QString statusText READ statusText  NOTIFY statusTextChanged)

public:
    explicit FingerprintService(QObject *parent = nullptr);
    ~FingerprintService() override;

    bool connected() const { return m_connected; }
    bool enrolling() const { return m_enrolling; }
    bool verifying() const { return m_verifying; }
    int  enrollStep() const { return m_enrollStep; }
    QString statusText() const { return m_statusText; }

    /// 打开串口连接
    Q_INVOKABLE bool open(const QString &portName = "/dev/ttyS0", int baudRate = 57600);
    /// 关闭串口
    Q_INVOKABLE void close();

    /// 开始录入指纹，需要按压 2 次
    Q_INVOKABLE void startEnroll(int fingerId);
    /// 取消录入
    Q_INVOKABLE void cancelEnroll();

    /// 开始 1:N 验证
    Q_INVOKABLE void startVerify();
    /// 取消验证
    Q_INVOKABLE void cancelVerify();

    /// 删除指定 ID 的指纹
    Q_INVOKABLE void removeFingerprint(int fingerId);
    /// 清空所有指纹
    Q_INVOKABLE void removeAll();

signals:
    void connectedChanged();
    void enrollingChanged();
    void verifyingChanged();
    void enrollStepChanged();
    void statusTextChanged();

    /// 录入成功，返回指纹 ID
    void enrollSuccess(int fingerId);
    /// 录入失败
    void enrollFailed(const QString &reason);
    /// 验证成功，返回匹配的指纹 ID 和置信度
    void verifySuccess(int fingerId, int confidence);
    /// 验证失败
    void verifyFailed(const QString &reason);
    /// 需要用户再次按压手指（录入第二步）
    void needSecondPress();
    /// 通用错误
    void errorOccurred(const QString &message);

private slots:
    void onReadyRead();
    void onTimeoutTick();

private:
    // ZW101 协议帧构建
    QByteArray buildPacket(quint8 pid, const QByteArray &data) const;
    void sendCommand(quint8 instruction, const QByteArray &params = {});
    void processResponse(const QByteArray &packet);
    void setStatus(const QString &text);

    // ZW101 指令码
    static constexpr quint8 CMD_GEN_IMAGE     = 0x01; // 采集指纹图像
    static constexpr quint8 CMD_IMG_TO_CHAR   = 0x02; // 图像转特征
    static constexpr quint8 CMD_MATCH         = 0x03; // 精确比对
    static constexpr quint8 CMD_SEARCH        = 0x04; // 1:N 搜索
    static constexpr quint8 CMD_REG_MODEL     = 0x05; // 合并特征生成模板
    static constexpr quint8 CMD_STORE_CHAR    = 0x06; // 储存模板
    static constexpr quint8 CMD_DELETE_CHAR   = 0x0C; // 删除模板
    static constexpr quint8 CMD_EMPTY         = 0x0D; // 清空指纹库
    static constexpr quint8 CMD_TEMPLATE_NUM  = 0x1D; // 查询模板数量

    // 协议常量
    static constexpr quint16 FRAME_HEADER  = 0xEF01;
    static constexpr quint32 DEFAULT_ADDR  = 0xFFFFFFFF;
    static constexpr quint8  PID_COMMAND   = 0x01;
    static constexpr quint8  PID_ACK       = 0x07;

    enum class State {
        Idle,
        EnrollWaitImage1,   // 等待第一次按压采集
        EnrollGenChar1,     // 第一次特征提取
        EnrollWaitImage2,   // 等待第二次按压
        EnrollGenChar2,     // 第二次特征提取
        EnrollRegModel,     // 合并模板
        EnrollStore,        // 存储模板
        VerifyWaitImage,    // 验证 - 等待按压
        VerifyGenChar,      // 验证 - 特征提取
        VerifySearch,       // 验证 - 搜索
    };

    QSerialPort *m_serial  = nullptr;
    QTimer      *m_timeout = nullptr;
    QByteArray   m_buffer;

    bool    m_connected  = false;
    bool    m_enrolling  = false;
    bool    m_verifying  = false;
    int     m_enrollStep = 0;
    QString m_statusText;
    State   m_state      = State::Idle;
    int     m_targetFingerId = 0;

    static constexpr int TIMEOUT_MS = 5000;
};

#endif // FINGERPRINTSERVICE_H
