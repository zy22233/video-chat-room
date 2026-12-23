/**
 * @file    VideoDecoder.h
 * @brief   H.264视频解码模块 - FFmpeg解码器封装
 * @author  heqingde (911683831@qq.com)
 * @date    2025-07-19
 */
#pragma once

#include <QObject>
#include <QImage>
#include <QByteArray>

// FFmpeg 前向声明
struct AVCodecContext;
struct AVFrame;
struct AVPacket;
struct SwsContext;

/**
 * H.264视频解码器
 *
 * 基于FFmpeg的libavcodec和libswscale实现。
 * 接收H.264 NALUs数据，解码后转换为QImage（RGB格式）。
 * 支持H.264 baseline/main/high profile。
 */

class VideoDecoder : public QObject {
    Q_OBJECT

public:
    explicit VideoDecoder(QObject *parent = nullptr);
    ~VideoDecoder();

    /**
     * 初始化解码器
     * 自动查找系统中可用的H.264解码器
     * @return 初始化成功返回true
     */
    bool init();

    /**
     * 解码H.264数据
     * @param h264Data H.264 NALUs数据
     * @return 解码后的QImage，失败返回空QImage
     */
    QImage decode(const QByteArray &h264Data);

    /**
     * 释放解码器资源
     */
    void release();

    /**
     * 解码器是否已初始化
     */
    bool isInitialized() const { return m_initialized; }

    /**
     * 获取解码后的视频宽度
     */
    int getWidth() const { return m_width; }

    /**
     * 获取解码后的视频高度
     */
    int getHeight() const { return m_height; }

signals:
    /**
     * 帧解码完成信号
     * @param image 解码后的QImage
     */
    void frameDecoded(const QImage &image);

private:
    /**
     * 将解码后的YUV帧转换为QImage
     * @param frame 解码后的AVFrame（YUV420P格式）
     * @return 转换后的QImage
     */
    QImage avFrameToQImage(AVFrame *frame);

    /**
     * 创建或更新SWS上下文
     * @param width 视频宽度
     * @param height 视频高度
     * @return 成功返回true
     */
    bool ensureSwsContext(int width, int height);

    // ==================== 成员变量 ====================

    AVCodecContext *m_codecContext;    // 解码器上下文
    SwsContext *m_swsContext;          // 像素格式转换上下文
    AVFrame *m_frame;                  // 解码后的帧
    AVFrame *m_rgbFrame;               // RGB格式帧
    AVPacket *m_packet;                // 解码输入包

    int m_width;                      // 视频宽度
    int m_height;                     // 视频高度
    bool m_initialized;               // 是否已初始化
};

