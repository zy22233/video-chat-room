/**
 * @file    RtpReceiver.cpp
 * @brief   RTP媒体接收模块实现 - RTP分片重组与PT分发
 * @author  heqingde (911683831@qq.com)
 * @date    2025-07-19
 */
#include "RtpReceiver.h"
#include <QDebug>
#include <QVariant>

// ==================== 构造/析构 ====================

RtpReceiver::RtpReceiver(QObject *parent)
    : QObject(parent)
    , m_socket(new QUdpSocket(this))
    , m_boundPort(0)
{
    // 连接readyRead信号
    connect(m_socket, &QUdpSocket::readyRead, this, &RtpReceiver::onDatagramReady);
    // 增大UDP接收缓冲区，避免高码率视频时丢包
    m_socket->setSocketOption(QAbstractSocket::ReceiveBufferSizeSocketOption, QVariant(512 * 1024));
}

RtpReceiver::~RtpReceiver()
{
    close();
}

// ==================== 绑定/关闭 ====================

bool RtpReceiver::bind(quint16 port)
{
    // 关闭已有的绑定
    if (m_socket->state() != QAbstractSocket::UnconnectedState) {
        m_socket->close();
    }

    // 清除重组缓冲区
    m_videoReassemblyBuffer.clear();
    m_videoExpectedSeqNum.clear();
    m_screenReassemblyBuffer.clear();
    m_screenExpectedSeqNum.clear();
    m_audioReassemblyBuffer.clear();
    m_audioExpectedSeqNum.clear();

    // 绑定UDP端口
    if (m_socket->bind(QHostAddress::Any, port, QUdpSocket::ShareAddress)) {
        m_boundPort = m_socket->localPort();
        qDebug() << "RTP接收器已绑定端口:" << m_boundPort;
        return true;
    } else {
        qWarning() << "RTP接收器绑定失败:" << m_socket->errorString();
        m_boundPort = 0;
        return false;
    }
}

void RtpReceiver::close()
{
    m_socket->close();
    m_boundPort = 0;

    // 清除重组缓冲区
    m_videoReassemblyBuffer.clear();
    m_videoExpectedSeqNum.clear();
    m_audioReassemblyBuffer.clear();
    m_audioExpectedSeqNum.clear();

    qDebug() << "RTP接收器已关闭";
}

bool RtpReceiver::isBound() const
{
    return m_socket->state() == QAbstractSocket::BoundState;
}

quint16 RtpReceiver::getBoundPort() const
{
    return m_boundPort;
}

// ==================== 解析RTP头部 ====================

bool RtpReceiver::parseRtpHeader(const QByteArray &packet,
                                  quint8 &outPayloadType,
                                  quint32 &outTimestamp,
                                  quint16 &outSeqNum,
                                  bool &outMarker,
                                  quint32 &outSsrc,
                                  QByteArray &outPayloadData)
{
    // 检查包长度是否至少包含12字节RTP头部
    if (packet.size() < RTP_HEADER_SIZE) {
        return false;
    }

    // 解析Byte 0: V(2bits) | P(1bit) | X(1bit) | CC(4bits)
    quint8 byte0 = static_cast<quint8>(packet[0]);
    quint8 version = (byte0 >> 6) & 0x03;

    // 验证RTP版本号
    if (version != 2) {
        qWarning() << "无效的RTP版本号:" << version;
        return false;
    }

    // 解析Byte 1: M(1bit) | PT(7bits)
    quint8 byte1 = static_cast<quint8>(packet[1]);
    outMarker = (byte1 >> 7) & 0x01;
    outPayloadType = byte1 & 0x7F;

    // 解析Byte 2-3: 序列号（大端序）
    outSeqNum = (static_cast<quint8>(packet[2]) << 8) |
                static_cast<quint8>(packet[3]);

    // 解析Byte 4-7: 时间戳（大端序）
    outTimestamp = (static_cast<quint32>(static_cast<quint8>(packet[4])) << 24) |
                   (static_cast<quint32>(static_cast<quint8>(packet[5])) << 16) |
                   (static_cast<quint32>(static_cast<quint8>(packet[6])) << 8) |
                   static_cast<quint32>(static_cast<quint8>(packet[7]));

    // 解析Byte 8-11: SSRC（同步源标识符）
    outSsrc = (static_cast<quint32>(static_cast<quint8>(packet[8])) << 24) |
              (static_cast<quint32>(static_cast<quint8>(packet[9])) << 16) |
              (static_cast<quint32>(static_cast<quint8>(packet[10])) << 8) |
              static_cast<quint32>(static_cast<quint8>(packet[11]));

    // 提取负载数据（跳过RTP头部）
    outPayloadData = packet.mid(RTP_HEADER_SIZE);

    return true;
}

// ==================== 数据到达处理 ====================

void RtpReceiver::onDatagramReady()
{
    // 循环读取所有待处理的数据报
    while (m_socket->hasPendingDatagrams()) {
        QByteArray datagram;
        datagram.resize(static_cast<int>(m_socket->pendingDatagramSize()));

        QHostAddress senderAddress;
        quint16 senderPort;
        qint64 bytesRead = m_socket->readDatagram(datagram.data(), datagram.size(),
                                                   &senderAddress, &senderPort);

        if (bytesRead < RTP_HEADER_SIZE) {
            continue;
        }

        datagram.resize(static_cast<int>(bytesRead));

        // 解析RTP头部
        quint8 payloadType = 0;
        quint32 timestamp = 0;
        quint16 seqNum = 0;
        bool marker = false;
        quint32 ssrc = 0;
        QByteArray payloadData;

        if (!parseRtpHeader(datagram, payloadType, timestamp,
                            seqNum, marker, ssrc, payloadData)) {
            continue;
        }

        if (payloadData.isEmpty()) {
            continue;
        }

        // 根据Payload Type分发到对应的信号
        if (payloadType == VIDEO_PAYLOAD_TYPE) {
            // 视频数据：按SSRC分组重组，检测丢包
            quint16 expectedSeq = m_videoExpectedSeqNum.value(ssrc, 0);
            bool isNewFrame = m_videoReassemblyBuffer[ssrc].isEmpty();

            if (expectedSeq != 0 && seqNum != expectedSeq) {
                // 序列号断裂 = 丢包
                if (isNewFrame) {
                    // 新帧第一个包就丢了，标记损坏
                    m_videoFrameCorrupted[ssrc] = true;
                } else {
                    // 当前帧中间丢包
                    m_videoFrameCorrupted[ssrc] = true;
                    m_videoReassemblyBuffer[ssrc].clear();
                }
            } else if (isNewFrame) {
                m_videoFrameCorrupted[ssrc] = false;
            }

            // 追加到缓冲区
            m_videoReassemblyBuffer[ssrc].append(payloadData);
            m_videoExpectedSeqNum[ssrc] = seqNum + 1;

            // Marker=1 表示一帧的最后一个包
            if (marker) {
                if (!m_videoFrameCorrupted.value(ssrc, false)) {
                    emit videoDataReceived(m_videoReassemblyBuffer[ssrc]);
                }
                m_videoReassemblyBuffer[ssrc].clear();
                m_videoFrameCorrupted[ssrc] = false;
            }
        } else if (payloadType == SCREEN_PAYLOAD_TYPE) {
            // 屏幕共享视频数据：按SSRC分组重组，检测丢包
            quint16 expectedSeq = m_screenExpectedSeqNum.value(ssrc, 0);
            bool isNewFrame = m_screenReassemblyBuffer[ssrc].isEmpty();

            if (expectedSeq != 0 && seqNum != expectedSeq) {
                if (isNewFrame) {
                    m_screenFrameCorrupted[ssrc] = true;
                } else {
                    m_screenFrameCorrupted[ssrc] = true;
                    m_screenReassemblyBuffer[ssrc].clear();
                }
            } else if (isNewFrame) {
                m_screenFrameCorrupted[ssrc] = false;
            }
            m_screenReassemblyBuffer[ssrc].append(payloadData);
            m_screenExpectedSeqNum[ssrc] = seqNum + 1;
            if (marker) {
                if (!m_screenFrameCorrupted.value(ssrc, false)) {
                    emit screenDataReceived(m_screenReassemblyBuffer[ssrc]);
                }
                m_screenReassemblyBuffer[ssrc].clear();
                m_screenFrameCorrupted[ssrc] = false;
            }
        } else if (payloadType == AUDIO_PAYLOAD_TYPE) {
            // 音频数据：每包直接发射（音频帧通常较小）
            emit audioDataReceived(payloadData);
        } else {
            qDebug() << "收到未知的RTP Payload Type:" << payloadType
                     << "来自:" << senderAddress << senderPort;
        }
    }
}

