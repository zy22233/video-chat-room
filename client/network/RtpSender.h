/**
 * @file    RtpSender.h
 * @brief   RTP媒体发送模块 - UDP视频/音频RTP封包发送
 * @author  heqingde (911683831@qq.com)
 * @date    2025-07-19
 */
#pragma once

#include <QObject>
#include <QUdpSocket>
#include <QHostAddress>
#include <QByteArray>

/**
 * RTP/UDP发送器
 *
 * 负责将编码后的音视频数据封装为RTP包并通过UDP发送。
 * 使用简单的RTP固定头部（12字节），支持动态Payload Type：
 *   - PT=96: 摄像头视频数据（H.264）
 *   - PT=97: 音频数据（Opus/PCM）
 *   - PT=98: 屏幕共享视频数据（H.264）
 */

class RtpSender : public QObject {
    Q_OBJECT

public:
    explicit RtpSender(QObject *parent = nullptr);
    ~RtpSender();

    /**
     * 设置RTP数据包的目的地址和端口
     * @param host 目标主机地址（IP或域名）
     * @param port 目标UDP端口
     */
    void setDestination(const QString &host, quint16 port);

    /**
     * 发送摄像头视频数据（H.264 NALUs）
     * 自动添加12字节RTP头部，PT=96
     * @param data H.264编码的视频帧数据
     */
    void sendVideoData(const QByteArray &data);

    /**
     * 发送H.264视频数据，按NALU边界分片
     * @param payloadType RTP负载类型
     * @param data H.264 annex-b编码数据
     * @param seqNum 序列号（引用，会被递增）
     * @param timestamp 时间戳（引用，会被递增）
     */
    void sendH264Data(quint8 payloadType, const QByteArray &data,
                      quint16 &seqNum, quint32 &timestamp);

    /**
     * 发送屏幕共享视频数据（H.264 NALUs）
     * 自动添加12字节RTP头部，PT=98
     * @param data H.264编码的屏幕共享帧数据
     */
    void sendScreenData(const QByteArray &data);

    /**
     * 发送音频数据
     * 自动添加12字节RTP头部，PT=97
     * @param data PCM/Opus编码的音频帧数据
     */
    void sendAudioData(const QByteArray &data);

    /**
     * 获取当前序列号（调试用）
     */
    quint16 getVideoSequenceNumber() const { return m_videoSeqNum; }
    quint16 getScreenSequenceNumber() const { return m_screenSeqNum; }
    quint16 getAudioSequenceNumber() const { return m_audioSeqNum; }
    quint32 getVideoTimestamp() const { return m_videoTimestamp; }
    quint32 getScreenTimestamp() const { return m_screenTimestamp; }
    quint32 getAudioTimestamp() const { return m_audioTimestamp; }

private:
    /**
     * 构建RTP固定头部（12字节）
     * @param payloadType 负载类型
     * @param timestamp 时间戳
     * @param seqNum 序列号
     * @return 12字节的RTP头部数据
     */
    static QByteArray buildRtpHeader(quint8 payloadType, quint32 timestamp, quint16 seqNum);

    /**
     * 发送RTP数据包
     * @param header RTP头部
     * @param payload 负载数据
     */
    void sendRtpPacket(const QByteArray &header, const QByteArray &payload);

    // ==================== 成员变量 ====================

    QUdpSocket *m_socket;              // UDP套接字
    QHostAddress m_destAddress;        // 目标地址
    quint16 m_destPort;                // 目标端口

    quint16 m_videoSeqNum;             // 摄像头视频序列号
    quint16 m_screenSeqNum;            // 屏幕共享视频序列号
    quint16 m_audioSeqNum;             // 音频序列号
    quint32 m_videoTimestamp;          // 摄像头视频时间戳（基于90000Hz时钟）
    quint32 m_screenTimestamp;         // 屏幕共享视频时间戳
    quint32 m_audioTimestamp;          // 音频时间戳（基于48000Hz时钟）

    static const quint8 RTP_VERSION = 2;          // RTP版本号
    static const quint8 VIDEO_PAYLOAD_TYPE = 96;   // 摄像头视频PT
    static const quint8 AUDIO_PAYLOAD_TYPE = 97;   // 音频PT
    static const quint8 SCREEN_PAYLOAD_TYPE = 98;  // 屏幕共享视频PT
    static const int VIDEO_CLOCK_RATE = 90000;     // 视频时钟频率
    static const int AUDIO_CLOCK_RATE = 44100;     // 音频时钟频率
    static const int VIDEO_TIMESTAMP_INC = 3600;   // 视频时间戳增量（每帧25fps: 90000/25）
    static const int AUDIO_TIMESTAMP_INC = 882;    // 音频时间戳增量（每帧20ms: 44100*0.02）
    static const int MAX_UDP_PACKET_SIZE = 1400;    // UDP包最大负载大小（避免IP层分片，以太网MTU≈1500）
};

