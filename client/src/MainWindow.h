/**
 * @file    MainWindow.h
 * @brief   视频会议客户端主窗口 - 教师/学生角色 + 屏幕共享全屏
 * @author  heqingde (911683831@qq.com)
 * @date    2025-07-19
 */
#pragma once

#include <QMainWindow>
#include <QStackedWidget>
#include <QLineEdit>
#include <QTextEdit>
#include <QListWidget>
#include <QLabel>
#include <QPushButton>
#include <QSlider>
#include <QComboBox>
#include <QTimer>
#include <QGroupBox>
#include <QFormLayout>
#include <QMouseEvent>
#include <QKeyEvent>
#include <QCloseEvent>
#include <QImage>

#include "network/SignalingClient.h"
#include "network/RtpSender.h"
#include "network/RtpReceiver.h"
#include "media/VideoEncoder.h"
#include "media/VideoDecoder.h"
#include "media/AudioRecorder.h"
#include "media/AudioPlayer.h"
#include "media/ScreenCapturer.h"
#include "media/CameraCapturer.h"
#include "media/VideoEffect.h"

// 视频显示Widget（普通视频窗口）
class VideoWidget : public QLabel {
    Q_OBJECT
public:
    explicit VideoWidget(QWidget *parent = nullptr) : QLabel(parent) {
        setAlignment(Qt::AlignCenter);
        setMinimumSize(160, 120);
        // 不再在这里写死深色内联样式：内联样式优先级高于 MainWindow 的 QSS，
        // 会导致切到浅色主题时视频区仍然是黑的（主题切换对它无效）。
        // 颜色/边框/圆角统一交给 applyStyles() 里的 VideoWidget 类选择器规则。
        setText("等待视频...");
    }
public slots:
    void showFrame(const QImage &img) {
        if (img.isNull()) return;
        QPixmap pm = QPixmap::fromImage(
            img.scaled(size(), Qt::KeepAspectRatio, Qt::SmoothTransformation));
        setPixmap(pm);
    }
};

// 全屏视频Widget（屏幕共享时全屏显示）
class FullScreenVideoWidget : public QWidget {
    Q_OBJECT
public:
    explicit FullScreenVideoWidget(QWidget *parent = nullptr);

public slots:
    void showImage(const QImage &img);
    void showNotice(const QString &text);   // 顶部提示条（说明"采集已暂停"等状态）
    void exitFullScreen();

signals:
    void fullScreenClosed();

protected:
    void mouseDoubleClickEvent(QMouseEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    void closeEvent(QCloseEvent *event) override;

private:
    void render();      // 按当前尺寸把 m_image 重绘到 label 上

    QLabel *m_label;
    QLabel *m_hintLabel;
    QWidget *m_hintBar;
    QTimer *m_noticeTimer;   // 提示条自动隐藏
    QImage m_image;     // 当前原始帧（保留解码尺寸，缩放只在渲染时做）

    // 去重用：同一帧、同一尺寸不重复做平滑缩放
    qint64 m_lastRenderedKey = 0;
    QSize  m_lastRenderedSize;
};

class MainWindow : public QMainWindow {
    Q_OBJECT

public:
    explicit MainWindow(QWidget *parent = nullptr);
    ~MainWindow();

private slots:
    // 登录注册
    void onLogin();
    void onRegister();
    void onLoginResult(int code, int userId, const QString &token, const QString &reason);
    void onRegisterResult(int code, const QString &msg);
    void onDisconnected();
    void onError(const QString &msg);
    void onConnectionChanged(bool connected);

    // 会议室
    void onCreateRoom();
    void onJoinRoom();
    void onLeaveRoom();
    void onRefreshRooms();
    void onRoomCreated(int roomId, const QString &roomName);
    void onRoomJoined(int roomId, int rtpPort, const QString &rtpHost);
    void onUserJoined(int userId, const QString &username);
    void onUserLeft(int userId, const QString &username);
    void onRoomUsers(int roomId, const QList<QPair<int, QString>> &users);
    void onBroadcastMsg(const QString &from, const QString &msg);

    // 通话控制
    void onToggleMic();
    void onToggleCamera();
    void onToggleScreenShare();
    // 摄像头设备切换（笔记本内置 / 外接 USB 摄像头）
    void onCameraDeviceChanged(int index);
    // 共享接力：服务端通知"当前谁在共享"（0 = 无人）
    void onShareState(int userId, const QString &userName);
    void onSendMessage();
    void onToggleFullScreen();

    // 枚举系统摄像头并填进下拉框（选中的设备 id 存 QSettings）
    void refreshCameraList();

    // 按当前摄像头能力重建画质列表：只列摄像头支持得起的档位，并选中最高的一档
    void rebuildQualityListForCamera();

    // 本地真正开始/停止采集：由服务端 share_state 确认后调用
    void beginScreenShareLocal();
    void endScreenShareLocal();

    // 小窗视角切换
    void onSwitchLocalView();

    // 教师端本地大窗预览模式切换
    void onTeacherPreviewModeChanged(int index);

    // 教师端视频特效切换
    void onEffectChanged(int index);

    // 教师端特效强度调整（0..100）
    void onEffectStrengthChanged(int value);

    // 日夜主题切换（会议页与登录页共用同一状态）
    void onToggleTheme();

    // 媒体处理
    void onLocalVideoEncoded(const QByteArray &data, qint64 pts);
    void onRemoteVideoReceived(const QByteArray &data);
    void onLocalAudioRecorded(const QByteArray &pcm);
    void onRemoteAudioReceived(const QByteArray &data);
    void onScreenCaptured(const QImage &img);

    // 摄像头采集
    void onCameraFrameCaptured(const QImage &img);
    void onCameraError(const QString &errorMsg);

    // 屏幕共享视频接收（PT=98）
    void onRemoteScreenReceived(const QByteArray &data);

    // RTP中继注册
    void onRtpRegistered(int relayPort);

    // 全屏相关
    void onFullScreenClosed();

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    void setupLoginUI();
    void setupMeetingUI();
    void applyStyles();
    void startMedia();
    void stopMedia();
    void updateMediaTarget();
    void updateMainVideo();       // 根据角色/状态刷新大窗显示内容
    QImage currentMainFrame() const;  // 大窗当前应显示的原始帧（全屏复用同一套选帧逻辑）
    void enterScreenShareFullScreen();
    void exitScreenShareFullScreen();
    void resumeCaptureAfterPreview();  // 退出全屏后恢复被暂停的屏幕采集
    void setTeacherControlsEnabled(bool enabled);  // 启用/禁用教师端按钮
    void applyQualityPreset(int level);   // 切换画质档位：重建编码器 + 重新协商摄像头格式
    void applyQualityToCamera();          // 把当前档位应用到采集端（分辨率/帧率）

    // 登录页控件
    QWidget *m_loginWidget;
    QLineEdit *m_serverEdit;
    QLineEdit *m_usernameEdit;
    QLineEdit *m_passwordEdit;
    QLabel *m_errorLabel;
    QPushButton *m_loginBtn;
    QPushButton *m_registerBtn;

    // 会议页控件
    QWidget *m_meetingWidget;
    VideoWidget *m_localVideo;      // 左下角小窗（本地摄像头/远端摄像头/教师机摄像头）
    VideoWidget *m_remoteVideo;     // 大窗（远端视频/屏幕共享）
    QListWidget *m_roomList;
    QListWidget *m_userList;
    QTextEdit *m_chatList;
    QLineEdit *m_roomNameEdit;
    QLineEdit *m_msgEdit;
    QPushButton *m_createRoomBtn;
    QPushButton *m_joinRoomBtn;
    QPushButton *m_leaveRoomBtn;
    QPushButton *m_refreshBtn;
    QPushButton *m_sendMsgBtn;
    QPushButton *m_micBtn;
    QPushButton *m_cameraBtn;
    QPushButton *m_screenBtn;
    QPushButton *m_fullScreenBtn;
    QPushButton *m_switchViewBtn;   // 小窗切换按钮
    QComboBox *m_cameraCombo;       // 摄像头设备选择（内置 / 外接）
    QComboBox *m_previewCombo;      // 教师端大窗预览模式下拉（屏幕/摄像头/关闭）
    QComboBox *m_qualityCombo;      // 教师端画质档位下拉（流畅/标准/高清）
    QComboBox *m_effectCombo;       // 教师端视频特效下拉（OpenCV）
    QSlider *m_effectStrength;      // 教师端特效强度（0..100，仅选中特效时显示）
    QPushButton *m_themeBtn;        // 会议页顶栏：日夜切换
    QPushButton *m_loginThemeBtn;   // 登录页：日夜切换
    bool m_darkTheme = true;        // 当前是否夜间主题
    QLabel *m_statusLabel;
    QLabel *m_shareIndicator;
    QLabel *m_roleLabel;            // 角色显示标签

    QStackedWidget *m_stacked;

    // 业务对象
    SignalingClient *m_signaling;
    RtpSender *m_rtpSender;
    RtpReceiver *m_rtpReceiver;
    VideoEncoder *m_videoEncoder;        // 摄像头视频编码器（PT=96）
    VideoEncoder *m_screenEncoder;       // 屏幕共享视频编码器（PT=98）
    VideoDecoder *m_videoDecoder;
    VideoDecoder *m_screenDecoder;       // 屏幕共享视频解码器
    AudioRecorder *m_audioRecorder;
    AudioPlayer *m_audioPlayer;
    ScreenCapturer *m_screenCapturer;
    CameraCapturer *m_cameraCapturer;

    // 全屏Widget
    FullScreenVideoWidget *m_fullScreenWidget;

    // 角色: 创建房间=教师, 加入房间=学生
    bool m_isTeacher = false;

    // 小窗视角: 0=本地摄像头, 1=远端视频
    int m_localViewMode = 0;

    // 教师端大窗预览: 0=不预览, 1=预览屏幕, 2=预览摄像头
    int m_teacherPreviewMode = 0;

    // 缓存最新的远端视频帧（用于小窗切换和教师预览）
    QImage m_lastRemoteFrame;
    QImage m_lastLocalFrame;
    QImage m_lastScreenFrame;

    // 状态
    QString m_username;
    QString m_token;
    int m_userId = 0;
    int m_currentRoom = 0;
    int m_rtpPort = 10000;
    bool m_inCall = false;
    bool m_micOn = true;
    bool m_cameraOn = true;
    int m_qualityLevel = 1;         // 画质档位：0=流畅 1=标准 2=高清（默认标准）
    VideoEffects::Type m_effect = VideoEffects::None;   // 当前视频特效（仅作用于摄像头帧）
    bool m_screenSharing = false;
    int m_sharingUserId = 0;     // 房间内当前共享者，0 = 无人共享
    bool m_screenShareFullScreen = false;
    bool m_capturePausedForPreview = false;  // 单屏全屏预览期间暂停了屏幕采集
    bool m_captureExclusionOk = false;       // 主窗口是否已成功排除出屏幕采集
    bool m_connected = false;
};
