/**
 * @file    AudioPlayer.h
 * @brief   音频播放模块 - Qt5/Qt6双版本兼容
 * @author  heqingde (911683831@qq.com)
 * @date    2025-07-19
 */
#pragma once

#include <QObject>
#include <QByteArray>
#include <QAudioFormat>
#include <QMutex>

#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
#include <QAudioSink>
#include <QAudioDevice>
#include <QMediaDevices>
#else
#include <QAudioOutput>
#include <QAudioDeviceInfo>
#endif

/**
 * 自定义 QIODevice，用于向 QAudioSink/QAudioOutput 推送音频数据
 * 解决 QBuffer 在流式场景下 seek/position 管理问题
 */
class AudioStreamDevice : public QIODevice {
    Q_OBJECT
public:
    explicit AudioStreamDevice(QObject *parent = nullptr) : QIODevice(parent) {
        setOpenMode(ReadOnly);
    }

    qint64 readData(char *data, qint64 maxlen) override {
        QMutexLocker locker(&m_mutex);
        qint64 bytesToRead = qMin(maxlen, (qint64)m_ringBuffer.size());
        if (bytesToRead <= 0) return 0;
        memcpy(data, m_ringBuffer.constData(), bytesToRead);
        m_ringBuffer.remove(0, bytesToRead);
        return bytesToRead;
    }

    qint64 writeData(const char *, qint64) override { return 0; } // 只读设备

    void pushData(const QByteArray &data) {
        QMutexLocker locker(&m_mutex);
        m_ringBuffer.append(data);
        // 限制缓冲区大小（最多缓存 1 秒 = 44100*2 = 88200 bytes）
        if (m_ringBuffer.size() > 88200) {
            m_ringBuffer.remove(0, m_ringBuffer.size() - 44100);
        }
    }

    qint64 bytesAvailable() const override {
        return m_ringBuffer.size();
    }

    void clear() {
        QMutexLocker locker(&m_mutex);
        m_ringBuffer.clear();
    }

private:
    QByteArray m_ringBuffer;
    mutable QMutex m_mutex;
};

class AudioPlayer : public QObject {
    Q_OBJECT

public:
    explicit AudioPlayer(QObject *parent = nullptr);
    ~AudioPlayer();

    bool init();
    void playAudio(const QByteArray &pcmData);
    void setVolume(float volume);
    void setMuted(bool muted);
    float volume() const { return m_volume; }
    bool isMuted() const { return m_muted; }

private slots:
    void onStateChanged(QAudio::State state);

private:
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    QAudioSink *m_audioSink = nullptr;
    QAudioDevice m_outputDevice;
#else
    QAudioOutput *m_audioOutput = nullptr;
    QAudioDeviceInfo m_outputDevice;
#endif
    QAudioFormat m_format;
    AudioStreamDevice *m_streamDevice = nullptr;
    QMutex m_mutex;
    float m_volume = 1.0f;
    bool m_muted = false;

    static const int SAMPLE_RATE = 44100;
    static const int CHANNEL_COUNT = 1;
    static const int SAMPLE_SIZE = 16;
};
