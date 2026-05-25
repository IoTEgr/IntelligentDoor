#ifndef ZW101TOUCHSERVICE_H
#define ZW101TOUCHSERVICE_H

#include <QObject>
#include <QTimer>

class FingerprintService;

/**
 * @brief 轮询 /dev/zw101_touch（GPIO1_PB1），高电平表示手指按下 → 触发指纹验证
 */
class Zw101TouchService : public QObject
{
    Q_OBJECT

    Q_PROPERTY(bool available READ available NOTIFY availableChanged)
    Q_PROPERTY(bool fingerDown READ fingerDown NOTIFY fingerDownChanged)

public:
    explicit Zw101TouchService(QObject *parent = nullptr);
    ~Zw101TouchService() override;

    void setFingerprintService(FingerprintService *fps);

    bool available() const { return m_available; }
    bool fingerDown() const { return m_fingerDown; }

    Q_INVOKABLE void startWatching();
    Q_INVOKABLE void stopWatching();

signals:
    void availableChanged();
    void fingerDownChanged();
    /// 检测到按下沿（高电平），可开始指纹验证
    void fingerPressed();

private slots:
    void pollTouch();

private:
    bool openDevice();
    void closeDevice();
    bool readLevel(bool *high) const;

    FingerprintService *m_fingerprint = nullptr;
    QTimer             *m_pollTimer   = nullptr;
    int                 m_fd          = -1;
    bool                m_available   = false;
    bool                m_fingerDown  = false;
    bool                m_triggeredWhileDown = false;
};

#endif // ZW101TOUCHSERVICE_H
