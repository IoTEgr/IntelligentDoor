#include "NtpService.h"
#include <QHostInfo>
#include <QNetworkDatagram>
#include <QElapsedTimer>
#include <QTimeZone>
#include <QDebug>
#include <cstring>

static QElapsedTimer s_elapsed;
static bool s_elapsedStarted = false;

NtpService::NtpService(QObject *parent)
    : QObject(parent)
{
    if (!s_elapsedStarted) {
        s_elapsed.start();
        s_elapsedStarted = true;
    }

    m_socket = new QUdpSocket(this);
    m_socket->bind(QHostAddress(QHostAddress::Any), quint16(0));
    connect(m_socket, &QUdpSocket::readyRead, this, &NtpService::onReadyRead);

    // 定期同步定时器
    m_syncTimer = new QTimer(this);
    m_syncTimer->setInterval(SYNC_INTERVAL_MS);
    connect(m_syncTimer, &QTimer::timeout, this, &NtpService::syncNow);
    m_syncTimer->start();

    // 每秒刷新显示
    m_displayTimer = new QTimer(this);
    m_displayTimer->setInterval(1000);
    connect(m_displayTimer, &QTimer::timeout, this, &NtpService::onDisplayTimer);
    m_displayTimer->start();

    // 启动时立即同步
    QTimer::singleShot(500, this, &NtpService::syncNow);
}

void NtpService::syncNow()
{
    sendNtpRequest();
}

void NtpService::setServer(const QString &host)
{
    m_server = host;
    syncNow();
}

void NtpService::sendNtpRequest()
{
    // 先解析主机名
    QHostInfo::lookupHost(m_server, this, [this](const QHostInfo &info) {
        if (info.error() != QHostInfo::NoError || info.addresses().isEmpty()) {
            qWarning() << "[NTP] DNS resolve failed:" << info.errorString();
            emit syncError(QStringLiteral("DNS解析失败: ") + info.errorString());
            return;
        }
        QHostAddress addr = info.addresses().first();

        // 构建 NTP 请求包 (Version 3, Mode 3 = Client)
        QByteArray packet(NTP_PACKET_SIZE, 0);
        packet[0] = 0x1B;  // LI=0, VN=3, Mode=3

        m_socket->writeDatagram(packet, addr, NTP_PORT);
    });
}

void NtpService::onReadyRead()
{
    while (m_socket->hasPendingDatagrams()) {
        QNetworkDatagram datagram = m_socket->receiveDatagram();
        QByteArray data = datagram.data();
        if (data.size() < NTP_PACKET_SIZE)
            continue;

        // 解析 NTP 时间戳 (Transmit Timestamp, 偏移 40-47)
        // NTP 时间戳: 从 1900-01-01 00:00:00 开始的秒数
        const quint32 secs = (static_cast<quint8>(data[40]) << 24)
                           | (static_cast<quint8>(data[41]) << 16)
                           | (static_cast<quint8>(data[42]) << 8)
                           | (static_cast<quint8>(data[43]));

        // NTP epoch -> Unix epoch (1900-01-01 到 1970-01-01 = 2208988800 秒)
        static constexpr quint32 NTP_UNIX_DELTA = 2208988800U;
        const qint64 unixSecs = static_cast<qint64>(secs) - NTP_UNIX_DELTA;

        m_ntpTime = QDateTime::fromSecsSinceEpoch(unixSecs, QTimeZone::systemTimeZone());
        m_ntpReceivedAt = s_elapsed.elapsed();

        if (!m_synced) {
            m_synced = true;
            emit syncStatusChanged();
        }

        qDebug() << "[NTP] Synced:" << m_ntpTime.toString("yyyy-MM-dd hh:mm:ss");
        emit timeUpdated();
    }
}

void NtpService::onDisplayTimer()
{
    emit timeUpdated();
}

QDateTime NtpService::estimatedNow() const
{
    if (!m_synced)
        return QDateTime::currentDateTime();

    qint64 elapsed = s_elapsed.elapsed() - m_ntpReceivedAt;
    return m_ntpTime.addMSecs(elapsed);
}

QString NtpService::currentTime() const
{
    return estimatedNow().toString("hh:mm:ss");
}

QString NtpService::currentDate() const
{
    return estimatedNow().toString("yyyy年MM月dd日");
}

QString NtpService::weekday() const
{
    static const QStringList days = {
        "星期日", "星期一", "星期二", "星期三", "星期四", "星期五", "星期六"
    };
    int dow = estimatedNow().date().dayOfWeek(); // 1=Mon .. 7=Sun
    return days.value(dow % 7);
}

bool NtpService::synced() const
{
    return m_synced;
}
