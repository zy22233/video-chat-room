/**
 * @file    CameraCapturer.h
 * @brief   摄像头采集模块 - 基于Qt Multimedia的摄像头视频采集
 * @author  heqingde (911683831@qq.com)
 * @date    2025-07-19
 */
#pragma once

#include <QObject>
#include <QImage>
#include <QSize>
#include <QCamera>
#include <QMediaCaptureSession>
#include <QVideoSink>
#include <QVideoFrame>
#include <QDebug>

#if QT_VERSION >= QT_VERSION_CHECK(6, 5, 0)
#include <QMediaDevices>
#endif

/**
 * 摄像头采集模块
 *
 * 使用Qt Multimedia的QCamera进行摄像头视频采集。
 * 通过QVideoSink接收视频帧，转换为QImage后通过信号发出。
 * 支持设置目标分辨率和帧率限制。
 */
class CameraCapturer : public QObject {
    Q_OBJECT

public:
    explicit CameraCapturer(QObject *parent = nullptr);
    ~CameraCapturer();

    /**
     * 开始摄像头采集
     * @param cameraDevice 指定摄像头设备，为nullptr时使用默认摄像头
     * @return 成功返回true
     */
    bool startCapture(QCameraDevice *cameraDevice = nullptr);

    /**
     * 停止摄像头采集
     */
    void stopCapture();

    /**
     * 按当前目标分辨率/帧率重新协商摄像头格式并重启采集。
     * 切换画质档位时使用：摄像头格式只能在停止状态下重新设置，
     * 且必须重建 QCamera 对象才能让驱动真正切到新格式。
     * @return 成功返回true；未在采集时退化为 startCapture()
     */
    bool restartCapture();

    /**
     * 是否正在采集
     */
    bool isCapturing() const { return m_capturing; }

    /**
     * 获取可用的摄像头设备列表
     */
    QList<QCameraDevice> availableCameras() const;

    /**
     * 指定要使用的摄像头（按 QCameraDevice::id 匹配，设备拔掉时自动退回默认）
     * 必须在 startCapture() 之前设置；已经在采集的话由调用方先 stop 再 start。
     */
    void setDeviceId(const QString &deviceId);
    QString deviceId() const { return m_deviceId; }

    /**
     * 设置目标分辨率
     * 摄像头会尝试匹配最接近的分辨率
     */
    void setTargetResolution(int width, int height);

    /**
     * 设置最大帧率
     * 超过此帧率的帧将被丢弃
     */
    void setMaxFrameRate(int fps);

    /**
     * 获取当前目标分辨率
     */
    QSize getTargetResolution() const { return m_targetSize; }

signals:
    /**
     * 摄像头帧采集信号
     * @param image 采集到的摄像头图像（RGB格式）
     */
    void frameCaptured(const QImage &image);

    /**
     * 摄像头错误信号
     * @param errorMsg 错误描述
     */
    void errorOccurred(const QString &errorMsg);

    /**
     * 摄像头状态变化信号
     * @param active 是否活跃
     */
    void captureStateChanged(bool active);

private slots:
    /**
     * 视频帧到达槽函数
     */
    void onVideoFrame(const QVideoFrame &frame);

private:
    /**
     * 在给定设备的格式列表中挑选最匹配 m_targetSize / m_maxFps 的格式
     */
    bool applyBestFormat(QCameraDevice *device);

    QCamera *m_camera;                 // 摄像头对象
    QMediaCaptureSession *m_session;   // 媒体会话
    QVideoSink *m_videoSink;           // 视频帧接收器

    QString m_deviceId;                // 选定的摄像头设备 id（空 = 系统默认）
    QSize m_targetSize;                // 目标分辨率
    int m_maxFps;                      // 最大帧率
    bool m_capturing;                  // 是否正在采集
    qint64 m_lastFrameTime;            // 上一帧时间戳（用于帧率限制）
    qint64 m_frameBudget;              // 限流累计预算（毫秒），见 onVideoFrame

    static const int DEFAULT_WIDTH = 640;
    static const int DEFAULT_HEIGHT = 480;
    static const int DEFAULT_FPS = 15;
};

