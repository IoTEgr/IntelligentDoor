#include "GpioService.h"

#include <QDebug>
#include <QProcessEnvironment>

#ifdef Q_OS_LINUX
#  include <fcntl.h>
#  include <unistd.h>
#  include <errno.h>
#  include <cstring>
#endif

GpioService::GpioService(QObject *parent)
    : QObject(parent)
{
    m_lockTimer = new QTimer(this);
    m_lockTimer->setSingleShot(true);
    connect(m_lockTimer, &QTimer::timeout, this, &GpioService::lock);

    const QByteArray inv = qgetenv("RELAY_ACTIVE_LOW");
    m_activeLow = (inv == "1" || inv.compare("true", Qt::CaseInsensitive) == 0);
    if (m_activeLow)
        qDebug() << "[GPIO] RELAY_ACTIVE_LOW=1 (unlock writes 0 to /dev/relay)";

#ifdef Q_OS_LINUX
    m_relayReady = openRelayDevice();
    if (!m_relayReady)
        qWarning() << "[GPIO] /dev/relay unavailable — run as root or: chmod 666 /dev/relay";
    else
        qDebug() << "[GPIO] relay ready, initial level" << relayLevel();
#else
    qDebug() << "[GPIO] Non-Linux: relay simulated";
#endif
}

GpioService::~GpioService()
{
    lock();
#ifdef Q_OS_LINUX
    closeRelayDevice();
#endif
}

void GpioService::setUnlockDuration(int ms)
{
    if (m_unlockDurationMs == ms)
        return;
    m_unlockDurationMs = ms;
    emit unlockDurationChanged();
}

int GpioService::relayLevel() const
{
    int st = -1;
    if (readRelayState(&st))
        return st;
    return -1;
}

void GpioService::unlock()
{
    if (m_unlocked) {
        m_lockTimer->start(m_unlockDurationMs);
        return;
    }

    const bool on = !m_activeLow;
    qDebug() << "[GPIO] Unlock → /dev/relay" << (on ? "ON(1)" : "OFF(0)")
             << "ready=" << m_relayReady << "readback=" << relayLevel();
    writeRelay(on);
    qDebug() << "[GPIO] after unlock write, readback=" << relayLevel();

    m_unlocked = true;
    emit unlockedChanged();
    emit doorUnlocked();
    m_lockTimer->start(m_unlockDurationMs);
}

void GpioService::lock()
{
    if (!m_unlocked)
        return;

    qDebug() << "[GPIO] Lock → /dev/relay" << (m_activeLow ? "1" : "0");
    writeRelay(m_activeLow);
    qDebug() << "[GPIO] after lock write, readback=" << relayLevel();

    m_lockTimer->stop();
    m_unlocked = false;
    emit unlockedChanged();
    emit doorLocked();
}

#ifdef Q_OS_LINUX

bool GpioService::openRelayDevice()
{
    if (m_relayFd >= 0)
        return true;
    m_relayFd = ::open("/dev/relay", O_RDWR | O_CLOEXEC);
    if (m_relayFd < 0) {
        qWarning() << "[GPIO] open /dev/relay failed:" << std::strerror(errno);
        return false;
    }
    writeRelay(m_activeLow); // 默认关锁：高有效=0，低有效=1
    qDebug() << "[GPIO] opened /dev/relay fd=" << m_relayFd;
    return true;
}

void GpioService::closeRelayDevice()
{
    if (m_relayFd < 0)
        return;
    writeRelay(false);
    ::close(m_relayFd);
    m_relayFd = -1;
}

bool GpioService::readRelayState(int *state) const
{
    if (m_relayFd < 0 || !state)
        return false;
    if (::lseek(m_relayFd, 0, SEEK_SET) < 0)
        return false;
    unsigned char val = 0;
    const ssize_t n = ::read(m_relayFd, &val, 1);
    if (n != 1)
        return false;
    *state = static_cast<int>(val & 1);
    return true;
}

bool GpioService::writeRelay(bool on)
{
    if (m_relayFd < 0) {
        qWarning() << "[GPIO] /dev/relay not open, cannot drive relay";
        return false;
    }
    const char c = on ? '1' : '0';
    const ssize_t w = ::write(m_relayFd, &c, 1);
    if (w != 1) {
        qWarning() << "[GPIO] write /dev/relay failed:" << std::strerror(errno);
        return false;
    }
    return true;
}

#else

bool GpioService::openRelayDevice()
{
    return false;
}
void GpioService::closeRelayDevice() {}
bool GpioService::readRelayState(int *) const
{
    return false;
}
bool GpioService::writeRelay(bool)
{
    return true;
}

#endif
