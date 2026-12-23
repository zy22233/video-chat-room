/**
 * @file    AudioRecorder.cpp
 * @brief   音频采集模块实现 - Qt5/Qt6双版本兼容
 * @author  heqingde (911683831@qq.com)
 * @date    2025-07-19
 */
#include "AudioRecorder.h"
#include <QDebug>

AudioRecorder::AudioRecorder(QObject *parent)
    : QObject(parent)
    , m_ioDevice(new AudioRecorderIODevice(this))
{
    connect(m_ioDevice, &AudioRecorderIODevice::audioDataCaptured,
            this, &AudioRecorder::onAudioData);
}

AudioRecorder::~AudioRecorder()
{
    stopRecording();
    if (m_ioDevice) {
        m_ioDevice->close();
    }
}

bool AudioRecorder::init()
{
    m_format.setSampleRate(SAMPLE_RATE);
    m_format.setChannelCount(CHANNEL_COUNT);

#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    // Qt6: 使用setSampleFormat
    m_format.setSampleFormat(QAudioFormat::Int16);
    m_inputDevice = QMediaDevices::defaultAudioInput();
    if (m_inputDevice.isNull()) {
        qWarning() << "未找到音频输入设备";
        return false;
    }
    if (!m_inputDevice.isFormatSupported(m_format)) {
        qWarning() << "音频格式不被支持，使用推荐格式";
        m_format = m_inputDevice.preferredFormat();
    }
    m_audioSource = new QAudioSource(m_inputDevice, m_format, this);
    m_audioSource->setBufferSize(1280);
    m_audioSource->setVolume(1.0);
#else
    // Qt5: 使用setSampleSize/setSampleType/setByteOrder/setCodec
    m_format.setSampleSize(SAMPLE_SIZE);
    m_format.setSampleType(QAudioFormat::SignedInt);
    m_format.setByteOrder(QAudioFormat::LittleEndian);
    m_format.setCodec("audio/pcm");
    m_inputDevice = QAudioDeviceInfo::defaultInputDevice();
    if (!m_inputDevice.isFormatSupported(m_format)) {
        qWarning() << "音频格式不被支持，使用最近格式";
        m_format = m_inputDevice.nearestFormat(m_format);
    }
    m_audioInput = new QAudioInput(m_inputDevice, m_format, this);
    m_audioInput->setBufferSize(1280);
    m_audioInput->setVolume(1.0);
#endif

    if (!m_ioDevice->open(QIODevice::WriteOnly)) {
        qWarning() << "无法打开音频IO设备";
        return false;
    }

    qDebug() << "音频采集器初始化完成";
    return true;
}

void AudioRecorder::startRecording()
{
    if (m_recording) return;

    if (
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
        !m_audioSource
#else
        !m_audioInput
#endif
    ) {
        if (!init()) return;
    }

    m_recording = true;
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    m_audioSource->start(m_ioDevice);
#else
    m_audioInput->start(m_ioDevice);
#endif
    qDebug() << "录音已开始";
}

void AudioRecorder::stopRecording()
{
    if (!m_recording) return;
    m_recording = false;
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    if (m_audioSource) m_audioSource->stop();
#else
    if (m_audioInput) m_audioInput->stop();
#endif
    // 注意：这里不能 close m_ioDevice。
    // startRecording() 只在 m_audioSource/m_audioInput 为空时才调用 init()，
    // 而 init() 才是唯一 open 设备的地方。若此处 close 掉设备，再开麦时
    // source 非空、不会重新 init，start(m_ioDevice) 会因设备未打开而失败，
    // 且没有任何错误提示 —— 表现为"关麦后再开麦永久无声，只能重启客户端"。
    // 设备保持打开即可，stop() 已经停止采集；设备在析构时统一 close。
    qDebug() << "录音已停止";
}

void AudioRecorder::onAudioData(const QByteArray &data)
{
    emit audioData(data);
}

