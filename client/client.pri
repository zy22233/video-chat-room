# VideoMeeting 客户端核心非UI模块
# Qt .pri 文件，列出所有 SOURCES 和 HEADERS

# ==================== 网络模块 ====================

HEADERS += \
    $$PWD/network/SignalingClient.h \
    $$PWD/network/RtpSender.h \
    $$PWD/network/RtpReceiver.h

SOURCES += \
    $$PWD/network/SignalingClient.cpp \
    $$PWD/network/RtpSender.cpp \
    $$PWD/network/RtpReceiver.cpp

# ==================== 媒体模块 ====================

HEADERS += \
    $$PWD/media/VideoEncoder.h \
    $$PWD/media/VideoDecoder.h \
    $$PWD/media/AudioRecorder.h \
    $$PWD/media/AudioPlayer.h \
    $$PWD/media/ScreenCapturer.h

SOURCES += \
    $$PWD/media/VideoEncoder.cpp \
    $$PWD/media/VideoDecoder.cpp \
    $$PWD/media/AudioRecorder.cpp \
    $$PWD/media/AudioPlayer.cpp \
    $$PWD/media/ScreenCapturer.cpp

