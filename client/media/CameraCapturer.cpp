/**
 * @file    CameraCapturer.cpp
 * @brief   摄像头采集模块实现 - Qt6 Multimedia摄像头采集
 * @author  heqingde (911683831@qq.com)
 * @date    2025-07-19
 */
#include "CameraCapturer.h"

#include <QMediaDevices>
#include <QDateTime>

CameraCapturer::CameraCapturer(QObject *parent)
    : QObject(parent)
    , m_camera(nullptr)
    , m_session(new QMediaCaptureSession(this))
    , m_videoSink(new QVideoSink(this))
    , m_targetSize(DEFAULT_WIDTH, DEFAULT_HEIGHT)
    , m_maxFps(DEFAULT_FPS)
    , m_capturing(false)
    , m_lastFrameTime(0)
    , m_frameBudget(0)
{
    // 将视频帧接收器连接到会话
    m_session->setVideoSink(m_videoSink);

    // 连接视频帧信号
    connect(m_videoSink, &QVideoSink::videoFrameChanged,
            this, &CameraCapturer::onVideoFrame);
}

CameraCapturer::~CameraCapturer()
{
    stopCapture();
}

void CameraCapturer::setDeviceId(const QString &deviceId)
{
    m_deviceId = deviceId;
    qDebug() << "CameraCapturer: 选定摄像头 id=" << deviceId;
}

QList<QCameraDevice> CameraCapturer::availableCameras() const
{
    return QMediaDevices::videoInputs();
}

void CameraCapturer::setTargetResolution(int width, int height)
{
    if (width <= 0 || height <= 0) {
        qWarning() << "CameraCapturer: 无效的分辨率:" << width << "x" << height;
        return;
    }
    m_targetSize = QSize(width, height);
    qDebug() << "CameraCapturer: 目标分辨率已设置为:" << m_targetSize;
}

void CameraCapturer::setMaxFrameRate(int fps)
{
    if (fps <= 0) {
        qWarning() << "CameraCapturer: 无效的帧率:" << fps;
        return;
    }
    m_maxFps = fps;
    qDebug() << "CameraCapturer: 最大帧率已设置为:" << m_maxFps << "fps";
}

bool CameraCapturer::startCapture(QCameraDevice *cameraDevice)
{
    if (m_capturing) {
        qDebug() << "CameraCapturer: 摄像头已在采集中";
        return true;
    }

    // 获取摄像头设备：优先用用户选定的那一个，设备不在了再退回默认
    QCameraDevice chosen;
    if (!cameraDevice) {
        QList<QCameraDevice> cameras = QMediaDevices::videoInputs();
        if (cameras.isEmpty()) {
            qWarning() << "CameraCapturer: 未找到可用的摄像头设备";
            emit errorOccurred("未找到可用的摄像头设备");
            return false;
        }
        chosen = cameras.first();
        if (!m_deviceId.isEmpty()) {
            for (const auto &dev : cameras) {
                if (dev.id() == m_deviceId) { chosen = dev; break; }
            }
        }
        cameraDevice = &chosen;
        qDebug() << "CameraCapturer: 使用摄像头:" << cameraDevice->description();
    }

    // 释放上一次的摄像头对象。
    // 原来每次都 new 一个挂到 this 下，切换画质档位时反复 start/stop 会持续累积。
    if (m_camera) {
        m_session->setCamera(nullptr);   // 先解绑，避免会话持有悬空指针
        m_camera->stop();
        m_camera->deleteLater();
        m_camera = nullptr;
    }

    // 创建摄像头对象
    m_camera = new QCamera(*cameraDevice, this);

    // 查找最匹配目标分辨率的摄像头格式
    applyBestFormat(cameraDevice);

    // 连接错误信号
    connect(m_camera, &QCamera::errorOccurred,
            this, [this](QCamera::Error err, const QString &msg) {
        Q_UNUSED(err);
        qCritical() << "CameraCapturer: 摄像头错误:" << msg;
        emit errorOccurred(msg);
    });

    // 设置摄像头到会话
    m_session->setCamera(m_camera);

    // 启动摄像头
    m_camera->start();
    m_capturing = true;
    m_lastFrameTime = 0;
    m_frameBudget = 0;

    qDebug() << "CameraCapturer: 摄像头采集已启动 - 目标分辨率:"
             << m_targetSize << "最大帧率:" << m_maxFps << "fps";
    emit captureStateChanged(true);

    return true;
}

bool CameraCapturer::applyBestFormat(QCameraDevice *device)
{
    if (!m_camera || !device) return false;

    QCameraFormat bestFormat;
    int bestScore = -1;
    bool foundFormat = false;

    QList<QCameraFormat> formats = device->videoFormats();
    for (const auto &fmt : formats) {
        QSize res = fmt.resolution();
        int score = 0;

        // 优先匹配分辨率
        if (res.width() == m_targetSize.width() && res.height() == m_targetSize.height()) {
            score += 1000;
        } else {
            // 分辨率越接近越好，但不超过目标太多
            int wDiff = qAbs(res.width() - m_targetSize.width());
            int hDiff = qAbs(res.height() - m_targetSize.height());
            score -= (wDiff + hDiff);
        }

        // 帧率匹配：用格式支持的最高帧率判断能否达到目标帧率。
        // 用 minFrameRate() 时，多数摄像头的最低值是 1~15fps，
        // 永远达不到 m_maxFps，导致"帧率匹配 +100"这一项形同虚设。
        float fps = fmt.maxFrameRate();
        if (fps >= m_maxFps) {
            score += 100;
        } else {
            score -= qAbs((int)(fps - m_maxFps)) * 10;
        }

        // 优先选择YUV格式（性能更好）
        if (fmt.pixelFormat() == QVideoFrameFormat::Format_YUV420P ||
            fmt.pixelFormat() == QVideoFrameFormat::Format_NV12 ||
            fmt.pixelFormat() == QVideoFrameFormat::Format_YUYV) {
            score += 50;
        }

        if (score > bestScore) {
            bestScore = score;
            bestFormat = fmt;
            foundFormat = true;
        }
    }

    if (foundFormat) {
        m_camera->setCameraFormat(bestFormat);
        qDebug() << "CameraCapturer: 选择摄像头格式:"
                 << bestFormat.resolution()
                 << "fps:" << bestFormat.minFrameRate() << "-" << bestFormat.maxFrameRate()
                 << "pixelFormat:" << (int)bestFormat.pixelFormat();
    }
    return foundFormat;
}

bool CameraCapturer::restartCapture()
{
    if (!m_capturing || !m_camera) {
        return startCapture();
    }

    qDebug() << "CameraCapturer: 按新目标重新协商格式 -"
             << m_targetSize << "最大" << m_maxFps << "fps";

    // 先停止采集：驱动只在停止状态下接受新的 QCameraFormat。
    // 这里不重建 QCamera 对象，避免反复开关设备造成的占用抖动。
    m_camera->stop();

    QCameraDevice device = m_camera->cameraDevice();
    const bool ok = applyBestFormat(&device);

    m_camera->start();
    m_capturing = true;
    m_lastFrameTime = 0;
    m_frameBudget = 0;
    emit captureStateChanged(true);

    return ok;
}

void CameraCapturer::stopCapture()
{
    if (!m_capturing || !m_camera) return;

    m_camera->stop();
    m_capturing = false;

    qDebug() << "CameraCapturer: 摄像头采集已停止";
    emit captureStateChanged(false);
}

void CameraCapturer::onVideoFrame(const QVideoFrame &frame)
{
    if (!m_capturing) return;

    // 帧率限制：用"累计预算"而不是固定阈值。
    // 原写法判断 (now - last) < 1000/fps，30fps 时阈值是 33ms，
    // 而摄像头的真实帧间隔约 33.3ms，调度抖动到 32ms 时这一帧就被丢掉，
    // 结果选 30fps 实测只有 18~20fps 且不稳定。
    // 改成把每帧的真实间隔攒进预算，够一帧才放行并扣掉一帧的量。
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    const qint64 interval = 1000 / qMax(1, m_maxFps);
    if (m_lastFrameTime > 0) {
        m_frameBudget += now - m_lastFrameTime;
        if (m_frameBudget < interval) {
            m_lastFrameTime = now;
            return;                       // 还没攒够一帧的时间，丢弃
        }
        m_frameBudget -= interval;
        // 长时间停顿（切档、设备唤醒）后不要突发补帧
        if (m_frameBudget > interval * 3) {
            m_frameBudget = interval;
        }
    }
    m_lastFrameTime = now;

    // 转换QVideoFrame为QImage
    QImage img = frame.toImage();
    if (img.isNull()) {
        qWarning() << "CameraCapturer: 视频帧转换为QImage失败";
        return;
    }

    // 如果需要缩放到目标分辨率
    if (img.width() != m_targetSize.width() || img.height() != m_targetSize.height()) {
        img = img.scaled(m_targetSize, Qt::KeepAspectRatio, Qt::FastTransformation);
    }

    // 确保格式为RGB888（编码器需要的格式）
    if (img.format() != QImage::Format_RGB888) {
        img = img.convertToFormat(QImage::Format_RGB888);
    }

    emit frameCaptured(img);
}

