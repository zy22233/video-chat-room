/**
 * @file    ScreenCapturer.cpp
 * @brief   屏幕采集模块实现 - 定时截图与缩放
 * @author  heqingde (911683831@qq.com)
 * @date    2025-07-19
 */
#include "ScreenCapturer.h"
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
#include <QGuiApplication>
#else
#include <QApplication>
#include <QDesktopWidget>
#endif
#include <QDebug>
#include <QPixmap>

ScreenCapturer::ScreenCapturer(QObject *parent)
    : QObject(parent)
    , m_timer(new QTimer(this))
    , m_targetSize(DEFAULT_WIDTH, DEFAULT_HEIGHT)
    , m_fps(DEFAULT_FPS)
    , m_capturing(false)
{
    connect(m_timer, &QTimer::timeout, this, &ScreenCapturer::onCaptureTimer);
}

ScreenCapturer::~ScreenCapturer()
{
    stopCapture();
}

void ScreenCapturer::startCapture()
{
    if (m_capturing) {
        qDebug() << "屏幕采集已在进行中";
        return;
    }
    m_capturing = true;
    int interval = 1000 / m_fps;
    m_timer->start(interval);
    qDebug() << "屏幕采集已开始 - 分辨率:" << m_targetSize
             << "帧率:" << m_fps << "fps";
}

void ScreenCapturer::stopCapture()
{
    if (!m_capturing) return;
    m_timer->stop();
    m_capturing = false;
    qDebug() << "屏幕采集已停止";
}

void ScreenCapturer::setTargetResolution(int width, int height)
{
    if (width <= 0 || height <= 0) {
        qWarning() << "无效的分辨率:" << width << "x" << height;
        return;
    }
    m_targetSize = QSize(width, height);
    qDebug() << "屏幕采集目标分辨率已设置为:" << m_targetSize;
}

void ScreenCapturer::setFrameRate(int fps)
{
    if (fps <= 0) {
        qWarning() << "无效的帧率:" << fps;
        return;
    }
    m_fps = fps;
    if (m_capturing) {
        int interval = 1000 / m_fps;
        m_timer->setInterval(interval);
    }
}

QImage ScreenCapturer::captureScreen()
{
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    QScreen *screen = QGuiApplication::primaryScreen();
    if (!screen) {
        qWarning() << "无法获取主屏幕";
        return QImage();
    }
    QPixmap pixmap = screen->grabWindow(0);
#else
    QScreen *screen = QApplication::primaryScreen();
    if (!screen) {
        qWarning() << "无法获取主屏幕";
        return QImage();
    }
    WId desktopWinId = QApplication::desktop()->winId();
    QPixmap pixmap = screen->grabWindow(desktopWinId);
#endif

    if (pixmap.isNull()) {
        qWarning() << "屏幕截图失败";
        return QImage();
    }

    QImage scaledImage = pixmap.toImage().scaled(
        m_targetSize, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    return scaledImage;
}

void ScreenCapturer::onCaptureTimer()
{
    QImage image = captureScreen();
    if (!image.isNull()) {
        emit screenCaptured(image);
    }
}

