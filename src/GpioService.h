#ifndef GPIOSERVICE_H
#define GPIOSERVICE_H

#include <QObject>
#include <QTimer>

/**
 * @brief 继电器控制 —— 内核 iotegr 驱动 /dev/relay（DTS: GPIO0_PC2）
 *
 * 板端自测: printf '1' | tee /dev/relay ; cat /dev/relay | xxd
 * 若硬件为低电平触发，启动前: export RELAY_ACTIVE_LOW=1
 */
class GpioService : public QObject
{
    Q_OBJECT

    Q_PROPERTY(bool unlocked READ unlocked NOTIFY unlockedChanged)
    Q_PROPERTY(bool relayReady READ relayReady NOTIFY relayReadyChanged)
    Q_PROPERTY(int  unlockDuration READ unlockDuration WRITE setUnlockDuration NOTIFY unlockDurationChanged)

public:
    explicit GpioService(QObject *parent = nullptr);
    ~GpioService() override;

    bool unlocked() const { return m_unlocked; }
    bool relayReady() const { return m_relayReady; }
    int  unlockDuration() const { return m_unlockDurationMs; }
    void setUnlockDuration(int ms);

    Q_INVOKABLE void unlock();
    Q_INVOKABLE void lock();
    /// 读 /dev/relay 当前状态（-1 失败，0/1 关/开）
    Q_INVOKABLE int relayLevel() const;

signals:
    void unlockedChanged();
    void relayReadyChanged();
    void unlockDurationChanged();
    void doorUnlocked();
    void doorLocked();

private:
    bool openRelayDevice();
    void closeRelayDevice();
    bool writeRelay(bool on);
    bool readRelayState(int *state) const;

    int     m_unlockDurationMs = 5000;
    bool    m_unlocked         = false;
    bool    m_relayReady       = false;
    bool    m_activeLow        = false;
    int     m_relayFd          = -1;
    QTimer *m_lockTimer        = nullptr;
};

#endif // GPIOSERVICE_H
