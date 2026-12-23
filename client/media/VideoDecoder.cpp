/**
 * @file    VideoDecoder.cpp
 * @brief   H.264视频解码模块实现 - FFmpeg YUV420P转RGB解码
 * @author  heqingde (911683831@qq.com)
 * @date    2025-07-19
 */
#include "VideoDecoder.h"

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavutil/imgutils.h>
#include <libswscale/swscale.h>
}

#include <QDebug>

// ==================== 构造/析构 ====================

VideoDecoder::VideoDecoder(QObject *parent)
    : QObject(parent)
    , m_codecContext(nullptr)
    , m_swsContext(nullptr)
    , m_frame(nullptr)
    , m_rgbFrame(nullptr)
    , m_packet(nullptr)
    , m_width(0)
    , m_height(0)
    , m_initialized(false)
{
}

VideoDecoder::~VideoDecoder()
{
    release();
}

// ==================== 初始化 ====================

bool VideoDecoder::init()
{
    // 释放已有资源
    release();

    // 查找H.264解码器
    const AVCodec *codec = avcodec_find_decoder(AV_CODEC_ID_H264);
    if (!codec) {
        qCritical() << "未找到H.264解码器";
        return false;
    }

    qDebug() << "找到H.264解码器:" << codec->name;

    // 分配解码器上下文
    m_codecContext = avcodec_alloc_context3(codec);
    if (!m_codecContext) {
        qCritical() << "无法分配解码器上下文";
        return false;
    }

    // 打开解码器
    // 对于H.264解码器，线程数设为1以避免复杂度
    m_codecContext->thread_count = 1;

    int ret = avcodec_open2(m_codecContext, codec, nullptr);
    if (ret < 0) {
        char errBuf[AV_ERROR_MAX_STRING_SIZE] = {0};
        av_strerror(ret, errBuf, sizeof(errBuf));
        qCritical() << "无法打开解码器:" << errBuf;
        avcodec_free_context(&m_codecContext);
        return false;
    }

    // 分配解码帧
    m_frame = av_frame_alloc();
    if (!m_frame) {
        qCritical() << "无法分配解码帧";
        release();
        return false;
    }

    // 分配RGB输出帧
    m_rgbFrame = av_frame_alloc();
    if (!m_rgbFrame) {
        qCritical() << "无法分配RGB帧";
        release();
        return false;
    }

    // 分配解码包
    m_packet = av_packet_alloc();
    if (!m_packet) {
        qCritical() << "无法分配AVPacket";
        release();
        return false;
    }

    m_initialized = true;
    qDebug() << "H.264解码器初始化成功";
    return true;
}

// ==================== 确保SWS上下文 ====================

bool VideoDecoder::ensureSwsContext(int width, int height)
{
    // 如果宽高与当前一致，无需重建
    if (m_swsContext && m_width == width && m_height == height) {
        return true;
    }

    // 释放旧上下文
    if (m_swsContext) {
        sws_freeContext(m_swsContext);
        m_swsContext = nullptr;
    }

    m_width = width;
    m_height = height;

    // 必须先 unref 再重新分配。
    // av_frame_get_buffer 内部只在 linesize[0] 为 0 时才重新计算步长；
    // 已分配过 buffer 的帧上直接改 width/height 会沿用上一次的 linesize，
    // 并按旧步长算出偏小的缓冲区（实测 640x480 -> 1280x720：
    // linesize 仍是 1920、只分配 1413248 字节，而实际需要 2764800），
    // 随后 sws_scale 按 linesize 步长写入 1280 宽的数据 -> 行间重叠并越界写约 1.3MB。
    // 表现即"教师端切分辨率后学生端花屏"，且伴随堆破坏可能崩溃。
    av_frame_unref(m_rgbFrame);

    // 为RGB帧分配缓冲区（unref 已清空这些字段，需重新设置）
    m_rgbFrame->width = width;
    m_rgbFrame->height = height;
    m_rgbFrame->format = AV_PIX_FMT_RGB24;

    int ret = av_frame_get_buffer(m_rgbFrame, 32);
    if (ret < 0) {
        qCritical() << "无法分配RGB帧缓冲区";
        return false;
    }

    // 创建SWS上下文（YUV420P -> RGB24）
    m_swsContext = sws_getContext(width, height, AV_PIX_FMT_YUV420P,
                                   width, height, AV_PIX_FMT_RGB24,
                                   SWS_BILINEAR, nullptr, nullptr, nullptr);
    if (!m_swsContext) {
        qCritical() << "无法创建SWS上下文";
        return false;
    }

    return true;
}

// ==================== 解码一帧 ====================

QImage VideoDecoder::decode(const QByteArray &h264Data)
{
    QImage result;

    if (!m_initialized || !m_codecContext) {
        qWarning() << "解码器未初始化";
        return result;
    }

    if (h264Data.isEmpty()) {
        return result;
    }

    // 填充解码包数据
    m_packet->data = reinterpret_cast<uint8_t*>(const_cast<char*>(h264Data.constData()));
    m_packet->size = h264Data.size();

    // 发送数据包到解码器
    int ret = avcodec_send_packet(m_codecContext, m_packet);
    if (ret < 0) {
        char errBuf[AV_ERROR_MAX_STRING_SIZE] = {0};
        av_strerror(ret, errBuf, sizeof(errBuf));
        qWarning() << "发送数据包到解码器失败:" << errBuf;
        return result;
    }

    // 接收解码后的帧
    ret = avcodec_receive_frame(m_codecContext, m_frame);

    if (ret == AVERROR(EAGAIN) || ret == AVERROR_EOF) {
        // 需要更多数据，或解码结束
        return result;
    } else if (ret < 0) {
        char errBuf[AV_ERROR_MAX_STRING_SIZE] = {0};
        av_strerror(ret, errBuf, sizeof(errBuf));
        qWarning() << "接收解码帧失败:" << errBuf;
        return result;
    }

    // 检查帧是否有效
    if (m_frame->width <= 0 || m_frame->height <= 0) {
        qWarning() << "解码帧尺寸无效:" << m_frame->width << "x" << m_frame->height;
        return result;
    }

    // 确保SWS上下文可用
    if (!ensureSwsContext(m_frame->width, m_frame->height)) {
        return result;
    }

    // 确保RGB帧可写
    ret = av_frame_make_writable(m_rgbFrame);
    if (ret < 0) {
        qWarning() << "无法使RGB帧可写";
        return result;
    }

    // 转换YUV到RGB
    sws_scale(m_swsContext,
              m_frame->data, m_frame->linesize, 0, m_frame->height,
              m_rgbFrame->data, m_rgbFrame->linesize);

    // 将AVFrame转换为QImage
    result = avFrameToQImage(m_rgbFrame);

    // 发射解码完成信号
    if (!result.isNull()) {
        emit frameDecoded(result);
    }

    return result;
}

// ==================== AVFrame转QImage ====================

QImage VideoDecoder::avFrameToQImage(AVFrame *frame)
{
    if (!frame || frame->width <= 0 || frame->height <= 0) {
        return QImage();
    }

    // 创建QImage（深拷贝，避免生命周期问题）
    QImage image(frame->width, frame->height, QImage::Format_RGB888);

    // 逐行复制像素数据（处理对齐问题）
    for (int y = 0; y < frame->height; y++) {
        const uint8_t *srcLine = frame->data[0] + y * frame->linesize[0];
        uint8_t *destLine = image.scanLine(y);
        memcpy(destLine, srcLine, static_cast<size_t>(frame->width * 3));
    }

    return image;
}

// ==================== 释放资源 ====================

void VideoDecoder::release()
{
    // 释放SWS上下文
    if (m_swsContext) {
        sws_freeContext(m_swsContext);
        m_swsContext = nullptr;
    }

    // 释放解码帧
    if (m_frame) {
        av_frame_free(&m_frame);
        m_frame = nullptr;
    }

    // 释放RGB帧
    if (m_rgbFrame) {
        av_frame_free(&m_rgbFrame);
        m_rgbFrame = nullptr;
    }

    // 释放解码包
    if (m_packet) {
        av_packet_free(&m_packet);
        m_packet = nullptr;
    }

    // 释放解码器上下文
    if (m_codecContext) {
        avcodec_free_context(&m_codecContext);
        m_codecContext = nullptr;
    }

    m_width = 0;
    m_height = 0;
    m_initialized = false;

    qDebug() << "H.264解码器资源已释放";
}

