#include "Zw101TouchService.h"
#include "FingerprintService.h"

#include <QDebug>

#ifdef Q_OS_LINUX
#  include <fcntl.h>
#  include <unistd.h>
#  include <errno.h>
#  include <cstring>
#endif

Zw101TouchService::Zw101TouchService(QObject *parent)
    : QObject(parent)
{
    m_pollTimer = new QTimer(this);
    m_pollTimer->setInterval(80);
    connect(m_pollTimer, &QTimer::timeout, this, &Zw101TouchService::pollTouch);
}

Zw101TouchService::~Zw101TouchService()
{
    stopWatching();
}

void Zw101TouchService::setFingerprintService(FingerprintService *fps)
{
    m_fingerprint = fps;
}

void Zw101TouchService::startWatching()
{
#ifdef Q_OS_LINUX
    m_available = openDevice();
    emit availableChanged();
    if (!m_available) {
        qWarning() << "[ZW101Touch] /dev/zw101_touch not available";
        return;
    }
    m_pollTimer->start();
    qDebug() << "[ZW101Touch] watching /dev/zw101_touch";
#endif
}

void Zw101TouchService::stopWatching()
{
    m_pollTimer->stop();
#ifdef Q_OS_LINUX
    closeDevice();
#endif
    if (m_available) {
        m_available = false;
        emit availableChanged();
    }
}

#ifdef Q_OS_LINUX

bool Zw101TouchService::openDevice()
{
    if (m_fd >= 0)
        return true;
    m_fd = ::open("/dev/zw101_touch", O_RDONLY | O_CLOEXEC);
    if (m_fd < 0) {
        qWarning() << "[ZW101Touch] open failed:" << std::strerror(errno);
        return false;
    }
    return true;
}

void Zw101TouchService::closeDevice()
{
    if (m_fd >= 0) {
        ::close(m_fd);
        m_fd = -1;
    }
}

bool Zw101TouchService::readLevel(bool *high) const
{
    if (m_fd < 0 || !high)
        return false;
    if (::lseek(m_fd, 0, SEEK_SET) < 0)
        return false;
    unsigned char val = 0;
    const ssize_t n = ::read(m_fd, &val, 1);
    if (n != 1)
        return false;
    *high = (val != 0);
    return true;
}

void Zw101TouchService::pollTouch()
{
    bool high = false;
    if (!readLevel(&high))
        return;

    if (m_fingerDown != high) {
        m_fingerDown = high;
        emit fingerDownChanged();
        if (!high)
            m_triggeredWhileDown = false;
    }

    if (!high)
        return;

    if (m_triggeredWhileDown)
        return;

    if (m_fingerprint && (m_fingerprint->enrolling() || m_fingerprint->verifying()))
        return;

    m_triggeredWhileDown = true;
    qDebug() << "[ZW101Touch] finger pressed → verify";
    emit fingerPressed();
}

#else

bool Zw101TouchService::openDevice()
{
    return false;
}
void Zw101TouchService::closeDevice() {}
bool Zw101TouchService::readLevel(bool *) const
{
    return false;
}
void Zw101TouchService::pollTouch() {}

#endif
