/**
 * @file    AudioRecorder.h
 * @brief   音频采集模块 - Qt5/Qt6双版本兼容
 * @author  heqingde (911683831@qq.com)
 * @date    2025-07-19
 */
#pragma once

#include <QObject>
#include <QByteArray>
#include <QAudioFormat>
#include <QIODevice>

#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
#include <QAudioSource>
#include <QAudioDevice>
#include <QMediaDevices>
#else
#include <QAudioInput>
#include <QAudioDeviceInfo>
#endif

/**
 * 自定义IO设备，用于接收音频数据
 */
class AudioRecorderIODevice : public QIODevice {
    Q_OBJECT
public:
    explicit AudioRecorderIODevice(QObject *parent = nullptr) : QIODevice(parent) {}

    bool open(OpenMode mode) override {
        return QIODevice::open(mode);
    }

    qint64 readData(char *data, qint64 maxSize) override {
        Q_UNUSED(data)
        Q_UNUSED(maxSize)
        return 0;
    }

    qint64 writeData(const char *data, qint64 maxSize) override {
        if (maxSize > 0) {
            emit audioDataCaptured(QByteArray(data, static_cast<int>(maxSize)));
        }
        return maxSize;
    }

signals:
    void audioDataCaptured(const QByteArray &data);
};

/**
 * 音频采集器
 * 基于Qt5 QAudioInput / Qt6 QAudioSource 实现麦克风音频采集
 */
class AudioRecorder : public QObject {
    Q_OBJECT

public:
    explicit AudioRecorder(QObject *parent = nullptr);
    ~AudioRecorder();

    bool init();
    void startRecording();
    void stopRecording();
    bool isRecording() const { return m_recording; }
    QAudioFormat format() const { return m_format; }

signals:
    void audioData(const QByteArray &pcmData);

private slots:
    void onAudioData(const QByteArray &data);

private:
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    QAudioSource *m_audioSource = nullptr;
    QAudioDevice m_inputDevice;
#else
    QAudioInput *m_audioInput = nullptr;
    QAudioDeviceInfo m_inputDevice;
#endif
    AudioRecorderIODevice *m_ioDevice;
    QAudioFormat m_format;
    bool m_recording = false;

    static const int SAMPLE_RATE = 44100;
    static const int CHANNEL_COUNT = 1;
    static const int SAMPLE_SIZE = 16;
};

