#include "FingerprintService.h"
#include <QDebug>
#include <QtEndian>

#ifdef HAS_SERIALPORT
#include <QSerialPort>
#endif

FingerprintService::FingerprintService(QObject *parent)
    : QObject(parent)
{
#ifdef HAS_SERIALPORT
    m_serial = new QSerialPort(this);
    connect(m_serial, &QSerialPort::readyRead, this, &FingerprintService::onReadyRead);
#endif

    m_timeout = new QTimer(this);
    m_timeout->setSingleShot(true);
    m_timeout->setInterval(TIMEOUT_MS);
    connect(m_timeout, &QTimer::timeout, this, &FingerprintService::onTimeoutTick);
}

FingerprintService::~FingerprintService()
{
    close();
}

bool FingerprintService::open(const QString &portName, int baudRate)
{
#ifdef HAS_SERIALPORT
    if (m_serial->isOpen())
        m_serial->close();

    m_serial->setPortName(portName);
    m_serial->setBaudRate(baudRate);
    m_serial->setDataBits(QSerialPort::Data8);
    m_serial->setParity(QSerialPort::NoParity);
    m_serial->setStopBits(QSerialPort::OneStop);
    m_serial->setFlowControl(QSerialPort::NoFlowControl);

    bool ok = m_serial->open(QIODevice::ReadWrite);
    if (ok) {
        m_connected = true;
        setStatus("指纹模块已连接");
        qDebug() << "[Fingerprint] Opened" << portName << "@" << baudRate;
    } else {
        m_connected = false;
        setStatus("连接失败: " + m_serial->errorString());
        qWarning() << "[Fingerprint] Open failed:" << m_serial->errorString();
    }
    emit connectedChanged();
    return ok;
#else
    Q_UNUSED(portName)
    Q_UNUSED(baudRate)
    setStatus("串口不可用（未编译 SerialPort 模块）");
    qWarning() << "[Fingerprint] SerialPort not available";
    return false;
#endif
}

void FingerprintService::close()
{
    cancelEnroll();
    cancelVerify();
#ifdef HAS_SERIALPORT
    if (m_serial && m_serial->isOpen())
        m_serial->close();
#endif
    m_connected = false;
    emit connectedChanged();
}

// ── 录入流程 ──────────────────────────────────────────────

void FingerprintService::startEnroll(int fingerId)
{
    if (m_enrolling || m_verifying)
        return;

#ifndef HAS_SERIALPORT
    emit enrollFailed(QStringLiteral("未编译串口模块，无法使用指纹"));
    setStatus(QStringLiteral("串口不可用"));
    return;
#endif
    if (!m_connected) {
        emit enrollFailed(QStringLiteral("指纹模块未连接，请检查串口与波特率"));
        setStatus(QStringLiteral("指纹模块未连接"));
        qWarning() << "[Fingerprint] startEnroll ignored: serial not connected";
        return;
    }

    m_targetFingerId = fingerId;
    m_enrolling = true;
    m_enrollStep = 1;
    m_state = State::EnrollWaitImage1;
    emit enrollingChanged();
    emit enrollStepChanged();
    setStatus("请按压手指 (第1次)");

    sendCommand(CMD_GEN_IMAGE);
    m_timeout->start();
}

void FingerprintService::cancelEnroll()
{
    if (!m_enrolling) return;
    m_enrolling = false;
    m_state = State::Idle;
    m_timeout->stop();
    emit enrollingChanged();
    setStatus("录入已取消");
}

// ── 验证流程 ──────────────────────────────────────────────

void FingerprintService::startVerify()
{
    if (m_enrolling || m_verifying)
        return;

#ifndef HAS_SERIALPORT
    emit verifyFailed(QStringLiteral("未编译串口模块，无法使用指纹"));
    setStatus(QStringLiteral("串口不可用"));
    return;
#endif
    if (!m_connected) {
        emit verifyFailed(QStringLiteral("指纹模块未连接，请检查串口与波特率"));
        setStatus(QStringLiteral("指纹模块未连接"));
        qWarning() << "[Fingerprint] startVerify ignored: serial not connected";
        return;
    }

    m_verifying = true;
    m_state = State::VerifyWaitImage;
    emit verifyingChanged();
    setStatus("请按压手指验证");

    sendCommand(CMD_GEN_IMAGE);
    m_timeout->start();
}

void FingerprintService::cancelVerify()
{
    if (!m_verifying) return;
    m_verifying = false;
    m_state = State::Idle;
    m_timeout->stop();
    emit verifyingChanged();
    setStatus("验证已取消");
}

// ── 删除 ──────────────────────────────────────────────────

void FingerprintService::removeFingerprint(int fingerId)
{
    QByteArray params;
    params.append(static_cast<char>((fingerId >> 8) & 0xFF));
    params.append(static_cast<char>(fingerId & 0xFF));
    params.append(static_cast<char>(0x00));
    params.append(static_cast<char>(0x01)); // 删除 1 个
    sendCommand(CMD_DELETE_CHAR, params);
    setStatus("删除指纹 #" + QString::number(fingerId));
}

void FingerprintService::removeAll()
{
    sendCommand(CMD_EMPTY);
    setStatus("清空指纹库...");
}

// ── 协议帧构建 ────────────────────────────────────────────

QByteArray FingerprintService::buildPacket(quint8 pid, const QByteArray &data) const
{
    QByteArray pkt;
    // 帧头 2 字节
    pkt.append(static_cast<char>(0xEF));
    pkt.append(static_cast<char>(0x01));
    // 地址 4 字节
    pkt.append(static_cast<char>(0xFF));
    pkt.append(static_cast<char>(0xFF));
    pkt.append(static_cast<char>(0xFF));
    pkt.append(static_cast<char>(0xFF));
    // 包标识 1 字节
    pkt.append(static_cast<char>(pid));
    // 长度 2 字节 (数据长度 + 校验2字节)
    quint16 len = static_cast<quint16>(data.size() + 2);
    pkt.append(static_cast<char>((len >> 8) & 0xFF));
    pkt.append(static_cast<char>(len & 0xFF));
    // 数据
    pkt.append(data);
    // 校验和 = pid + len_high + len_low + data bytes
    quint16 checksum = pid + ((len >> 8) & 0xFF) + (len & 0xFF);
    for (auto b : data)
        checksum += static_cast<quint8>(b);
    pkt.append(static_cast<char>((checksum >> 8) & 0xFF));
    pkt.append(static_cast<char>(checksum & 0xFF));

    return pkt;
}

void FingerprintService::sendCommand(quint8 instruction, const QByteArray &params)
{
    QByteArray data;
    data.append(static_cast<char>(instruction));
    data.append(params);
    QByteArray packet = buildPacket(PID_COMMAND, data);

#ifdef HAS_SERIALPORT
    if (m_serial && m_serial->isOpen()) {
        m_serial->write(packet);
        m_serial->flush();
    } else {
        qWarning() << "[Fingerprint] Serial not open, cannot send command";
    }
#else
    Q_UNUSED(packet)
    qWarning() << "[Fingerprint] SerialPort not available";
#endif
}

// ── 数据接收 ──────────────────────────────────────────────

void FingerprintService::onReadyRead()
{
#ifdef HAS_SERIALPORT
    m_buffer.append(m_serial->readAll());

    // 查找帧头
    while (m_buffer.size() >= 12) { // 最小包: 2(头)+4(地址)+1(PID)+2(长)+1(确认码)+2(校验)
        int headerPos = -1;
        for (int i = 0; i < m_buffer.size() - 1; ++i) {
            if (static_cast<quint8>(m_buffer[i]) == 0xEF &&
                static_cast<quint8>(m_buffer[i + 1]) == 0x01) {
                headerPos = i;
                break;
            }
        }
        if (headerPos < 0) {
            m_buffer.clear();
            return;
        }
        if (headerPos > 0)
            m_buffer.remove(0, headerPos);

        if (m_buffer.size() < 9)
            return; // 等待更多数据

        quint16 dataLen = (static_cast<quint8>(m_buffer[7]) << 8)
                        | static_cast<quint8>(m_buffer[8]);
        int totalLen = 9 + dataLen;
        if (m_buffer.size() < totalLen)
            return; // 等待更多数据

        QByteArray packet = m_buffer.left(totalLen);
        m_buffer.remove(0, totalLen);

        if (static_cast<quint8>(packet[6]) == PID_ACK) {
            processResponse(packet);
        }
    }
#endif
}

// ── 响应处理（状态机）─────────────────────────────────────

void FingerprintService::processResponse(const QByteArray &packet)
{
    m_timeout->stop();

    quint8 confirmCode = static_cast<quint8>(packet[9]);
    bool ok = (confirmCode == 0x00);

    switch (m_state) {
    case State::Idle:
        break;

    // ──── 录入流程 ────
    case State::EnrollWaitImage1:
        if (ok) {
            m_state = State::EnrollGenChar1;
            setStatus("正在提取特征...");
            QByteArray p;
            p.append(static_cast<char>(0x01)); // BufferID = 1
            sendCommand(CMD_IMG_TO_CHAR, p);
            m_timeout->start();
        } else {
            // 手指未检测到，重试
            setStatus("请按压手指 (第1次)");
            QTimer::singleShot(200, this, [this]() {
                if (m_state == State::EnrollWaitImage1) {
                    sendCommand(CMD_GEN_IMAGE);
                    m_timeout->start();
                }
            });
        }
        break;

    case State::EnrollGenChar1:
        if (ok) {
            m_enrollStep = 2;
            m_state = State::EnrollWaitImage2;
            emit enrollStepChanged();
            emit needSecondPress();
            setStatus("请松开并再次按压 (第2次)");
            QTimer::singleShot(1500, this, [this]() {
                if (m_state == State::EnrollWaitImage2) {
                    sendCommand(CMD_GEN_IMAGE);
                    m_timeout->start();
                }
            });
        } else {
            m_enrolling = false;
            m_state = State::Idle;
            emit enrollingChanged();
            emit enrollFailed("特征提取失败");
            setStatus("特征提取失败");
        }
        break;

    case State::EnrollWaitImage2:
        if (ok) {
            m_state = State::EnrollGenChar2;
            setStatus("正在提取特征...");
            QByteArray p;
            p.append(static_cast<char>(0x02)); // BufferID = 2
            sendCommand(CMD_IMG_TO_CHAR, p);
            m_timeout->start();
        } else {
            setStatus("请按压手指 (第2次)");
            QTimer::singleShot(200, this, [this]() {
                if (m_state == State::EnrollWaitImage2) {
                    sendCommand(CMD_GEN_IMAGE);
                    m_timeout->start();
                }
            });
        }
        break;

    case State::EnrollGenChar2:
        if (ok) {
            m_state = State::EnrollRegModel;
            setStatus("正在合并模板...");
            sendCommand(CMD_REG_MODEL);
            m_timeout->start();
        } else {
            m_enrolling = false;
            m_state = State::Idle;
            emit enrollingChanged();
            emit enrollFailed("第二次特征提取失败");
            setStatus("第二次特征提取失败");
        }
        break;

    case State::EnrollRegModel:
        if (ok) {
            m_state = State::EnrollStore;
            setStatus("正在存储...");
            QByteArray p;
            p.append(static_cast<char>(0x01)); // BufferID = 1
            p.append(static_cast<char>((m_targetFingerId >> 8) & 0xFF));
            p.append(static_cast<char>(m_targetFingerId & 0xFF));
            sendCommand(CMD_STORE_CHAR, p);
            m_timeout->start();
        } else {
            m_enrolling = false;
            m_state = State::Idle;
            emit enrollingChanged();
            emit enrollFailed("指纹不匹配，请重试");
            setStatus("指纹不匹配");
        }
        break;

    case State::EnrollStore:
        m_enrolling = false;
        m_state = State::Idle;
        emit enrollingChanged();
        if (ok) {
            emit enrollSuccess(m_targetFingerId);
            setStatus("指纹录入成功 #" + QString::number(m_targetFingerId));
        } else {
            emit enrollFailed("存储失败");
            setStatus("存储失败");
        }
        break;

    // ──── 验证流程 ────
    case State::VerifyWaitImage:
        if (ok) {
            m_state = State::VerifyGenChar;
            setStatus("正在提取特征...");
            QByteArray p;
            p.append(static_cast<char>(0x01));
            sendCommand(CMD_IMG_TO_CHAR, p);
            m_timeout->start();
        } else {
            setStatus("请按压手指验证");
            QTimer::singleShot(200, this, [this]() {
                if (m_state == State::VerifyWaitImage) {
                    sendCommand(CMD_GEN_IMAGE);
                    m_timeout->start();
                }
            });
        }
        break;

    case State::VerifyGenChar:
        if (ok) {
            m_state = State::VerifySearch;
            setStatus("正在搜索...");
            QByteArray p;
            p.append(static_cast<char>(0x01)); // BufferID
            p.append(static_cast<char>(0x00)); // 起始页 high
            p.append(static_cast<char>(0x00)); // 起始页 low
            p.append(static_cast<char>(0x00)); // 搜索数量 high
            p.append(static_cast<char>(0xC8)); // 搜索数量 low = 200
            sendCommand(CMD_SEARCH, p);
            m_timeout->start();
        } else {
            m_verifying = false;
            m_state = State::Idle;
            emit verifyingChanged();
            emit verifyFailed("特征提取失败");
            setStatus("特征提取失败");
        }
        break;

    case State::VerifySearch:
        m_verifying = false;
        m_state = State::Idle;
        emit verifyingChanged();
        if (ok && packet.size() >= 14) {
            int fingerId = (static_cast<quint8>(packet[10]) << 8)
                         | static_cast<quint8>(packet[11]);
            int confidence = (static_cast<quint8>(packet[12]) << 8)
                           | static_cast<quint8>(packet[13]);
            emit verifySuccess(fingerId, confidence);
            setStatus("验证成功 #" + QString::number(fingerId));
        } else {
            emit verifyFailed("未找到匹配指纹");
            setStatus("未找到匹配指纹");
        }
        break;
    }
}

void FingerprintService::onTimeoutTick()
{
    if (m_state == State::Idle) return;

    // 对于等待手指按压的状态，自动重试
    if (m_state == State::EnrollWaitImage1 ||
        m_state == State::EnrollWaitImage2 ||
        m_state == State::VerifyWaitImage) {
        sendCommand(CMD_GEN_IMAGE);
        m_timeout->start();
        return;
    }

    // 其他状态超时视为失败
    if (m_enrolling) {
        m_enrolling = false;
        m_state = State::Idle;
        emit enrollingChanged();
        emit enrollFailed("操作超时");
    }
    if (m_verifying) {
        m_verifying = false;
        m_state = State::Idle;
        emit verifyingChanged();
        emit verifyFailed("操作超时");
    }
    setStatus("操作超时");
}

void FingerprintService::setStatus(const QString &text)
{
    if (m_statusText != text) {
        m_statusText = text;
        emit statusTextChanged();
    }
}
