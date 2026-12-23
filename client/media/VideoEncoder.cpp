/**
 * @file    VideoEncoder.cpp
 * @brief   H.264视频编码模块实现 - FFmpeg RGB转YUV420P编码
 * @author  heqingde (911683831@qq.com)
 * @date    2025-07-19
 */
#include "VideoEncoder.h"

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavutil/imgutils.h>
#include <libavutil/opt.h>
#include <libswscale/swscale.h>
}

#include <QDebug>

// ==================== 构造/析构 ====================

VideoEncoder::VideoEncoder(QObject *parent)
    : QObject(parent)
    , m_codecContext(nullptr)
    , m_swsContext(nullptr)
    , m_yuvFrame(nullptr)
    , m_packet(nullptr)
    , m_width(0)
    , m_height(0)
    , m_fps(25)
    , m_bitrate(500000)
    , m_initialized(false)
    , m_pts(0)
{
}

VideoEncoder::~VideoEncoder()
{
    release();
}

// ==================== 初始化 ====================

bool VideoEncoder::init(int width, int height, int fps, int bitrate, bool screenMode)
{
    // 释放已有资源
    release();

    m_width = width;
    m_height = height;
    m_fps = fps;
    m_bitrate = bitrate;
    m_screenMode = screenMode;
    m_pts = 0;

    // 分配编码包
    m_packet = av_packet_alloc();
    if (!m_packet) {
        qCritical() << "无法分配AVPacket";
        return false;
    }

    // 查找并打开编码器
    if (!openCodec()) {
        qCritical() << "无法打开H.264编码器";
        release();
        return false;
    }

    // 分配YUV帧
    m_yuvFrame = av_frame_alloc();
    if (!m_yuvFrame) {
        qCritical() << "无法分配AVFrame";
        release();
        return false;
    }

    m_yuvFrame->format = m_codecContext->pix_fmt;
    m_yuvFrame->width = m_width;
    m_yuvFrame->height = m_height;

    if (av_frame_get_buffer(m_yuvFrame, 32) < 0) {
        qCritical() << "无法分配帧缓冲区";
        release();
        return false;
    }

    // 初始化像素格式转换上下文（RGB32 -> YUV420P）
    // 这里先用nullptr，在每次编码时根据实际输入图像格式创建
    m_swsContext = nullptr;

    m_initialized = true;
    qDebug() << "H.264编码器初始化成功:" << m_width << "x" << m_height
             << "fps:" << m_fps << "bitrate:" << m_bitrate;
    return true;
}

// ==================== 打开编码器 ====================

bool VideoEncoder::openCodec()
{
    // 编码器名称候选列表
    const char *codecNames[] = {"libx264", "openh264", "h264", "libx264rgb", nullptr};

    const AVCodec *codec = nullptr;

    // 遍历候选编码器
    for (int i = 0; codecNames[i] != nullptr; i++) {
        codec = avcodec_find_encoder_by_name(codecNames[i]);
        if (codec) {
            qDebug() << "找到H.264编码器:" << codecNames[i];
            break;
        }
    }

    // 如果按名称查找都失败，尝试按ID查找
    if (!codec) {
        codec = avcodec_find_encoder(AV_CODEC_ID_H264);
        if (codec) {
            qDebug() << "通过ID找到H.264编码器:" << codec->name;
        }
    }

    if (!codec) {
        qCritical() << "未找到可用的H.264编码器";
        return false;
    }

    // 分配编码器上下文
    m_codecContext = avcodec_alloc_context3(codec);
    if (!m_codecContext) {
        qCritical() << "无法分配编码器上下文";
        return false;
    }

    // 设置编码参数
    m_codecContext->bit_rate = m_bitrate;
    m_codecContext->width = m_width;
    m_codecContext->height = m_height;
    m_codecContext->time_base = AVRational{1, m_fps};
    m_codecContext->framerate = AVRational{m_fps, 1};
    m_codecContext->pix_fmt = AV_PIX_FMT_YUV420P;     // 像素格式

    if (m_screenMode) {
        // 屏幕共享模式：GOP=1秒，丢包后快速恢复
        m_codecContext->gop_size = m_fps;            // I帧间隔（1秒）
        m_codecContext->max_b_frames = 0;              // 禁用B帧减少延迟
    } else {
        // 摄像头模式：GOP=1秒
        m_codecContext->gop_size = m_fps;            // I帧间隔（1秒）
        m_codecContext->max_b_frames = 0;              // 禁用B帧
    }

    // 设置预设（仅对libx264有效）
    if (strcmp(codec->name, "libx264") == 0 || strcmp(codec->name, "libx264rgb") == 0) {
        if (m_screenMode) {
            // 屏幕共享：zerolatency是实时通信刚需，用高码率+低CRF保证质量
            av_opt_set(m_codecContext->priv_data, "preset", "ultrafast", 0);
            av_opt_set(m_codecContext->priv_data, "tune", "zerolatency", 0);
            av_opt_set_int(m_codecContext->priv_data, "crf", 18, 0);
        } else {
            // 摄像头模式按分辨率选编码档：preset=medium 在 1080p 已经很吃紧，
            // 2560x1440 上直接压不住（编码一帧几百毫秒，送进来的帧全堆在队列里，
            // 表现为界面卡死、画面不动）。实时通话本来就不该用 medium。
            const bool bigFrame = (m_width >= 1920 || m_height >= 1080);
            av_opt_set(m_codecContext->priv_data, "preset",
                       bigFrame ? "ultrafast" : "veryfast", 0);
            av_opt_set(m_codecContext->priv_data, "tune", "zerolatency", 0);
        }
        // 每个IDR帧前重复发送SPS/PPS，避免丢包后解码器无法恢复
        av_opt_set_int(m_codecContext->priv_data, "repeat-headers", 1, 0);
    }

    // 对于openh264，设置使用场景类型
    if (strcmp(codec->name, "openh264") == 0) {
        if (m_screenMode) {
            av_opt_set(m_codecContext->priv_data, "usage_type", "screen", 0);
        } else {
            av_opt_set(m_codecContext->priv_data, "usage_type", "camera", 0);
        }
    }

    // 打开编码器
    int ret = avcodec_open2(m_codecContext, codec, nullptr);
    if (ret < 0) {
        char errBuf[AV_ERROR_MAX_STRING_SIZE] = {0};
        av_strerror(ret, errBuf, sizeof(errBuf));
        qCritical() << "无法打开编码器:" << errBuf;
        avcodec_free_context(&m_codecContext);
        return false;
    }

    qDebug() << "编码器已打开:" << codec->name
             << "pix_fmt:" << av_get_pix_fmt_name(m_codecContext->pix_fmt);
    return true;
}

// ==================== 编码一帧 ====================

QByteArray VideoEncoder::encode(const QImage &image)
{
    QByteArray result;

    if (!m_initialized || !m_codecContext) {
        qWarning() << "编码器未初始化";
        return result;
    }

    // 检查图像有效性，如果尺寸不匹配则自动缩放
    if (image.isNull()) {
        qWarning() << "输入图像无效";
        return result;
    }

    // 将QImage转换为RGB24格式，尺寸不匹配时自动缩放到编码器尺寸
    QImage rgbImage;
    if (image.width() != m_width || image.height() != m_height) {
        rgbImage = image.convertToFormat(QImage::Format_RGB888)
                        .scaled(m_width, m_height, Qt::IgnoreAspectRatio,
                                Qt::SmoothTransformation);
    } else {
        rgbImage = image.convertToFormat(QImage::Format_RGB888);
    }

    // 创建或更新SWS上下文（RGB888 -> YUV420P）
    m_swsContext = sws_getCachedContext(m_swsContext,
                                         m_width, m_height, AV_PIX_FMT_RGB24,
                                         m_width, m_height, AV_PIX_FMT_YUV420P,
                                         SWS_BILINEAR, nullptr, nullptr, nullptr);

    if (!m_swsContext) {
        qCritical() << "无法创建SWS上下文";
        return result;
    }

    // 将RGB图像数据填充到YUV帧中
    const uint8_t *srcData[1] = { rgbImage.constBits() };
    int srcStride[1] = { static_cast<int>(rgbImage.bytesPerLine()) };

    // 确保YUV帧可写
    int ret = av_frame_make_writable(m_yuvFrame);
    if (ret < 0) {
        qWarning() << "无法使YUV帧可写";
        return result;
    }

    // 执行像素格式转换
    sws_scale(m_swsContext,
              srcData, srcStride, 0, m_height,
              m_yuvFrame->data, m_yuvFrame->linesize);

    // 设置帧的PTS
    m_yuvFrame->pts = m_pts++;

    // 发送帧到编码器
    ret = avcodec_send_frame(m_codecContext, m_yuvFrame);
    if (ret < 0) {
        char errBuf[AV_ERROR_MAX_STRING_SIZE] = {0};
        av_strerror(ret, errBuf, sizeof(errBuf));
        qWarning() << "发送帧到编码器失败:" << errBuf;
        return result;
    }

    // 接收编码后的数据包
    bool isKeyFrame = false;
    while (ret >= 0) {
        ret = avcodec_receive_packet(m_codecContext, m_packet);

        if (ret == AVERROR(EAGAIN) || ret == AVERROR_EOF) {
            break;
        } else if (ret < 0) {
            char errBuf[AV_ERROR_MAX_STRING_SIZE] = {0};
            av_strerror(ret, errBuf, sizeof(errBuf));
            qWarning() << "接收编码包失败:" << errBuf;
            break;
        }

        // 检查是否是关键帧
        if (m_packet->flags & AV_PKT_FLAG_KEY) {
            isKeyFrame = true;
        }

        // 将编码数据追加到结果中
        result.append(reinterpret_cast<const char*>(m_packet->data),
                      m_packet->size);

        // 释放包的引用，准备接收下一个
        av_packet_unref(m_packet);
    }

    // 关键帧处理：缓存SPS/PPS，并在关键帧前重发
    if (isKeyFrame && !result.isEmpty()) {
        // 检查编码后的数据是否包含SPS (NAL type 7) 和 PPS (NAL type 8)
        bool hasSps = false, hasPps = false;
        for (int i = 0; i < result.size() - 4; i++) {
            if ((quint8)result[i] == 0x00 && (quint8)result[i+1] == 0x00) {
                int nalOffset = -1;
                if ((quint8)result[i+2] == 0x01) nalOffset = i + 3;
                else if (i + 3 < result.size() && (quint8)result[i+2] == 0x00 && (quint8)result[i+3] == 0x01) nalOffset = i + 4;
                if (nalOffset > 0 && nalOffset < result.size()) {
                    quint8 nalType = (quint8)result[nalOffset] & 0x1F;
                    if (nalType == 7) hasSps = true;
                    if (nalType == 8) hasPps = true;
                }
            }
        }

        if (hasSps && hasPps) {
            // 关键帧包含SPS/PPS，缓存它
            m_spsPps = result;
        } else if (!m_spsPps.isEmpty()) {
            // 关键帧不包含SPS/PPS，在前面添加缓存的SPS/PPS
            result = m_spsPps + result;
        }
    }

    // 发射编码完成信号
    if (!result.isEmpty()) {
        emit frameEncoded(result, m_yuvFrame->pts);
    }

    return result;
}

// ==================== 释放资源 ====================

void VideoEncoder::release()
{
    // 如果编码器还在运行，刷新编码器
    if (m_codecContext && m_initialized) {
        // 发送空帧刷新编码器缓冲
        avcodec_send_frame(m_codecContext, nullptr);

        if (m_packet) {
            // 读取所有剩余的编码包
            while (avcodec_receive_packet(m_codecContext, m_packet) == 0) {
                av_packet_unref(m_packet);
            }
        }
    }

    // 释放SWS上下文
    if (m_swsContext) {
        sws_freeContext(m_swsContext);
        m_swsContext = nullptr;
    }

    // 释放YUV帧
    if (m_yuvFrame) {
        av_frame_free(&m_yuvFrame);
        m_yuvFrame = nullptr;
    }

    // 释放编码包
    if (m_packet) {
        av_packet_free(&m_packet);
        m_packet = nullptr;
    }

    // 释放编码器上下文
    if (m_codecContext) {
        avcodec_free_context(&m_codecContext);
        m_codecContext = nullptr;
    }

    m_initialized = false;
    m_pts = 0;
    m_spsPps.clear();

    qDebug() << "H.264编码器资源已释放";
}

