/**
 * @file    RtpSender.cpp
 * @brief   RTP媒体发送模块实现 - 12字节RTP头部封包与分片
 * @author  heqingde (911683831@qq.com)
 * @date    2025-07-19
 */
#include "RtpSender.h"
#include <QDebug>
#include <QVariant>
const quint8 RtpSender::RTP_VERSION ;          // RTP版本号
 const quint8 RtpSender::VIDEO_PAYLOAD_TYPE ;   // 摄像头视频PT
 const quint8 RtpSender::AUDIO_PAYLOAD_TYPE ;   // 音频PT
 const quint8 RtpSender::SCREEN_PAYLOAD_TYPE ;  // 屏幕共享视频PT
 const int RtpSender::VIDEO_CLOCK_RATE ;     // 视频时钟频率
 const int RtpSender::AUDIO_CLOCK_RATE ;     // 音频时钟频率
 const int RtpSender::VIDEO_TIMESTAMP_INC;   // 视频时间戳增量（每帧25fps: 90000/25）
 const int RtpSender::AUDIO_TIMESTAMP_INC ;    // 音频时间戳增量（每帧20ms: 48000*0.02）
 const int RtpSender::MAX_UDP_PACKET_SIZE ;    // UDP包最大负载大小（避免IP分片）

// ==================== 构造/析构 ====================

RtpSender::RtpSender(QObject *parent)
    : QObject(parent)
    , m_socket(new QUdpSocket(this))
    , m_destPort(0)
    , m_videoSeqNum(0)
    , m_screenSeqNum(0)
    , m_audioSeqNum(0)
    , m_videoTimestamp(0)
    , m_screenTimestamp(0)
    , m_audioTimestamp(0)
{
    // 增大UDP发送缓冲区，避免大包发送失败
    m_socket->setSocketOption(QAbstractSocket::SendBufferSizeSocketOption, QVariant(131072));
    m_socket->setSocketOption(QAbstractSocket::ReceiveBufferSizeSocketOption, QVariant(131072));
}

RtpSender::~RtpSender()
{
}

// ==================== 目标地址设置 ====================

void RtpSender::setDestination(const QString &host, quint16 port)
{
    m_destAddress.setAddress(host);
    m_destPort = port;

    // 重置序列号和时间戳
    m_videoSeqNum = 0;
    m_screenSeqNum = 0;
    m_audioSeqNum = 0;
    m_videoTimestamp = 0;
    m_screenTimestamp = 0;
    m_audioTimestamp = 0;

    qDebug() << "RTP发送目标已设置:" << host << port;
}

// ==================== 构建RTP头部 ====================

QByteArray RtpSender::buildRtpHeader(quint8 payloadType, quint32 timestamp, quint16 seqNum)
{
    // RTP固定头部格式（12字节）:
    //   0                   1                   2                   3
    //   0 1 2 3 4 5 6 7 8 9 0 1 2 3 4 5 6 7 8 9 0 1 2 3 4 5 6 7 8 9 0 1
    //  +-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+
    //  |V=2|P|X| CC    |M|     PT      |       sequence number         |
    //  +-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+
    //  |                           timestamp                           |
    //  +-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+
    //  |           synchronization source (SSRC) identifier          |
    //  +-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+

    QByteArray header(12, Qt::Uninitialized);

    // Byte 0: V=2 (版本2), P=0 (无填充), X=0 (无扩展), CC=0 (无CSRC)
    header[0] = static_cast<char>((RTP_VERSION << 6) & 0xC0);

    // Byte 1: M=0 (无标记), PT=payloadType
    header[1] = static_cast<char>(payloadType & 0x7F);

    // Byte 2-3: 序列号（大端序）
    header[2] = static_cast<char>((seqNum >> 8) & 0xFF);
    header[3] = static_cast<char>(seqNum & 0xFF);

    // Byte 4-7: 时间戳（大端序）
    header[4] = static_cast<char>((timestamp >> 24) & 0xFF);
    header[5] = static_cast<char>((timestamp >> 16) & 0xFF);
    header[6] = static_cast<char>((timestamp >> 8) & 0xFF);
    header[7] = static_cast<char>(timestamp & 0xFF);

    // Byte 8-11: SSRC（根据PT区分：摄像头=1，屏幕=2，音频=3）
    quint32 ssrc = 1;
    if (payloadType == SCREEN_PAYLOAD_TYPE) ssrc = 2;
    else if (payloadType == AUDIO_PAYLOAD_TYPE) ssrc = 3;
    header[8] = static_cast<char>((ssrc >> 24) & 0xFF);
    header[9] = static_cast<char>((ssrc >> 16) & 0xFF);
    header[10] = static_cast<char>((ssrc >> 8) & 0xFF);
    header[11] = static_cast<char>(ssrc & 0xFF);

    return header;
}

// 在 H.264 annex-b 数据中查找下一个 NALU 起始码位置
// 起始码格式: 00 00 01 或 00 00 00 01
// 返回起始码的索引位置，找不到返回 -1
static int findNextNaluStart(const QByteArray &data, int startPos)
{
    for (int i = startPos; i < data.size() - 3; i++) {
        if (static_cast<quint8>(data[i]) == 0x00 &&
            static_cast<quint8>(data[i+1]) == 0x00) {
            if (static_cast<quint8>(data[i+2]) == 0x01) {
                return i; // 3-byte start code 00 00 01
            }
            if (i + 3 < data.size() &&
                static_cast<quint8>(data[i+2]) == 0x00 &&
                static_cast<quint8>(data[i+3]) == 0x01) {
                return i; // 4-byte start code 00 00 00 01
            }
        }
    }
    return -1;
}

// 发送 H.264 视频数据，按 NALU 边界分片
// payloadType: RTP PT (VIDEO_PAYLOAD_TYPE 或 SCREEN_PAYLOAD_TYPE)
// data: H.264 annex-b 编码数据
// seqNum: 序列号引用（会被递增）
// timestamp: 时间戳
void RtpSender::sendH264Data(quint8 payloadType, const QByteArray &data,
                              quint16 &seqNum, quint32 &timestamp)
{
    if (data.isEmpty()) return;

    int offset = 0;
    while (offset < data.size()) {
        // 找到下一个 NALU 起始码
        int nextNalu = findNextNaluStart(data, offset + 1);
        if (nextNalu < 0) nextNalu = data.size();

        int chunkSize = nextNalu - offset;
        QByteArray chunk = data.mid(offset, chunkSize);

        bool isLast = (nextNalu >= data.size());

        if (chunk.size() <= MAX_UDP_PACKET_SIZE) {
            // 单包可发送
            QByteArray header = buildRtpHeader(payloadType, timestamp, seqNum);
            if (isLast) header[1] = header.at(1) | 0x80; // Marker
            sendRtpPacket(header, chunk);
            seqNum++;
        } else {
            // 单个 NALU 太大，需要硬切分（这种情况应很少见）
            int subOffset = 0;
            int subTotal = chunk.size();
            while (subOffset < subTotal) {
                int subChunkSize = qMin(MAX_UDP_PACKET_SIZE, subTotal - subOffset);
                QByteArray subChunk = chunk.mid(subOffset, subChunkSize);
                QByteArray header = buildRtpHeader(payloadType, timestamp, seqNum);
                bool isLastSub = (subOffset + subChunkSize >= subTotal) && isLast;
                if (isLastSub) header[1] = header.at(1) | 0x80;
                sendRtpPacket(header, subChunk);
                subOffset += subChunkSize;
                seqNum++;
            }
        }

        offset = nextNalu;
    }

    timestamp += VIDEO_TIMESTAMP_INC;
}

// ==================== 发送RTP数据包 ====================

void RtpSender::sendRtpPacket(const QByteArray &header, const QByteArray &payload)
{
    if (m_destAddress.isNull() || m_destPort == 0) {
        qWarning() << "RTP发送目标未设置";
        return;
    }

    // 组装完整的RTP包（头部 + 负载）
    QByteArray packet = header + payload;
    qint64 written = m_socket->writeDatagram(packet, m_destAddress, m_destPort);

    if (written < 0) {
        qWarning() << "RTP数据包发送失败:" << m_socket->errorString();
    }
}

// ==================== 发送视频数据 ====================

void RtpSender::sendVideoData(const QByteArray &data)
{
    sendH264Data(VIDEO_PAYLOAD_TYPE, data, m_videoSeqNum, m_videoTimestamp);
}

// ==================== 发送屏幕共享视频数据 ====================

void RtpSender::sendScreenData(const QByteArray &data)
{
    sendH264Data(SCREEN_PAYLOAD_TYPE, data, m_screenSeqNum, m_screenTimestamp);
}

// ==================== 发送音频数据 ====================

void RtpSender::sendAudioData(const QByteArray &data)
{
    if (data.isEmpty()) return;

    if (data.size() <= MAX_UDP_PACKET_SIZE) {
        QByteArray header = buildRtpHeader(AUDIO_PAYLOAD_TYPE,
                                           m_audioTimestamp, m_audioSeqNum);
        header[1] = header.at(1) | 0x80; // 音频单包设 Marker
        sendRtpPacket(header, data);
        m_audioSeqNum++;
        m_audioTimestamp += AUDIO_TIMESTAMP_INC;
    } else {
        // 音频数据过大，简单分片
        int offset = 0;
        int totalSize = data.size();
        while (offset < totalSize) {
            int chunkSize = qMin(MAX_UDP_PACKET_SIZE, totalSize - offset);
            QByteArray chunk = data.mid(offset, chunkSize);
            QByteArray header = buildRtpHeader(AUDIO_PAYLOAD_TYPE,
                                               m_audioTimestamp, m_audioSeqNum);
            if (offset + chunkSize >= totalSize) {
                header[1] = header.at(1) | 0x80;
            }
            sendRtpPacket(header, chunk);
            offset += chunkSize;
            m_audioSeqNum++;
        }
        m_audioTimestamp += AUDIO_TIMESTAMP_INC;
    }
}

