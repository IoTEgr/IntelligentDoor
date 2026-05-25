#ifndef NTPSERVICE_H
#define NTPSERVICE_H

#include <QObject>
#include <QUdpSocket>
#include <QTimer>
#include <QDateTime>
#include <QQmlEngine>

/**
 * @brief NTP 时间同步服务
 *
 * 通过 UDP 向公共 NTP 服务器发送请求，获取精准的网络时间。
 * 默认使用 ntp.aliyun.com (阿里云 NTP)，可通过 setServer() 切换。
 * 周期性自动同步，间隔可配置。
 */
class NtpService : public QObject
{
    Q_OBJECT

    Q_PROPERTY(QString currentTime READ currentTime NOTIFY timeUpdated)
    Q_PROPERTY(QString currentDate READ currentDate NOTIFY timeUpdated)
    Q_PROPERTY(QString weekday     READ weekday     NOTIFY timeUpdated)
    Q_PROPERTY(bool    synced      READ synced      NOTIFY syncStatusChanged)

public:
    explicit NtpService(QObject *parent = nullptr);

    QString currentTime() const;
    QString currentDate() const;
    QString weekday() const;
    bool    synced() const;

    Q_INVOKABLE void syncNow();
    Q_INVOKABLE void setServer(const QString &host);

signals:
    void timeUpdated();
    void syncStatusChanged();
    void syncError(const QString &message);

private slots:
    void onReadyRead();
    void onDisplayTimer();

private:
    void sendNtpRequest();

    QUdpSocket *m_socket   = nullptr;
    QTimer     *m_syncTimer    = nullptr;   // 定期同步
    QTimer     *m_displayTimer = nullptr;   // 每秒刷新显示
    QString     m_server   = "ntp.aliyun.com";
    QDateTime   m_ntpTime;
    qint64      m_ntpReceivedAt = 0;        // 收到 NTP 响应时的本地 elapsed ms
    bool        m_synced   = false;

    QDateTime estimatedNow() const;

    static constexpr int NTP_PORT          = 123;
    static constexpr int NTP_PACKET_SIZE   = 48;
    static constexpr int SYNC_INTERVAL_MS  = 3600000;  // 1小时同步一次
};

#endif // NTPSERVICE_H
