#include "TtsService.h"

#include <QDebug>
#include <QStandardPaths>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QCryptographicHash>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcessEnvironment>
#include <QTimer>

TtsService::TtsService(QObject *parent)
    : QObject(parent)
{
    m_piperProcess = new QProcess(this);
    m_piperProcess->setProcessChannelMode(QProcess::ForwardedErrorChannel);
    connect(m_piperProcess, &QProcess::errorOccurred, this, &TtsService::onPiperError);

    m_playerProcess = new QProcess(this);
    m_playerProcess->setProcessChannelMode(QProcess::ForwardedErrorChannel);

    initialize();
}

void TtsService::initialize()
{
    m_piperPath  = findPiper();
    m_modelPath  = findModel();
    m_sampleRate = modelSampleRate();

    if (m_piperPath.isEmpty())
        qWarning() << "[TTS] piper 未找到";
    else
        qDebug() << "[TTS] piper:" << m_piperPath;

    if (m_modelPath.isEmpty())
        qWarning() << "[TTS] 未找到中文模型";
    else
        qDebug() << "[TTS] model:" << m_modelPath << " sampleRate:" << m_sampleRate;

    qDebug() << "[TTS] cache dir:" << ttsCacheDir();

    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    env.insert(QStringLiteral("OMP_NUM_THREADS"), QStringLiteral("1"));
    env.insert(QStringLiteral("OPENBLAS_NUM_THREADS"), QStringLiteral("1"));
    env.insert(QStringLiteral("MKL_NUM_THREADS"), QStringLiteral("1"));
    env.insert(QStringLiteral("NUMEXPR_NUM_THREADS"), QStringLiteral("1"));
    env.insert(QStringLiteral("ORT_INTRA_OP_NUM_THREADS"), QStringLiteral("1"));
    env.insert(QStringLiteral("ORT_INTER_OP_NUM_THREADS"), QStringLiteral("1"));
    m_piperProcess->setProcessEnvironment(env);

    QTimer::singleShot(800, this, &TtsService::warmupCache);
}

TtsService::~TtsService()
{
    stop();
}

void TtsService::killPiper()
{
    if (!m_piperProcess)
        return;
    if (m_piperProcess->state() != QProcess::NotRunning) {
        m_piperProcess->kill();
        m_piperProcess->waitForFinished(800);
    }
}

void TtsService::killPlayer()
{
    if (!m_playerProcess)
        return;
    if (m_playerProcess->state() != QProcess::NotRunning) {
        m_playerProcess->kill();
        m_playerProcess->waitForFinished(800);
    }
}

void TtsService::clearPiperOutput()
{
    killPiper();
    m_piperProcess->setStandardOutputFile(QString());
}

void TtsService::setPiperPath(const QString &path)
{
    if (m_piperPath == path)
        return;
    m_piperPath = path;
    emit piperPathChanged();
}

void TtsService::setModelPath(const QString &path)
{
    if (m_modelPath == path)
        return;
    m_modelPath = path;
    m_sampleRate = modelSampleRate();
    emit modelPathChanged();
}

bool TtsService::isAvailable() const
{
    return !m_piperPath.isEmpty() && !m_modelPath.isEmpty() && QFile::exists(m_modelPath);
}

bool TtsService::hasCached(const QString &text) const
{
    const QString trimmed = text.trimmed();
    if (trimmed.isEmpty())
        return false;
    return cacheFileReady(pcmCachePathForText(trimmed));
}

void TtsService::speak(const QString &text)
{
    if (text.trimmed().isEmpty())
        return;

    QMutexLocker locker(&m_mutex);
    m_queue.enqueue(text.trimmed());
    if (!m_speaking)
        processQueue();
}

void TtsService::prefetch(const QString &text)
{
    const QString trimmed = text.trimmed();
    if (trimmed.isEmpty() || !isAvailable())
        return;
    if (hasCached(trimmed))
        return;

    QMutexLocker locker(&m_mutex);
    for (const QString &q : m_prefetchQueue) {
        if (q == trimmed)
            return;
    }
    m_prefetchQueue.enqueue(trimmed);
    if (!m_prefetchBusy && !m_speaking)
        processPrefetchQueue();
}

void TtsService::warmupCache()
{
    if (!isAvailable()) {
        qWarning() << "[TTS] warmup skipped (piper/model unavailable)";
        return;
    }
    qDebug() << "[TTS] warming up" << commonPhrases().size() << "phrases";
    for (const QString &p : commonPhrases())
        prefetch(p);
}

void TtsService::stop()
{
    QMutexLocker locker(&m_mutex);
    m_queue.clear();
    m_prefetchQueue.clear();
    m_prefetchBusy = false;
    m_synthForPlay = false;

    QObject::disconnect(m_playConn);
    m_playConn = {};
    QObject::disconnect(m_synthConn);
    m_synthConn = {};

    killPlayer();
    clearPiperOutput();

    if (m_speaking) {
        m_speaking = false;
        emit speakingChanged();
    }
}

QString TtsService::ttsCacheDir() const
{
    const QString base =
        QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + QStringLiteral("/tts_pcm");
    QDir().mkpath(base);
    return base;
}

QString TtsService::pcmCachePathForText(const QString &trimmedText) const
{
    QCryptographicHash h(QCryptographicHash::Sha256);
    h.addData(trimmedText.toUtf8());
    h.addData(m_modelPath.toUtf8());
    h.addData(QByteArray::number(m_sampleRate));
    return ttsCacheDir() + QLatin1Char('/') + h.result().toHex() + QStringLiteral(".raw");
}

bool TtsService::cacheFileReady(const QString &path) const
{
    return QFileInfo::exists(path) && QFileInfo(path).size() >= 2048;
}

QStringList TtsService::commonPhrases()
{
    return {
        QStringLiteral("欢迎"),
        QStringLiteral("门锁已开"),
        QStringLiteral("门锁已关闭"),
        QStringLiteral("指纹验证通过"),
        QStringLiteral("人脸验证成功"),
        QStringLiteral("密码验证通过"),
        QStringLiteral("保存成功"),
        QStringLiteral("修改成功"),
        QStringLiteral("密码设置成功"),
        QStringLiteral("人脸录入成功"),
        QStringLiteral("指纹录入成功"),
        QStringLiteral("人脸录入失败，请重试"),
        QStringLiteral("指纹录入失败，请重试"),
        QStringLiteral("请松开并再次按压手指"),
        QStringLiteral("管理员验证通过"),
        QStringLiteral("非管理员，无权操作"),
        QStringLiteral("管理员验证失败"),
        QStringLiteral("识别失败，请重试"),
        QStringLiteral("未识别到人脸，请正对摄像头"),
        QStringLiteral("摄像头已连接"),
        QStringLiteral("录入已取消"),
        QStringLiteral("验证已取消"),
    };
}

void TtsService::startAplayFromPcmFile(const QString &absolutePath)
{
    killPlayer();
    QObject::disconnect(m_playConn);
    m_playConn = connect(
        m_playerProcess,
        QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished),
        this,
        [this](int, QProcess::ExitStatus) {
            QObject::disconnect(m_playConn);
            m_playConn = {};
            QMutexLocker locker(&m_mutex);
            processQueue();
        },
        Qt::QueuedConnection);

#ifdef Q_OS_LINUX
    m_playerProcess->start(QStringLiteral("nice"),
                           {QStringLiteral("-n"), QStringLiteral("6"), QStringLiteral("aplay"),
                            QStringLiteral("-q"), QStringLiteral("-r"), QString::number(m_sampleRate),
                            QStringLiteral("-f"), QStringLiteral("S16_LE"), QStringLiteral("-c"), QStringLiteral("1"),
                            QStringLiteral("-t"), QStringLiteral("raw"), absolutePath});
#else
    m_playerProcess->start(QStringLiteral("aplay"),
                           {QStringLiteral("-r"), QString::number(m_sampleRate), QStringLiteral("-f"),
                            QStringLiteral("S16_LE"), QStringLiteral("-c"), QStringLiteral("1"),
                            QStringLiteral("-t"), QStringLiteral("raw"), absolutePath});
#endif

    m_speaking = true;
    emit speakingChanged();
}

void TtsService::startPiperSynthToFile(const QString &trimmedText, const QString &cachePath,
                                       bool playWhenDone)
{
    QObject::disconnect(m_synthConn);
    m_synthConn = {};

    const QString part = cachePath + QStringLiteral(".part");
    QFile::remove(part);
    clearPiperOutput();
    m_piperProcess->setStandardOutputFile(part);

    m_synthForPlay = playWhenDone;
    if (playWhenDone) {
        m_speaking = true;
        emit speakingChanged();
    } else {
        m_prefetchBusy = true;
    }

#ifdef Q_OS_LINUX
    m_piperProcess->start(QStringLiteral("nice"),
                          {QStringLiteral("-n"), QStringLiteral("15"), m_piperPath, QStringLiteral("--model"),
                           m_modelPath, QStringLiteral("--output_raw")});
#else
    m_piperProcess->start(m_piperPath,
                          {QStringLiteral("--model"), m_modelPath, QStringLiteral("--output_raw")});
#endif

    m_piperProcess->write((trimmedText + QLatin1Char('\n')).toUtf8());
    m_piperProcess->closeWriteChannel();

    m_synthConn = connect(
        m_piperProcess,
        QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished),
        this,
        [this, part, cachePath, playWhenDone](int exitCode, QProcess::ExitStatus) {
            QObject::disconnect(m_synthConn);
            m_synthConn = {};
            clearPiperOutput();

            bool okFile = false;
            if (exitCode == 0) {
                const qint64 sz = QFileInfo(part).size();
                if (sz >= 2048) {
                    QFile::remove(cachePath);
                    if (QFile::rename(part, cachePath) || QFile::copy(part, cachePath))
                        okFile = true;
                    QFile::remove(part);
                } else {
                    QFile::remove(part);
                }
            } else {
                QFile::remove(part);
            }

            QMutexLocker locker(&m_mutex);
            if (playWhenDone) {
                if (okFile) {
                    qDebug() << "[TTS] cache write (play)" << cachePath;
                    startAplayFromPcmFile(cachePath);
                } else {
                    qWarning() << "[TTS] piper synth failed, skip play:" << cachePath;
                    processQueue();
                }
            } else {
                m_prefetchBusy = false;
                if (okFile)
                    qDebug() << "[TTS] prefetch done" << cachePath;
                processPrefetchQueue();
                if (!m_queue.isEmpty())
                    processQueue();
            }
        },
        Qt::QueuedConnection);
}

void TtsService::processPrefetchQueue()
{
    if (m_prefetchBusy || m_speaking || !isAvailable())
        return;
    while (!m_prefetchQueue.isEmpty()) {
        const QString trimmed = m_prefetchQueue.head();
        const QString cachePath = pcmCachePathForText(trimmed);
        if (cacheFileReady(cachePath)) {
            m_prefetchQueue.dequeue();
            continue;
        }
        m_prefetchQueue.dequeue();
        qDebug() << "[TTS] prefetch synth:" << trimmed;
        startPiperSynthToFile(trimmed, cachePath, false);
        return;
    }
}

void TtsService::processQueue()
{
    if (m_queue.isEmpty()) {
        if (!m_prefetchBusy) {
            m_speaking = false;
            emit speakingChanged();
            emit speakFinished();
        }
        processPrefetchQueue();
        return;
    }

    if (m_prefetchBusy) {
        m_speaking = true;
        emit speakingChanged();
        return;
    }

    const QString trimmed = m_queue.dequeue();
    qDebug() << "[TTS] Speaking:" << trimmed;

    if (!isAvailable()) {
        qWarning() << "[TTS] Piper 不可用，跳过:" << trimmed;
        processQueue();
        return;
    }

    QObject::disconnect(m_playConn);
    QObject::disconnect(m_synthConn);
    m_playConn  = {};
    m_synthConn = {};

    const QString cachePath = pcmCachePathForText(trimmed);
    if (cacheFileReady(cachePath)) {
        qDebug() << "[TTS] cache hit" << cachePath;
        startAplayFromPcmFile(cachePath);
        return;
    }

    qDebug() << "[TTS] cache miss, synthesizing:" << trimmed;
    startPiperSynthToFile(trimmed, cachePath, true);
}

void TtsService::onPiperError(QProcess::ProcessError error)
{
    QObject::disconnect(m_synthConn);
    m_synthConn = {};
    clearPiperOutput();

    QString msg;
    switch (error) {
    case QProcess::FailedToStart:
        msg = QStringLiteral("piper 启动失败: ") + m_piperPath;
        break;
    case QProcess::Crashed:
        msg = QStringLiteral("piper 崩溃");
        break;
    default:
        msg = QStringLiteral("piper 错误: ") + QString::number(error);
    }
    qWarning() << "[TTS]" << msg;
    emit errorOccurred(msg);

    QMutexLocker locker(&m_mutex);
    m_prefetchBusy = false;
    m_synthForPlay = false;
    processQueue();
    processPrefetchQueue();
}

QString TtsService::findPiper() const
{
    QString found = QStandardPaths::findExecutable(QStringLiteral("piper"));
    if (!found.isEmpty())
        return found;

    const QString appDir = QCoreApplication::applicationDirPath();
    const QStringList candidates = {
        appDir + QStringLiteral("/piper"),
        appDir + QStringLiteral("/../piper/piper"),
        QStringLiteral("/usr/local/piper/piper"),
        QStringLiteral("/opt/piper/piper"),
        QDir::homePath() + QStringLiteral("/.local/bin/piper"),
    };
    for (const QString &p : candidates) {
        if (QFile::exists(p))
            return p;
    }
    return {};
}

QString TtsService::findModel() const
{
    const QStringList modelNames = {
        QStringLiteral("zh_CN-huayan-medium.onnx"),
        QStringLiteral("zh_CN-huayan-x_low.onnx"),
        QStringLiteral("zh_CN-tom-medium.onnx"),
    };
    const QStringList searchDirs = {
        QCoreApplication::applicationDirPath() + QStringLiteral("/models"),
        QCoreApplication::applicationDirPath() + QStringLiteral("/../models"),
        QDir::homePath() + QStringLiteral("/.local/share/piper/models"),
        QStringLiteral("/usr/share/piper/models"),
        QStringLiteral("/usr/local/share/piper/models"),
        QStringLiteral("/opt/piper/models"),
    };
    for (const QString &dir : searchDirs) {
        for (const QString &name : modelNames) {
            const QString full = dir + QLatin1Char('/') + name;
            if (QFile::exists(full))
                return full;
        }
    }
    return {};
}

int TtsService::modelSampleRate() const
{
    if (m_modelPath.isEmpty())
        return 22050;

    QFile f(m_modelPath + QStringLiteral(".json"));
    if (!f.open(QIODevice::ReadOnly))
        return 22050;

    const QJsonDocument doc = QJsonDocument::fromJson(f.readAll());
    int rate                = doc[QStringLiteral("audio")][QStringLiteral("sample_rate")].toInt(0);
    if (rate <= 0)
        rate = doc[QStringLiteral("sample_rate")].toInt(22050);
    qDebug() << "[TTS] 模型采样率:" << rate << "Hz";
    return rate;
}
