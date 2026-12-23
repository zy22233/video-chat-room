/**
 * @file    AudioPlayer.cpp
 * @brief   音频播放模块实现 - Qt5/Qt6双版本兼容
 * @author  heqingde (911683831@qq.com)
 * @date    2025-07-19
 */
#include "AudioPlayer.h"
#include <QDebug>

AudioPlayer::AudioPlayer(QObject *parent)
    : QObject(parent)
    , m_streamDevice(new AudioStreamDevice(this))
{
}

AudioPlayer::~AudioPlayer()
{
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    if (m_audioSink) { m_audioSink->stop(); delete m_audioSink; }
#else
    if (m_audioOutput) { m_audioOutput->stop(); delete m_audioOutput; }
#endif
}

bool AudioPlayer::init()
{
    m_format.setSampleRate(SAMPLE_RATE);
    m_format.setChannelCount(CHANNEL_COUNT);

#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    m_format.setSampleFormat(QAudioFormat::Int16);
    m_outputDevice = QMediaDevices::defaultAudioOutput();
    if (m_outputDevice.isNull()) {
        qWarning() << "未找到音频输出设备";
        return false;
    }
    qDebug() << "音频输出设备:" << m_outputDevice.description();
    qDebug() << "请求格式: sampleRate=" << m_format.sampleRate()
             << " channels=" << m_format.channelCount()
             << " format=" << m_format.sampleFormat();

    if (!m_outputDevice.isFormatSupported(m_format)) {
        qWarning() << "设备不支持请求的音频格式，尝试查找最接近的格式";
        // 尝试常见的采样率
        QList<int> tryRates = {44100, 48000, 22050, 16000, 8000};
        bool found = false;
        for (int rate : tryRates) {
            QAudioFormat tryFormat = m_format;
            tryFormat.setSampleRate(rate);
            if (m_outputDevice.isFormatSupported(tryFormat)) {
                m_format = tryFormat;
                found = true;
                qDebug() << "使用采样率:" << rate;
                break;
            }
        }
        if (!found) {
            qWarning() << "无法找到兼容的音频格式";
            return false;
        }
    }

    m_audioSink = new QAudioSink(m_outputDevice, m_format, this);
    m_audioSink->setBufferSize(8192);
    m_audioSink->setVolume(m_volume);
    connect(m_audioSink, &QAudioSink::stateChanged, this, &AudioPlayer::onStateChanged);
#else
    m_format.setSampleSize(SAMPLE_SIZE);
    m_format.setSampleType(QAudioFormat::SignedInt);
    m_format.setByteOrder(QAudioFormat::LittleEndian);
    m_format.setCodec("audio/pcm");
    m_outputDevice = QAudioDeviceInfo::defaultOutputDevice();
    if (!m_outputDevice.isFormatSupported(m_format)) {
        qWarning() << "设备不支持请求的音频格式";
        return false;
    }
    m_audioOutput = new QAudioOutput(m_outputDevice, m_format, this);
    m_audioOutput->setBufferSize(8192);
    m_audioOutput->setVolume(m_volume);
    connect(m_audioOutput, &QAudioOutput::stateChanged, this, &AudioPlayer::onStateChanged);
#endif

#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    m_audioSink->start(m_streamDevice);
    qDebug() << "QAudioSink 已启动, 实际格式: sampleRate=" << m_audioSink->format().sampleRate();
#else
    m_audioOutput->start(m_streamDevice);
#endif

    qDebug() << "音频播放器初始化完成";
    return true;
}

void AudioPlayer::playAudio(const QByteArray &pcmData)
{
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    if (!m_audioSink || !m_streamDevice) return;
    // 如果音频sink已停止，重新启动
    if (m_audioSink->state() == QAudio::StoppedState) {
        m_streamDevice->clear();
        m_audioSink->start(m_streamDevice);
    }
#else
    if (!m_audioOutput || !m_streamDevice) return;
    if (m_audioOutput->state() == QAudio::StoppedState) {
        m_streamDevice->clear();
        m_audioOutput->start(m_streamDevice);
    }
#endif
    m_streamDevice->pushData(pcmData);
}

void AudioPlayer::setVolume(float volume)
{
    m_volume = qBound(0.0f, volume, 1.0f);
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    if (m_audioSink) m_audioSink->setVolume(m_muted ? 0.0f : m_volume);
#else
    if (m_audioOutput) m_audioOutput->setVolume(m_muted ? 0.0f : m_volume);
#endif
}

void AudioPlayer::setMuted(bool muted)
{
    m_muted = muted;
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    if (m_audioSink) m_audioSink->setVolume(m_muted ? 0.0f : m_volume);
#else
    if (m_audioOutput) m_audioOutput->setVolume(m_muted ? 0.0f : m_volume);
#endif
}

#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
void AudioPlayer::onStateChanged(QAudio::State state)
{
    qDebug() << "音频播放状态变化:" << state;
    if (state == QAudio::StoppedState && m_audioSink && m_audioSink->error() != QAudio::NoError) {
        qWarning() << "音频播放错误:" << m_audioSink->error();
    }
}
#else
void AudioPlayer::onStateChanged(QAudio::State state)
{
    if (state == QAudio::StoppedState && m_audioOutput && m_audioOutput->error() != QAudio::NoError) {
        qWarning() << "音频播放错误:" << m_audioOutput->error();
    }
}
#endif
