# VideoMeeting Client - Qt5 Project File
QT += core widgets network multimedia

CONFIG += c++17
TARGET = videomeeting
TEMPLATE = app

# ========== FFmpeg 跨平台配置 ==========
# Windows FFmpeg 根目录
FFMPEG_ROOT = D:/Qt/ffmpeg-7.1.1

# Windows opencv 根目录
OPENCV_ROOT = D:/Qt/opencv452

win32 {
    # Windows：手动指定头文件+库目录
    INCLUDEPATH += $$FFMPEG_ROOT/include
    INCLUDEPATH += $$OPENCV_ROOT/include
    INCLUDEPATH += $$OPENCV_ROOT/include/opencv2

    LIBS += -L$$FFMPEG_ROOT/lib \
            -lavcodec \
            -lavformat \
            -lavutil \
            -lswscale \
            -lswresample

    # OpenCV：视频特效用（VideoEffect.cpp）。
    # 原写法 -L$$OPENCV_ROOT/x64/mingw/lib/lib* 不是合法 qmake 语法，
    # 展开后等于传了一个通配路径给链接器，实际什么都没链上。
    # 这里只链实际用到的两个模块：core（Mat/基础运算）+ imgproc（滤波/色彩/形态学）。
    LIBS += -L$$OPENCV_ROOT/x64/mingw/lib \
            -lopencv_core452 \
            -lopencv_imgproc452
}

unix {
    # Linux 保留原有 pkg-config 逻辑
    FFMPEG_LIBS = -lavcodec -lavformat -lavutil -lswscale -lswresample
    FFMPEG_CFLAGS = $$system(pkg-config --cflags libavcodec libavformat libavutil libswscale libswresample 2>/dev/null)
    QMAKE_CXXFLAGS += $$FFMPEG_CFLAGS
    LIBS += $$FFMPEG_LIBS
}

# Common protocol
INCLUDEPATH += ../common

SOURCES += \
    common/protocol.cpp \
    src/main.cpp \
    src/MainWindow.cpp \
    network/SignalingClient.cpp \
    network/RtpSender.cpp \
    network/RtpReceiver.cpp \
    media/VideoEncoder.cpp \
    media/VideoDecoder.cpp \
    media/AudioRecorder.cpp \
    media/AudioPlayer.cpp \
    media/ScreenCapturer.cpp \
    media/CameraCapturer.cpp \
    media/VideoEffect.cpp \


HEADERS += \
    common/protocol.h \
    src/MainWindow.h \
    network/SignalingClient.h \
    network/RtpSender.h \
    network/RtpReceiver.h \
    media/VideoEncoder.h \
    media/VideoDecoder.h \
    media/AudioRecorder.h \
    media/AudioPlayer.h \
    media/ScreenCapturer.h \
    media/CameraCapturer.h \
    media/VideoEffect.h \

# 通用线程库
LIBS += -lpthread

