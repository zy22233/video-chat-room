/**
 * @file    VideoEncoder.h
 * @brief   H.264视频编码模块 - FFmpeg编码器封装
 * @author  heqingde (911683831@qq.com)
 * @date    2025-07-19
 */
#pragma once

#include <QObject>
#include <QImage>
#include <QByteArray>

// FFmpeg 前向声明，避免头文件暴露
struct AVCodecContext;
struct AVFrame;
struct AVPacket;
struct SwsContext;

/**
 * H.264视频编码器
 *
 * 基于FFmpeg的libavcodec和libswscale实现。
 * 接收QImage（RGB格式），转换为YUV420P后编码为H.264 NALUs。
 * 支持x264或openh264编码器，自动回退选择可用编码器。
 */

class VideoEncoder : public QObject {
    Q_OBJECT

public:
    explicit VideoEncoder(QObject *parent = nullptr);
    ~VideoEncoder();

    /**
     * 初始化编码器
     * @param width 视频宽度
     * @param height 视频高度
     * @param fps 帧率，默认25
     * @param bitrate 码率（bps），默认500000
     * @param screenMode 是否为屏幕共享模式（屏幕内容使用更高质量和不同编码参数）
     * @return 初始化成功返回true
     */
    bool init(int width, int height, int fps = 25, int bitrate = 500000, bool screenMode = false);

    /**
     * 编码一帧图像
     * @param image 输入的QImage（RGB格式）
     * @return 编码后的H.264 NALUs数据，失败返回空QByteArray
     */
    QByteArray encode(const QImage &image);

    /**
     * 释放编码器资源
     */
    void release();

    /**
     * 编码器是否已初始化
     */
    bool isInitialized() const { return m_initialized; }

    /**
     * 获取编码器宽度
     */
    int getWidth() const { return m_width; }

    /**
     * 获取编码器高度
     */
    int getHeight() const { return m_height; }

signals:
    /**
     * 帧编码完成信号
     * @param data H.264 NALUs数据
     * @param pts 编码时间戳
     */
    void frameEncoded(const QByteArray &data, qint64 pts);

private:
    /**
     * 查找并打开可用的H.264编码器
     * 优先尝试libx264，回退到openh264
     * @return 成功返回true
     */
    bool openCodec();

    /**
     * 将QImage转换为AVFrame（YUV420P格式）
     * @param image 输入图像
     * @return 转换后的AVFrame，失败返回nullptr
     */
    AVFrame* imageToAVFrame(const QImage &image);

    // ==================== 成员变量 ====================

    AVCodecContext *m_codecContext;    // 编码器上下文
    SwsContext *m_swsContext;          // 像素格式转换上下文
    AVFrame *m_yuvFrame;              // YUV420P帧缓冲
    AVPacket *m_packet;               // 编码输出包

    int m_width;                      // 视频宽度
    int m_height;                     // 视频高度
    int m_fps;                        // 帧率
    int m_bitrate;                    // 码率
    bool m_screenMode;                // 是否为屏幕共享模式
    bool m_initialized;               // 是否已初始化
    qint64 m_pts;                     // 当前显示时间戳
    QByteArray m_spsPps;              // 缓存的SPS/PPS数据（用于关键帧前重发）
};

