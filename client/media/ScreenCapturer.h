/**
 * @file    ScreenCapturer.h
 * @brief   屏幕采集模块 - QScreen截图降采样
 * @author  heqingde (911683831@qq.com)
 * @date    2025-07-19
 */
#pragma once

#include <QObject>
#include <QImage>
#include <QTimer>
#include <QScreen>
#include <QSize>

/**
 * 屏幕采集模块
 *
 * 使用QScreen::grabWindow采集整个桌面的屏幕截图，
 * 降采样到指定分辨率（默认1280x720），
 * 以指定帧率（默认10fps）通过定时器触发截图。
 */

class ScreenCapturer : public QObject {
    Q_OBJECT

public:
    explicit ScreenCapturer(QObject *parent = nullptr);
    ~ScreenCapturer();

    /**
     * 开始屏幕采集
     * 以指定帧率定时采集屏幕截图
     */
    void startCapture();

    /**
     * 停止屏幕采集
     */
    void stopCapture();

    /**
     * 是否正在采集
     */
    bool isCapturing() const { return m_capturing; }

    /**
     * 设置目标分辨率
     * @param width 目标宽度
     * @param height 目标高度
     */
    void setTargetResolution(int width, int height);

    /**
     * 设置采集帧率
     * @param fps 帧率
     */
    void setFrameRate(int fps);

    /**
     * 获取当前目标分辨率
     */
    QSize getTargetResolution() const { return m_targetSize; }

signals:
    /**
     * 屏幕截图信号
     * @param image 采集到的屏幕图像（已降采样）
     */
    void screenCaptured(const QImage &image);

private slots:
    /**
     * 定时器触发采集槽函数
     */
    void onCaptureTimer();

private:
    /**
     * 执行一次屏幕截图
     * @return 截取的屏幕图像
     */
    QImage captureScreen();

    // ==================== 成员变量 ====================

    QTimer *m_timer;                 // 采集定时器
    QSize m_targetSize;              // 目标分辨率
    int m_fps;                       // 采集帧率
    bool m_capturing;                // 是否正在采集

    static const int DEFAULT_FPS = 10;               // 默认帧率
    static const int DEFAULT_WIDTH = 1280;           // 默认宽度
    static const int DEFAULT_HEIGHT = 720;           // 默认高度
};

