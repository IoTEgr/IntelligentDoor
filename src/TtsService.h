#ifndef TTSSERVICE_H
#define TTSSERVICE_H

#include <QObject>
#include <QProcess>
#include <QQueue>
#include <QMutex>
#include <QStringList>

/**
 * @brief 离线 TTS（Piper）—— piper 写 PCM → aplay；PCM 永久缓存在用户数据目录
 */
class TtsService : public QObject
{
    Q_OBJECT

    Q_PROPERTY(bool    speaking   READ speaking   NOTIFY speakingChanged)
    Q_PROPERTY(QString modelPath  READ modelPath  WRITE setModelPath  NOTIFY modelPathChanged)
    Q_PROPERTY(QString piperPath  READ piperPath  WRITE setPiperPath  NOTIFY piperPathChanged)
    Q_PROPERTY(QString cacheDir   READ cacheDir   NOTIFY cacheDirChanged)

public:
    explicit TtsService(QObject *parent = nullptr);
    ~TtsService() override;

    bool    speaking()  const { return m_speaking; }
    QString modelPath() const { return m_modelPath; }
    QString piperPath() const { return m_piperPath; }
    QString cacheDir()  const { return ttsCacheDir(); }

    Q_INVOKABLE void setPiperPath(const QString &path);
    Q_INVOKABLE void setModelPath(const QString &path);
    Q_INVOKABLE void speak(const QString &text);
    /// 仅写入缓存，不播放（后台排队合成）
    Q_INVOKABLE void prefetch(const QString &text);
    /// 预生成常用提示语
    Q_INVOKABLE void warmupCache();
    Q_INVOKABLE void stop();
    Q_INVOKABLE bool isAvailable() const;
    Q_INVOKABLE bool hasCached(const QString &text) const;

    void initialize();

signals:
    void speakingChanged();
    void speakFinished();
    void modelPathChanged();
    void piperPathChanged();
    void cacheDirChanged();
    void errorOccurred(const QString &message);

private slots:
    void onPiperError(QProcess::ProcessError error);

private:
    void processQueue();
    void processPrefetchQueue();
    QString findPiper() const;
    QString findModel() const;
    int     modelSampleRate() const;
    static QStringList commonPhrases();

    QString ttsCacheDir() const;
    QString pcmCachePathForText(const QString &trimmedText) const;
    bool    cacheFileReady(const QString &path) const;

    void killPiper();
    void killPlayer();
    void clearPiperOutput();
    void startAplayFromPcmFile(const QString &absolutePath);
    void startPiperSynthToFile(const QString &trimmedText, const QString &cachePath, bool playWhenDone);

    QProcess *m_piperProcess  = nullptr;
    QProcess *m_playerProcess = nullptr;

    QQueue<QString> m_queue;
    QQueue<QString> m_prefetchQueue;
    QMutex          m_mutex;
    bool            m_speaking       = false;
    bool            m_prefetchBusy   = false;
    bool            m_synthForPlay   = false;

    QString m_piperPath;
    QString m_modelPath;
    int     m_sampleRate = 22050;

    QMetaObject::Connection m_playConn{};
    QMetaObject::Connection m_synthConn{};
};

#endif // TTSSERVICE_H
