/**
 * @file    RtpReceiver.h
 * @brief   RTP媒体接收模块 - UDP视频/音频RTP解包分发
 * @author  heqingde (911683831@qq.com)
 * @date    2025-07-19
 */
#pragma once

#include <QObject>
#include <QUdpSocket>
#include <QHostAddress>
#include <QMap>
#include <QByteArray>

/**
 * RTP/UDP接收器
 *
 * 负责绑定本地UDP端口，接收RTP数据包，解析RTP固定头部（12字节），
 * 按Payload Type分发视频/音频数据，并支持分片数据的缓冲重组。
 *   - PT=96: 摄像头视频数据（H.264）
 *   - PT=97: 音频数据
 *   - PT=98: 屏幕共享视频数据（H.264）
 */

class RtpReceiver : public QObject {
    Q_OBJECT

public:
    explicit RtpReceiver(QObject *parent = nullptr);
    ~RtpReceiver();

    /**
     * 绑定本地UDP端口
     * @param port 本地监听端口，默认10000
     * @return 绑定成功返回true
     */
    bool bind(quint16 port = 10000);

    /**
     * 关闭接收器
     */
    void close();

    /**
     * 是否已绑定
     */
    bool isBound() const;

    /**
     * 获取当前绑定的端口
     */
    quint16 getBoundPort() const;

signals:
    /**
     * 接收到摄像头视频数据信号
     * @param data H.264摄像头视频帧数据（已重组）
     */
    void videoDataReceived(const QByteArray &data);

    /**
     * 接收到屏幕共享视频数据信号
     * @param data H.264屏幕共享帧数据（已重组）
     */
    void screenDataReceived(const QByteArray &data);

    /**
     * 接收到音频数据信号
     * @param data 音频PCM数据（已重组）
     */
    void audioDataReceived(const QByteArray &data);

private slots:
    /**
     * UDP数据到达槽函数
     */
    void onDatagramReady();

private:
    /**
     * 解析RTP固定头部
     * @param packet 完整的RTP包
     * @param outPayloadType 输出负载类型
     * @param outTimestamp 输出时间戳
     * @param outSeqNum 输出序列号
     * @param outMarker 输出标记位
     * @param outPayloadData 输出负载数据（不包含头部）
     * @return 解析成功返回true
     */
    bool parseRtpHeader(const QByteArray &packet,
                        quint8 &outPayloadType,
                        quint32 &outTimestamp,
                        quint16 &outSeqNum,
                        bool &outMarker,
                        quint32 &outSsrc,
                        QByteArray &outPayloadData);

    // ==================== 成员变量 ====================

    QUdpSocket *m_socket;              // UDP套接字
    quint16 m_boundPort;                // 绑定的端口

    // 分片重组缓冲区（按SSRC分组的缓冲区）
    QMap<quint32, QByteArray> m_videoReassemblyBuffer;    // 摄像头视频分片重组缓冲
    QMap<quint32, quint16> m_videoExpectedSeqNum;         // 摄像头视频期望的下一个序列号
    QMap<quint32, bool> m_videoFrameCorrupted;             // 摄像头视频当前帧是否损坏（丢包）
    QMap<quint32, QByteArray> m_screenReassemblyBuffer;   // 屏幕共享视频分片重组缓冲
    QMap<quint32, quint16> m_screenExpectedSeqNum;        // 屏幕共享视频期望的下一个序列号
    QMap<quint32, bool> m_screenFrameCorrupted;            // 屏幕共享视频当前帧是否损坏（丢包）
    QMap<quint32, QByteArray> m_audioReassemblyBuffer;    // 音频分片重组缓冲
    QMap<quint32, quint16> m_audioExpectedSeqNum;         // 音频期望的下一个序列号

    static const quint8 VIDEO_PAYLOAD_TYPE = 96;   // 摄像头视频PT
    static const quint8 AUDIO_PAYLOAD_TYPE = 97;   // 音频PT
    static const quint8 SCREEN_PAYLOAD_TYPE = 98;  // 屏幕共享视频PT
    static const int RTP_HEADER_SIZE = 12;          // RTP固定头部大小
    static const int REASSEMBLY_TIMEOUT_MS = 200;   // 重组超时（毫秒）
};

