/**
 * @file    MainWindow.cpp
 * @brief   视频会议客户端主窗口实现 - 教师/学生角色 + 屏幕共享全屏
 * @author  heqingde (911683831@qq.com)
 * @date    2025-07-19
 */
#include "MainWindow.h"
#include <QHBoxLayout>
#include <QVBoxLayout>
#include <QSplitter>
#include <QMessageBox>
#include <QDateTime>
#include <QTimer>
#include <QApplication>
#include <QSettings>
//#include <QDesktopWidget>
#include <QScreen>
#include <QWindow>
#include <QGuiApplication>
#include <QStyle>
#if QT_VERSION >= QT_VERSION_CHECK(6, 5, 0)
#  include <QMediaDevices>
#endif

#ifdef Q_OS_WIN
#  ifndef NOMINMAX
#    define NOMINMAX
#  endif
#  ifndef WIN32_LEAN_AND_MEAN
#    define WIN32_LEAN_AND_MEAN
#  endif
#  include <windows.h>
#endif

// 让窗口对屏幕采集不可见（Windows 10 2004 及以上）。
// 屏幕共享时用它把本程序窗口从 grabWindow(0) 的结果里剔除，
// 否则"显示着采集画面的预览窗口"会被自己拍到，形成画面套画面、逐帧递归缩小。
static bool setWindowCaptureExclusion(QWidget *w, bool enable) {
#ifdef Q_OS_WIN
    if (!w) return false;
    HWND hwnd = reinterpret_cast<HWND>(w->winId());   // winId() 会强制创建原生窗口
    const BOOL ok = SetWindowDisplayAffinity(
        hwnd,
        enable ? 0x00000011 /*WDA_EXCLUDEFROMCAPTURE*/ : 0x00000000 /*WDA_NONE*/);
    if (!ok) {
        qWarning() << "[Capture] SetWindowDisplayAffinity 失败, GetLastError=" << GetLastError()
                   << "（Win10 2004 以下不支持 WDA_EXCLUDEFROMCAPTURE）";
        return false;
    }
    return true;
#else
    Q_UNUSED(w);
    Q_UNUSED(enable);
    return false;
#endif
}

// ==================== 样式工具（状态色 / 按钮角色） ====================
//
// 属性改动后必须重新求值 QSS 选择器。
// 用 qApp->style() 而不是 w->style()：控件级 style() 可能拿到代理 style，
// unpolish/polish 会静默不生效（表现为"属性设了但颜色没变"）。
static void repolish(QWidget *w) {
    if (!w) return;
    qApp->style()->unpolish(w);
    qApp->style()->polish(w);
    w->update();
}

// 状态色：给控件打 tone 标记，具体颜色由两套主题 QSS 的
// QLabel[tone="danger"] / QPushButton[tone="off"] 等规则决定。
// tone 传空 QString 表示"无状态"（回到该控件的基础样式）。
// 属性值一律 QString：裸字符串会被存成 const char*，选择器静默不匹配。
static void applyTone(QWidget *w, const QString &tone) {
    if (!w) return;
    w->setProperty("tone", tone);
    repolish(w);
}

// 按钮角色（静态，setupXxxUI 里设一次即可，不需要 repolish）：
//   primary 实心蓝 / secondary 透明底+边框 / ghost 无边框 / toggle 状态块
static void setBtnRole(QPushButton *btn, const QString &role) {
    if (!btn) return;
    btn->setProperty("role", role);
}

// 状态型按钮（麦克风/摄像头/屏幕共享）的运行期状态：on / off / share。
// 左边框恒为 3px，只换颜色 —— 改宽度会让文字横移 2px、竖排三键错位。
static void setToggleState(QPushButton *btn, const QString &state) {
    if (!btn) return;
    btn->setProperty("state", state);
    repolish(btn);
}

// ==================== 画质档位 ====================
//
// 一档同时决定三件事：采集分辨率、编码分辨率、编码帧率与码率。
// 三者必须一致——只改采集会让码流不变（编码器写死 640x480），
// 只改编码会让采集端多缩一次（CameraCapturer 的 KeepAspectRatio 与
// VideoEncoder 的 IgnoreAspectRatio 不一致时还会拉伸）。
//
// 屏幕共享不参与档位调节：它走独立的 m_screenEncoder（1280x720@10），
// 演示时屏幕上的文字必须可读，降档得不偿失。
struct QualityPreset {
    const char *label;
    int width;
    int height;
    int fps;
    int bitrate;
};

static const QualityPreset kQualityPresets[] = {
    // 顶栏给四个控件留的位置只有 100px 一档，标签必须短；
    // 分辨率的完整信息放在 tooltip 和状态栏里。
    { "标准 480p",  640,  480, 15,  500000 },
    { "高清 720p", 1280,  720, 25, 1500000 },
    // 1080p：码率给到 4Mbps。局域网够用，公网/弱网会明显卡，
    // 而且摄像头不一定是 1080p 的，applyBestFormat 会自动退到最接近的格式。
    { "超清 1080p", 1920, 1080, 25, 4000000 },
    // 2K：只有 2K 摄像头的列表里才会出现（列表按设备能力过滤）。
    // 默认不选它（软编吃 CPU），想要就手动点。
    { "2K 1440p", 2560, 1440, 15, 6000000 },
};
static const int kQualityPresetCount = int(sizeof(kQualityPresets) / sizeof(kQualityPresets[0]));
static const int kDefaultQualityLevel = 0;   // 标准 480p，与原硬编码 640x480@15 一致
// 自动匹配的天花板：最高只自动选到 1080p。
// 2K 软编对 CPU 要求太高（实测 2560x1440 编码 10.6ms/帧，还要叠加特效和缩放），
// 想要 2K 请手动在下拉里选。
static const int kAutoQualityMaxWidth = 1920;

// 登录页只有一个 380 宽的登录框，窗口开到 1200x750 会让它孤零零浮在中间，
// 所以登录时用紧凑尺寸，登录成功后再撑开成会议布局。
static const QSize kLoginWindowSize(420, 400);
static const QSize kMeetingWindowSize(1240, 780);

// ==================== FullScreenVideoWidget ====================

FullScreenVideoWidget::FullScreenVideoWidget(QWidget *parent)
    : QWidget(parent)
    , m_label(new QLabel(this))
    , m_hintLabel(new QLabel(this))
    , m_hintBar(new QWidget(this))
    , m_noticeTimer(new QTimer(this))
{
    setWindowFlags(Qt::Window | Qt::FramelessWindowHint);
    setStyleSheet("background-color: #000;");
    setAttribute(Qt::WA_TranslucentBackground, false);
    setMouseTracking(true);

    m_label->setAlignment(Qt::AlignCenter);
    m_label->setStyleSheet("background-color: #000;");

    m_hintBar->setStyleSheet(
        "background-color: rgba(0,0,0,180); border-radius: 8px; padding: 4px 16px;");
    m_hintBar->setFixedHeight(40);

    auto *hintLayout = new QHBoxLayout(m_hintBar);
    hintLayout->setContentsMargins(16, 4, 16, 4);
    m_hintLabel->setText("双击或按 ESC 退出全屏");
    m_hintLabel->setStyleSheet("color: #e67e22; font-size: 14px; font-weight: bold;");
    hintLayout->addWidget(m_hintLabel);
    hintLayout->addStretch();

    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    layout->addWidget(m_label, 1);
    layout->addWidget(m_hintBar, 0, Qt::AlignBottom | Qt::AlignHCenter);

    QTimer::singleShot(3000, m_hintBar, [this]() { m_hintBar->hide(); });

    // showNotice() 用的自动隐藏定时器，可重复 start
    m_noticeTimer->setSingleShot(true);
    connect(m_noticeTimer, &QTimer::timeout, m_hintBar, &QWidget::hide);
}

void FullScreenVideoWidget::showImage(const QImage &img) {
    if (img.isNull()) return;
    // 只保存原始帧，缩放推迟到 render()。
    // 原实现在这里直接 img.scaled(m_label->size())，而 showFullScreen() 刚刚调用时
    // 布局尚未生效，m_label->size() 往往是 (0,0)；scaled(QSize(0,0)) 返回空图，
    // setPixmap(空) 的结果就是全屏一片黑 —— 用户看到的"屏幕消失"。
    m_image = img;
    render();
}

void FullScreenVideoWidget::showNotice(const QString &text) {
    if (!m_hintBar || !m_hintLabel) return;
    m_hintLabel->setText(text);
    m_hintBar->show();
    m_noticeTimer->start(6000);
}

void FullScreenVideoWidget::render() {
    if (m_image.isNull() || !m_label) return;

    QSize target = m_label->size();
    if (target.isEmpty()) target = size();   // 布局还没算完时退回窗口尺寸
    if (target.isEmpty()) return;            // 两者都拿不到就先不画，等 resizeEvent 再来

    // 同一帧 + 同一尺寸不重复缩放。
    // updateMainVideo() 会被摄像头(15fps)和屏幕(10fps)两路分别调用，
    // 不去重的话全屏每秒要做 25 次 1080p 平滑缩放 + 位图上传，
    // GUI 线程被压满后 UDP 收包跟不上，表现成"卡顿"和"花屏"。
    const qint64 key = m_image.cacheKey();
    if (key == m_lastRenderedKey && target == m_lastRenderedSize) return;
    m_lastRenderedKey = key;
    m_lastRenderedSize = target;

    m_label->setPixmap(QPixmap::fromImage(
        m_image.scaled(target, Qt::KeepAspectRatio, Qt::SmoothTransformation)));
}

void FullScreenVideoWidget::exitFullScreen() {
    hide();
    emit fullScreenClosed();
}

void FullScreenVideoWidget::mouseDoubleClickEvent(QMouseEvent *event) {
    Q_UNUSED(event);
    exitFullScreen();
}

void FullScreenVideoWidget::keyPressEvent(QKeyEvent *event) {
    if (event->key() == Qt::Key_Escape) {
        exitFullScreen();
    }
}

void FullScreenVideoWidget::resizeEvent(QResizeEvent *event) {
    QWidget::resizeEvent(event);
    // 尺寸变化后用原始帧重画。
    // 否则全屏那一帧是按旧尺寸缩好的位图，会被 QLabel 再拉伸一次，
    // 表现为模糊、马赛克（二次缩放）。
    render();
}

void FullScreenVideoWidget::closeEvent(QCloseEvent *event) {
    event->accept();
    emit fullScreenClosed();
}

// ==================== MainWindow ====================

MainWindow::MainWindow(QWidget *parent) : QMainWindow(parent) {
    setWindowTitle("视频会议系统");
    // 先按登录页的紧凑尺寸显示，登录成功后再撑开（见 onLoginResult）
    resize(kLoginWindowSize);

    // 初始化业务对象
    m_signaling = new SignalingClient(this);
    m_rtpSender = new RtpSender(this);
    m_rtpReceiver = new RtpReceiver(this);
    m_videoEncoder = new VideoEncoder(this);
    m_screenEncoder = new VideoEncoder(this);
    m_screenDecoder = new VideoDecoder(this);
    m_videoDecoder = new VideoDecoder(this);
    m_audioRecorder = new AudioRecorder(this);
    m_audioPlayer = new AudioPlayer(this);
    m_screenCapturer = new ScreenCapturer(this);
    m_cameraCapturer = new CameraCapturer(this);
    m_fullScreenWidget = new FullScreenVideoWidget(this);

    m_stacked = new QStackedWidget(this);
    setupLoginUI();
    setupMeetingUI();
    setCentralWidget(m_stacked);

    // QStackedWidget 的最小尺寸取"所有页"里最大的那个，会议页控件多，
    // 会把最小宽度顶到 1000 以上，导致登录页想缩到 420 宽时被硬生生撑开。
    // 显式给 1x1，最小尺寸就不再由隐藏的会议页决定。
    m_stacked->setMinimumSize(1, 1);

    // 恢复上次的主题选择（默认夜间，跟原来的界面一致）
    m_darkTheme = (QSettings().value("ui/theme", "dark").toString() != "light");
    applyStyles();

    // 信令信号连接
    connect(m_signaling, &SignalingClient::loginResult, this, &MainWindow::onLoginResult);
    connect(m_signaling, &SignalingClient::registerResult, this, &MainWindow::onRegisterResult);
    connect(m_signaling, &SignalingClient::disconnected, this, &MainWindow::onDisconnected);
    connect(m_signaling, &SignalingClient::errorMsg, this, &MainWindow::onError);
    connect(m_signaling, &SignalingClient::connectionChanged, this, &MainWindow::onConnectionChanged);
    connect(m_signaling, &SignalingClient::roomCreated, this, &MainWindow::onRoomCreated);
    connect(m_signaling, &SignalingClient::roomJoined, this, &MainWindow::onRoomJoined);
    connect(m_signaling, &SignalingClient::userJoined, this, &MainWindow::onUserJoined);
    connect(m_signaling, &SignalingClient::userLeft, this, &MainWindow::onUserLeft);
    connect(m_signaling, &SignalingClient::roomUsers, this, &MainWindow::onRoomUsers);
    connect(m_signaling, &SignalingClient::broadcastMsg, this, &MainWindow::onBroadcastMsg);
    connect(m_signaling, &SignalingClient::shareState, this, &MainWindow::onShareState);
    connect(m_signaling, &SignalingClient::roomListReceived, this, [this](const QStringList &rooms) {
        m_roomList->clear();
        for (const auto &r : rooms) {
            m_roomList->addItem(r);
        }
    });

    // 媒体信号连接
    connect(m_videoEncoder, &VideoEncoder::frameEncoded, this, &MainWindow::onLocalVideoEncoded);
    connect(m_rtpReceiver, &RtpReceiver::videoDataReceived, this, &MainWindow::onRemoteVideoReceived);
    connect(m_audioRecorder, &AudioRecorder::audioData, this, &MainWindow::onLocalAudioRecorded);
    connect(m_rtpReceiver, &RtpReceiver::audioDataReceived, this, &MainWindow::onRemoteAudioReceived);
    connect(m_screenCapturer, &ScreenCapturer::screenCaptured, this, &MainWindow::onScreenCaptured);

    // 摄像头采集信号
    connect(m_cameraCapturer, &CameraCapturer::frameCaptured, this, &MainWindow::onCameraFrameCaptured);
    connect(m_cameraCapturer, &CameraCapturer::errorOccurred, this, &MainWindow::onCameraError);
    connect(m_screenEncoder, &VideoEncoder::frameEncoded, this, [this](const QByteArray &data, qint64 pts) {
        Q_UNUSED(pts);
        if (m_inCall && m_screenSharing) {
            m_rtpSender->sendScreenData(data);
        }
    });
    connect(m_rtpReceiver, &RtpReceiver::screenDataReceived, this, &MainWindow::onRemoteScreenReceived);

    // RTP中继注册信号
    connect(m_signaling, &SignalingClient::rtpRegistered, this, &MainWindow::onRtpRegistered);

    // 全屏关闭信号
    connect(m_fullScreenWidget, &FullScreenVideoWidget::fullScreenClosed,
            this, &MainWindow::onFullScreenClosed);

    // 远端视频双击全屏
    m_remoteVideo->installEventFilter(this);
}

MainWindow::~MainWindow() {
    stopMedia();
}

// ==================== 事件过滤器 ====================

bool MainWindow::eventFilter(QObject *watched, QEvent *event) {
    if (watched == m_remoteVideo && event->type() == QEvent::MouseButtonDblClick) {
        onToggleFullScreen();
        return true;
    }
    return QMainWindow::eventFilter(watched, event);
}

// ========== 登录页面 ==========
void MainWindow::setupLoginUI() {
    m_loginWidget = new QWidget();
    auto *layout = new QVBoxLayout(m_loginWidget);
    layout->setAlignment(Qt::AlignCenter);

    auto *form = new QGroupBox("视频会议 - 登录");
    form->setObjectName("loginGroup");   // QSS: 登录页标题 15px（页面主标题，不是分区标题）
    form->setFixedWidth(380);
    auto *formLayout = new QFormLayout(form);

    m_serverEdit = new QLineEdit("192.168.126.95:8888");
    m_usernameEdit = new QLineEdit();
    m_usernameEdit->setPlaceholderText("请输入用户名");
    m_passwordEdit = new QLineEdit();
    m_passwordEdit->setPlaceholderText("请输入密码");
    m_passwordEdit->setEchoMode(QLineEdit::Password);
    m_errorLabel = new QLabel();
    // 错误提示的颜色交给主题 QSS 的 QLabel[tone="..."] 规则，
    // 这里只登记"初始是危险色"，后续 onLogin/onLoginResult 里改成 danger/success/warning
    m_errorLabel->setObjectName("errorLabel");
    applyTone(m_errorLabel, QStringLiteral("danger"));

    m_loginBtn = new QPushButton("登 录");
    m_loginBtn->setFixedHeight(40);
    setBtnRole(m_loginBtn, QStringLiteral("primary"));
    m_registerBtn = new QPushButton("注 册");
    m_registerBtn->setFixedHeight(40);
    setBtnRole(m_registerBtn, QStringLiteral("secondary"));

    formLayout->addRow("服务器:", m_serverEdit);
    formLayout->addRow("用户名:", m_usernameEdit);
    formLayout->addRow("密码:", m_passwordEdit);
    formLayout->addRow("", m_errorLabel);
    formLayout->addRow(m_loginBtn);
    formLayout->addRow(m_registerBtn);

    layout->addWidget(form);

    // 日夜切换（登录页单独一个，进会议后顶栏还有一个，共用同一份状态）
    // 用一个和登录框等宽的容器包住，否则按钮会跑到窗口正中，跟登录框对不齐
    auto *themeWrap = new QWidget();
    themeWrap->setFixedWidth(380);
    auto *themeRow = new QHBoxLayout(themeWrap);
    themeRow->setContentsMargins(0, 0, 0, 0);
    themeRow->addStretch();
    m_loginThemeBtn = new QPushButton("日间");
    m_loginThemeBtn->setFixedWidth(90);
    setBtnRole(m_loginThemeBtn, QStringLiteral("secondary"));
    themeRow->addWidget(m_loginThemeBtn);
    layout->addWidget(themeWrap);

    // Tab 顺序：服务器 → 用户名 → 密码 → 登录 → 注册 → 日夜切换
    setTabOrder(m_serverEdit, m_usernameEdit);
    setTabOrder(m_usernameEdit, m_passwordEdit);
    setTabOrder(m_passwordEdit, m_loginBtn);
    setTabOrder(m_loginBtn, m_registerBtn);
    setTabOrder(m_registerBtn, m_loginThemeBtn);

    connect(m_loginBtn, &QPushButton::clicked, this, &MainWindow::onLogin);
    connect(m_registerBtn, &QPushButton::clicked, this, &MainWindow::onRegister);
    connect(m_passwordEdit, &QLineEdit::returnPressed, this, &MainWindow::onLogin);
    connect(m_loginThemeBtn, &QPushButton::clicked, this, &MainWindow::onToggleTheme);

    // 一开始输入就清掉上一次的错误提示。只清文本、不隐藏控件：
    // 隐藏会让表单高度跳一下，用户正在打字时页面"抖"，比留着旧提示更烦。
    // 用 textEdited 而不是 textChanged：后者在代码里 setText 时也会触发。
    auto clearError = [this]() { m_errorLabel->clear(); };
    connect(m_serverEdit, &QLineEdit::textEdited, this, clearError);
    connect(m_usernameEdit, &QLineEdit::textEdited, this, clearError);
    connect(m_passwordEdit, &QLineEdit::textEdited, this, clearError);

    m_stacked->addWidget(m_loginWidget);
}

// ========== 会议页面 ==========
void MainWindow::setupMeetingUI() {
    m_meetingWidget = new QWidget();
    auto *mainLayout = new QHBoxLayout(m_meetingWidget);

    // 左侧：视频区域
    auto *videoPanel = new QWidget();
    auto *videoLayout = new QVBoxLayout(videoPanel);
    videoLayout->setContentsMargins(4, 4, 4, 4);

    // 顶部栏：角色标签 + 屏幕共享指示 + 全屏按钮
    // 用一个容器 widget 包住这一行：QSS 只能作用在 widget 上，不能作用在 layout 上，
    // 想给顶栏加下边框就必须先有 widget（objectName = topBar）
    auto *topBarWidget = new QWidget();
    topBarWidget->setObjectName("topBar");
    auto *topBar = new QHBoxLayout(topBarWidget);
    topBar->setContentsMargins(0, 0, 0, 8);
    topBar->setSpacing(8);

    m_roleLabel = new QLabel("角色: 未加入");
    m_roleLabel->setObjectName("roleLabel");
    // 中性灰：深浅两套主题下都看得清（原来的浅蓝在白底上几乎不可见）。
    // tone 只决定颜色，字体粗细在 QSS 的 #roleLabel 里
    applyTone(m_roleLabel, QStringLiteral("muted"));
    topBar->addWidget(m_roleLabel);
    topBar->addStretch();

    // 屏幕共享指示条（默认隐藏）：底色/边框/文字色由 QSS 的 #shareIndicator 决定
    m_shareIndicator = new QLabel("  屏幕共享中");
    m_shareIndicator->setObjectName("shareIndicator");
    m_shareIndicator->hide();
    topBar->addWidget(m_shareIndicator);

    // 教师端预览下拉（默认隐藏，教师创建房间后显示）
    m_previewCombo = new QComboBox();
    m_previewCombo->addItem("不预览");
    m_previewCombo->addItem("预览屏幕");
    m_previewCombo->addItem("预览摄像头");
    m_previewCombo->setFixedWidth(104);
    m_previewCombo->setToolTip("大窗显示内容：默认不预览，可切到屏幕共享或摄像头");
    m_previewCombo->hide();
    topBar->addWidget(m_previewCombo);

    // 教师端画质档位下拉（默认隐藏，教师创建房间后显示）
    m_qualityCombo = new QComboBox();
    // 条目在 refreshCameraList() 里按摄像头能力填（rebuildQualityListForCamera）
    // 124 = 实测文本 84px（"高清 720p"）+ 38（padding 16 + drop-down 20 + border 2）+ 2 余量。
    // 定 100 的话最长项会出省略号，"高清 72…" 看起来像控件坏了
    m_qualityCombo->setFixedWidth(110);   // "超清 1080p" 比 "高清 720p" 宽一档
    m_qualityCombo->setToolTip("调整摄像头画质：标准 640x480@15 · 高清 1280x720@25 · "
                               "超清 1920x1080@25 · 2K 2560x1440@25（后两档更吃 CPU 和带宽，且需要摄像头支持）");
    m_qualityCombo->hide();
    topBar->addWidget(m_qualityCombo);

    // 教师端视频特效下拉（OpenCV 实时处理，默认隐藏，教师创建房间后显示）
    m_effectCombo = new QComboBox();
    for (int i = 0; i < VideoEffects::Count; ++i) {
        m_effectCombo->addItem(
            QString::fromUtf8(VideoEffects::displayName(VideoEffects::Type(i))));
    }
    m_effectCombo->setCurrentIndex(VideoEffects::None);
    // 同样 124：最长项「原图（无特效）」文本 84px。特效名本身都不长，
    // 但默认项带括号注释，定 100 会被截成「原图（无…」
    m_effectCombo->setFixedWidth(100);
    m_effectCombo->setToolTip(
        "摄像头画面特效，实时 OpenCV 处理。\n"
        "只作用于摄像头，不影响屏幕共享（屏幕上的文字必须保持清晰）。");
    m_effectCombo->hide();
    topBar->addWidget(m_effectCombo);

    // 特效强度滑动条：只有选中某个特效时才出现。
    // 做"与原图混合"而不是改算法参数，是为了十档特效统一语义——
    // 老师只需要理解"浓度"，不用记每种特效各自的参数含义。
    m_effectStrength = new QSlider(Qt::Horizontal);
    m_effectStrength->setRange(0, 100);
    m_effectStrength->setValue(100);
    m_effectStrength->setSingleStep(5);
    m_effectStrength->setPageStep(10);
    m_effectStrength->setFixedWidth(88);
    m_effectStrength->setToolTip("特效强度：100% 为满效果，越低越接近原图");
    m_effectStrength->hide();
    topBar->addWidget(m_effectStrength);

    m_fullScreenBtn = new QPushButton("全屏");
    m_fullScreenBtn->setFixedWidth(80);
    setBtnRole(m_fullScreenBtn, QStringLiteral("secondary"));
    topBar->addWidget(m_fullScreenBtn);

    m_themeBtn = new QPushButton("日间");
    m_themeBtn->setFixedWidth(80);
    setBtnRole(m_themeBtn, QStringLiteral("secondary"));
    topBar->addWidget(m_themeBtn);

    videoLayout->addWidget(topBarWidget);

    // 大窗：远端视频（学生端接收/教师端预览）
    m_remoteVideo = new VideoWidget();
    m_remoteVideo->setMinimumSize(320, 240);
    // 空态文案：一行说明状态 + 一行说明原因，避免只剩一个"等待"让人以为是卡死
    m_remoteVideo->setText("<div style='font-size:15px;'>等待远端视频...</div>"
                       "<div style='font-size:12px;color:#8b95a3;'>教师尚未开始推流</div>");
    m_remoteVideo->setCursor(Qt::PointingHandCursor);
    videoLayout->addWidget(m_remoteVideo, 3);

    // 底部区域：左下角小窗 + 控制按钮
    auto *bottomPanel = new QHBoxLayout();

    // 左下角小窗
    auto *localBox = new QVBoxLayout();
    m_localVideo = new VideoWidget();
    // objectName 用来给本地小窗单独设小一号的字（QSS: VideoWidget#localVideo）
    m_localVideo->setObjectName("localVideo");
    m_localVideo->setFixedSize(320, 240);
    m_localVideo->setText("本地画面未开启");

    // 切换视角按钮
    m_switchViewBtn = new QPushButton("切换视角");
    m_switchViewBtn->setToolTip("在本地摄像头和远端视频之间切换小窗显示");
    setBtnRole(m_switchViewBtn, QStringLiteral("secondary"));
    localBox->addWidget(m_localVideo);
    localBox->addWidget(m_switchViewBtn);
    localBox->setSpacing(4);

    // 控制按钮
    auto *ctrlLayout = new QVBoxLayout();
    ctrlLayout->setSpacing(8);
    // 状态型按钮：方角 + 恒定 3px 左条，只换颜色。
    // 高度 32 是 QSS 算出来的（6+6 padding + 18 行高 + 2 边框），这里钉死避免字体差异抖动
    m_micBtn = new QPushButton("麦克风 开");
    setBtnRole(m_micBtn, QStringLiteral("toggle"));
    setToggleState(m_micBtn, QStringLiteral("on"));
    m_micBtn->setFixedWidth(136);
    m_micBtn->setFixedHeight(32);
    m_cameraBtn = new QPushButton("摄像头 开");
    setBtnRole(m_cameraBtn, QStringLiteral("toggle"));
    setToggleState(m_cameraBtn, QStringLiteral("on"));
    m_cameraBtn->setFixedWidth(136);
    m_cameraBtn->setFixedHeight(32);

    // 摄像头设备选择：笔记本内置 + 外接 USB 都会有各自一项。
    // 放这里而不是顶栏，是因为它和"摄像头"按钮是一件事，学生端顶栏本来就挤。
    m_cameraCombo = new QComboBox();
    m_cameraCombo->setFixedWidth(176);   // 设备名普遍 15~20 字符，136 会把 "ACER HD User Facing" 截掉
    m_cameraCombo->setFixedHeight(32);
    m_cameraCombo->setToolTip("选择使用哪个摄像头（内置 / 外接）");
    m_screenBtn = new QPushButton("屏幕共享");
    setBtnRole(m_screenBtn, QStringLiteral("toggle"));
    setToggleState(m_screenBtn, QStringLiteral("on"));
    m_screenBtn->setFixedWidth(136);
    m_screenBtn->setFixedHeight(32);
    m_statusLabel = new QLabel("未通话");
    m_statusLabel->setObjectName("statusLabel");
    m_statusLabel->setAlignment(Qt::AlignCenter);
    m_statusLabel->setWordWrap(true);

    ctrlLayout->addWidget(m_micBtn);
    ctrlLayout->addWidget(m_cameraBtn);
    ctrlLayout->addWidget(m_cameraCombo);
    ctrlLayout->addWidget(m_screenBtn);
    ctrlLayout->addStretch();
    ctrlLayout->addWidget(m_statusLabel);

    bottomPanel->addLayout(localBox);
    bottomPanel->addLayout(ctrlLayout);
    bottomPanel->addStretch();
    videoLayout->addLayout(bottomPanel, 1);

    // 右侧面板
    auto *rightPanel = new QWidget();
    rightPanel->setObjectName("rightPanel");
    rightPanel->setFixedWidth(300);
    auto *rightLayout = new QVBoxLayout(rightPanel);
    // 分隔线由 QSS 的 #rightPanel 画（border-left），左侧 12px 内缩 + 三个分区间距 12
    // 放在 layout 上而不是 QSS 的 padding 上：QWidget 的 QSS padding 不参与子布局计算
    rightLayout->setContentsMargins(12, 8, 4, 8);
    rightLayout->setSpacing(12);

    auto *roomGroup = new QGroupBox("会议室");
    auto *roomLayout = new QVBoxLayout(roomGroup);
    roomLayout->setSpacing(8);
    auto *roomInput = new QHBoxLayout();
    m_roomNameEdit = new QLineEdit();
    m_roomNameEdit->setPlaceholderText("房间名");
    m_roomNameEdit->setMinimumWidth(120);
    m_createRoomBtn = new QPushButton("创建");
    setBtnRole(m_createRoomBtn, QStringLiteral("primary"));
    m_joinRoomBtn = new QPushButton("加入");
    setBtnRole(m_joinRoomBtn, QStringLiteral("secondary"));
    m_refreshBtn = new QPushButton("刷新");
    setBtnRole(m_refreshBtn, QStringLiteral("secondary"));
    m_leaveRoomBtn = new QPushButton("离开");
    // ghost（无边框）+ danger：只有 hover 时才浮出危险色底，平时不抢视线
    setBtnRole(m_leaveRoomBtn, QStringLiteral("ghost"));
    applyTone(m_leaveRoomBtn, QStringLiteral("danger"));
    m_roomList = new QListWidget();
    roomInput->addWidget(m_roomNameEdit);
    roomInput->addWidget(m_createRoomBtn);
    roomLayout->addLayout(roomInput);
    auto *roomBtns = new QHBoxLayout();
    roomBtns->addWidget(m_joinRoomBtn);
    roomBtns->addWidget(m_refreshBtn);
    roomBtns->addWidget(m_leaveRoomBtn);
    roomLayout->addLayout(roomBtns);
    roomLayout->addWidget(m_roomList);

    auto *userGroup = new QGroupBox("在线用户");
    auto *userLayout = new QVBoxLayout(userGroup);
    userLayout->setSpacing(8);
    m_userList = new QListWidget();
    userLayout->addWidget(m_userList);

    auto *chatGroup = new QGroupBox("聊天");
    auto *chatLayout = new QVBoxLayout(chatGroup);
    chatLayout->setSpacing(8);
    m_chatList = new QTextEdit();
    m_chatList->setReadOnly(true);
    auto *chatInput = new QHBoxLayout();
    m_msgEdit = new QLineEdit();
    m_msgEdit->setPlaceholderText("输入消息...");
    m_msgEdit->setMinimumWidth(120);
    m_sendMsgBtn = new QPushButton("发送");
    setBtnRole(m_sendMsgBtn, QStringLiteral("primary"));
    chatInput->addWidget(m_msgEdit);
    chatInput->addWidget(m_sendMsgBtn);
    chatLayout->addWidget(m_chatList);
    chatLayout->addLayout(chatInput);

    rightLayout->addWidget(roomGroup, 2);
    rightLayout->addWidget(userGroup, 1);
    rightLayout->addWidget(chatGroup, 2);

    mainLayout->addWidget(videoPanel, 1);
    mainLayout->addWidget(rightPanel);

    // 信号连接
    connect(m_createRoomBtn, &QPushButton::clicked, this, &MainWindow::onCreateRoom);
    connect(m_joinRoomBtn, &QPushButton::clicked, this, &MainWindow::onJoinRoom);
    connect(m_leaveRoomBtn, &QPushButton::clicked, this, &MainWindow::onLeaveRoom);
    connect(m_refreshBtn, &QPushButton::clicked, this, &MainWindow::onRefreshRooms);
    connect(m_micBtn, &QPushButton::clicked, this, &MainWindow::onToggleMic);
    connect(m_cameraBtn, &QPushButton::clicked, this, &MainWindow::onToggleCamera);
    connect(m_cameraCombo, QOverload<int>::of(&QComboBox::currentIndexChanged),
            this, &MainWindow::onCameraDeviceChanged);
    connect(m_screenBtn, &QPushButton::clicked, this, &MainWindow::onToggleScreenShare);
    connect(m_fullScreenBtn, &QPushButton::clicked, this, &MainWindow::onToggleFullScreen);
    connect(m_sendMsgBtn, &QPushButton::clicked, this, &MainWindow::onSendMessage);
    connect(m_msgEdit, &QLineEdit::returnPressed, this, &MainWindow::onSendMessage);
    connect(m_switchViewBtn, &QPushButton::clicked, this, &MainWindow::onSwitchLocalView);
    connect(m_previewCombo, QOverload<int>::of(&QComboBox::currentIndexChanged),
            this, &MainWindow::onTeacherPreviewModeChanged);
    // 列表是按摄像头能力过滤过的，条目下标 != 档位下标，必须经 itemData 取
    connect(m_qualityCombo, QOverload<int>::of(&QComboBox::currentIndexChanged),
            this, [this](int idx) {
                if (!m_qualityCombo || idx < 0) return;
                applyQualityPreset(m_qualityCombo->itemData(idx).toInt());
            });
    connect(m_effectCombo, QOverload<int>::of(&QComboBox::currentIndexChanged),
            this, &MainWindow::onEffectChanged);
    connect(m_effectStrength, &QSlider::valueChanged,
            this, &MainWindow::onEffectStrengthChanged);
    connect(m_themeBtn, &QPushButton::clicked, this, &MainWindow::onToggleTheme);

    // 发送按钮跟着输入内容启停。用 textChanged 而不是 textEdited：
    // 回车发送后是代码里 text().isEmpty() → clear()，textEdited 不会触发，
    // 按钮会一直亮着，用户点了没反应。
    m_sendMsgBtn->setEnabled(false);
    connect(m_msgEdit, &QLineEdit::textChanged, this, [this](const QString &text) {
        m_sendMsgBtn->setEnabled(!text.trimmed().isEmpty());
    });

    m_stacked->addWidget(m_meetingWidget);

    refreshCameraList();
}

namespace {

// 两套主题严格一一对应：深色里出现的每一条规则，浅色里都有一条同名的，
// 颜色值只允许取自视觉规范 token 表。状态色（红/绿/橙）不再写在回调里，
// 统一由 applyTone() 打 tone 属性，颜色在这里定义。
//
// 先记住 Qt QSS 的几条硬限制，能省掉一半"为什么没生效"：
//   * 不支持 box-shadow / transition / 伪元素 / CSS 三角形，写了会被静默忽略；
//   * 不支持 letter-spacing（分区标题的 0.5px 字距在 Qt 里做不到，已放弃）；
//   * QWidget 的 padding 不参与子布局计算，容器留白一律用 layout 的 contentsMargins；
//   * 属性选择器的值必须是 QString，裸字符串会静默不匹配（见 setBtnRole）。
const char *kStyleDark = R"(
    /* ================= 基础 ================= */
    QMainWindow { background-color: #101318; }
    QWidget {
        color: #e6e9ee;
        font-family: "Microsoft YaHei UI", "Microsoft YaHei", "Noto Sans SC",
                     "Noto Sans CJK SC", sans-serif;
        font-size: 13px;
    }
    QToolTip {
        background-color: #171b22; color: #e6e9ee;
        border: 1px solid #262c36; border-radius: 4px;
        padding: 6px 8px; font-size: 12px;
    }
    /* QMessageBox 是 MainWindow 的子窗口，会继承本样式表。
       不给它指定弹层底色的话，深色主题下会出现"浅底浅字"的提示框 */
    QMessageBox { background-color: #171b22; }
    QMessageBox QLabel { color: #e6e9ee; }

    /* ================= 分隔线（顶栏 / 右栏） ================= */
    /* 只画一条线，底色显式给 transparent，避免这层容器自己填一层浅色 */
    #topBar { background-color: transparent; border-bottom: 1px solid #262c36; }
    #rightPanel { background-color: transparent; border-left: 1px solid #262c36; }

    /* ================= 分区容器：不填底色，只靠 1px 线 ================= */
    QGroupBox {
        border: 1px solid #262c36;
        border-radius: 8px;
        margin-top: 14px;
        padding: 14px 12px 12px;
        color: #98a1ad;
        font-size: 12px;
        font-weight: 600;
    }
    /* 标题背景色 = 窗口背景色，让边框线在标题处断开 */
    QGroupBox::title {
        subcontrol-origin: margin;
        subcontrol-position: top left;
        left: 12px;
        padding: 0 6px;
        background-color: #101318;
    }
    /* 登录页的分区标题其实是页面主标题，比其它分区标题大一号 */
    QGroupBox#loginGroup { padding: 16px; }
    QGroupBox#loginGroup::title { font-size: 15px; color: #e6e9ee; left: 14px; }

    /* ================= 输入 / 文本 / 列表 ================= */
    /* 输入框默认描边 #4a5462 对凹底只有 2.43:1 —— 这是有意的，不要为了"更清楚"
       把边框加到 2-3px：宽度一变就会触发重新布局。输入框的识别路径是
       常驻 label + 内凹底色差(#0d1015 vs #101318) + focus 蓝环，三者叠加足够。
       容器 padding 取 4px：QListWidget::item 自己还有 6px 8px，
       叠加 8px 10px 的话文字缩进会到 18px，滚动条也会离边框漂出去 */
    QLineEdit, QTextEdit, QListWidget {
        background-color: #0d1015;
        border: 1px solid #4a5462;
        border-radius: 4px;
        padding: 4px;
        color: #e6e9ee;
        font-size: 13px;
    }
    QLineEdit { padding: 8px 10px; }
    /* 登录页输入 14px（主任务），会议页的房间名/消息保持 13px 与列表一致 */
    QGroupBox#loginGroup QLineEdit { font-size: 14px; }
    /* 聊天区自己就是正文容器（没有 ::item），8px 才是正文页边距 */
    QTextEdit { padding: 8px; }
    QLineEdit, QTextEdit {
        placeholder-text-color: #8b95a3;
        selection-background-color: #2f6fe0;
        selection-color: #ffffff;
    }
    QLineEdit:focus, QTextEdit:focus, QListWidget:focus { border-color: #2f6fe0; }
    QLineEdit:disabled, QTextEdit:disabled, QListWidget:disabled {
        background-color: #0b0e12;
        border-color: #262c36;
        color: #6f7887;
    }
    /* margin 1px 2px：没有它时相邻 item 的 4px 圆角互相贴住，
       选中块顶满整宽，看起来像"整行高亮"而不是"卡片" */
    QListWidget::item { padding: 6px 8px; margin: 1px 2px; border-radius: 4px; }
    QListWidget::item:hover { background-color: rgba(255,255,255,0.05); }
    QListWidget::item:selected { background-color: rgba(47,111,224,0.16); color: #e6e9ee; }

    /* ================= 按钮：基础样式即 secondary ================= */
    QPushButton {
        background-color: transparent;
        border: 1px solid #4a5462;
        border-radius: 4px;
        padding: 8px 14px;
        color: #e6e9ee;
        font-size: 13px;
    }
    QPushButton:hover { background-color: rgba(255,255,255,0.05); border-color: #5a6472; }
    QPushButton:pressed { background-color: rgba(255,255,255,0.09); border-color: #5a6472; }
    QPushButton:disabled {
        background-color: transparent;
        border-color: #262c36;
        color: #6f7887;
    }
    QPushButton[role="primary"] {
        background-color: #2f6fe0;
        border: 1px solid #2f6fe0;
        color: #ffffff;
        font-weight: 600;
        padding: 8px 16px;
    }
    QPushButton[role="primary"]:hover { background-color: #3b7de8; border-color: #3b7de8; }
    QPushButton[role="primary"]:pressed { background-color: #2456ad; border-color: #2456ad; }
    QPushButton[role="primary"]:disabled {
        background-color: #0b0e12;
        border-color: #262c36;
        color: #6f7887;
    }
    QPushButton[role="secondary"] {
        background-color: transparent;
        border: 1px solid #4a5462;
        color: #e6e9ee;
    }
    QPushButton[role="secondary"]:hover { background-color: rgba(255,255,255,0.05); border-color: #5a6472; }
    QPushButton[role="secondary"]:pressed { background-color: rgba(47,111,224,0.16); border-color: #2f6fe0; }
    QPushButton[role="secondary"]:disabled {
        background-color: transparent;
        border-color: #262c36;
        color: #6f7887;
    }
    QPushButton[role="ghost"] {
        background-color: transparent;
        border: 1px solid transparent;
        color: #98a1ad;
    }
    QPushButton[role="ghost"]:hover {
        background-color: rgba(255,255,255,0.05);
        border-color: transparent;
        color: #e6e9ee;
    }
    QPushButton[role="ghost"]:pressed { background-color: rgba(255,255,255,0.09); color: #e6e9ee; }
    QPushButton[role="ghost"]:disabled {
        background-color: transparent;
        border-color: transparent;
        color: #6f7887;
    }

    /* ================= 状态色（主按钮焦点环 / 离开按钮的危险色） ================= */
    /* focus 只换颜色、不加宽：多 1px 会触发重新布局，40px 高的登录按钮会抖 */
    QPushButton[role="primary"]:focus { border-color: #ffffff; }
    QPushButton[tone="danger"] { color: #e0574d; border-color: rgba(224,87,77,0.55); }
    QPushButton[role="ghost"][tone="danger"] { border-color: transparent; color: #e0574d; }
    QPushButton[tone="danger"]:hover {
        color: #f07066; border-color: #e0574d; background-color: rgba(224,87,77,0.12);
    }
    QPushButton[role="ghost"][tone="danger"]:hover {
        border-color: transparent; background-color: rgba(224,87,77,0.12);
    }

    /* ================= 状态型按钮（麦克风 / 摄像头 / 屏幕共享） =================
       左边框在任何状态下都是 3px，只换颜色：改宽度会让文字横移 2px、竖排三键错位。
       圆角置 0 是因为 Qt 在左右边框宽度不等时会把圆角弧线画歪/削平；
       这三个一起方，不能只方一个。
       padding 四边写死：3+12 与普通按钮的 1+14 都是 15px 内容起点，
       所以三个状态块和下面的「切换视角」左边缘严格对齐（不依赖默认值）。 */
    QPushButton[role="toggle"] {
        background-color: transparent;
        border: 1px solid #4a5462;
        border-left: 3px solid transparent;
        border-radius: 0;
        padding: 6px 14px 6px 12px;
        color: #e6e9ee;
        font-size: 13px;
        text-align: left;
    }
    /* on 态不染色：一排绿条是纯噪音，只有异常才发声 */
    QPushButton[role="toggle"][state="on"] { border-color: #4a5462; color: #e6e9ee; }
    QPushButton[role="toggle"][state="off"] {
        border-color: #e0574d;
        color: #e0574d;
        background-color: rgba(224,87,77,8%);
    }
    QPushButton[role="toggle"][state="share"] {
        border-color: #d99b3f;
        color: #d99b3f;
        background-color: rgba(217,155,63,8%);
    }
    /* hover/pressed 只动背景，边框宽度永远保持 1px/3px */
    QPushButton[role="toggle"][state="on"]:hover { background-color: rgba(255,255,255,6%); }
    QPushButton[role="toggle"][state="on"]:pressed { background-color: rgba(255,255,255,10%); }
    QPushButton[role="toggle"][state="off"]:hover { background-color: rgba(224,87,77,10%); }
    QPushButton[role="toggle"][state="share"]:hover { background-color: rgba(217,155,63,10%); }
    /* 禁用态（学生端）写最后：与 [role][state] 同权重，后写者生效 */
    QPushButton[role="toggle"]:disabled {
        background-color: transparent;
        border-color: #262c36;
        border-left-color: #262c36;   /* 必须与其余三边同色：留 transparent 会让 3px 轨道消失，左缘像缺一块 */
        color: #6f7887;
    }

    /* ================= 下拉框 ================= */
    QComboBox {
        background-color: #0d1015;
        border: 1px solid #4a5462;
        border-radius: 4px;
        padding: 4px 8px;
        color: #e6e9ee;
        font-size: 12px;
        min-height: 18px;
    }
    QComboBox:hover { border-color: #5a6472; }
    QComboBox:focus, QComboBox:on { border-color: #2f6fe0; }
    QComboBox:disabled { background-color: #0b0e12; border-color: #262c36; color: #6f7887; }
    /* 只画 drop-down 区（分隔线 + 悬停底），绝不写 ::down-arrow：
       image:none / width:0 会把原生 PE_IndicatorArrowDown 一起关掉（实测可见像素 0），
       不碰它则原生三角照常渲染（实测 28px 可见像素），零图片资源。
       分隔线也让"可点"这件事有了暗示。 */
    QComboBox::drop-down {
        width: 20px;
        border: none;
        border-left: 1px solid #4a5462;
        background-color: rgba(255,255,255,4%);
    }
    QComboBox::drop-down:hover { background-color: rgba(255,255,255,9%); }
    QComboBox QAbstractItemView {
        background-color: #171b22;
        border: 1px solid #262c36;
        border-radius: 4px;
        padding: 2px;
        color: #e6e9ee;
        font-size: 12px;
        selection-background-color: rgba(47,111,224,0.16);
        selection-color: #e6e9ee;
        outline: none;
    }

    /* ================= 滑动条（特效强度） ================= */
    QSlider { min-height: 16px; }
    QSlider::groove:horizontal { height: 4px; border-radius: 2px; background-color: #262c36; }
    QSlider::sub-page:horizontal { height: 4px; border-radius: 2px; background-color: #2f6fe0; }
    QSlider::handle:horizontal {
        width: 12px; height: 12px; margin: -4px 0;
        border-radius: 6px; background-color: #2f6fe0;
    }
    QSlider::handle:horizontal:hover { background-color: #3b7de8; }

    /* ================= 滚动条 ================= */
    QScrollBar:vertical { background: transparent; width: 8px; margin: 0; border: none; }
    QScrollBar::handle:vertical { background-color: #2f3742; border-radius: 4px; min-height: 24px; }
    QScrollBar::handle:vertical:hover { background-color: #4a5462; }
    QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical {
        height: 0; border: none; background: transparent;
    }
    QScrollBar::add-page:vertical, QScrollBar::sub-page:vertical { background: transparent; }
    QScrollBar:horizontal { background: transparent; height: 8px; margin: 0; border: none; }
    QScrollBar::handle:horizontal { background-color: #2f3742; border-radius: 4px; min-width: 24px; }
    QScrollBar::handle:horizontal:hover { background-color: #4a5462; }
    QScrollBar::add-line:horizontal, QScrollBar::sub-line:horizontal {
        width: 0; border: none; background: transparent;
    }
    QScrollBar::add-page:horizontal, QScrollBar::sub-page:horizontal { background: transparent; }

    /* ================= 文字 ================= */
    /* 正文 13px 显式写一遍：QGroupBox 规则把标题设成 12px，
       子 QLabel 需要自己声明字号，否则可能跟着标题变 12px */
    QLabel { color: #98a1ad; font-size: 13px; }
    QLabel[tone="muted"] { color: #98a1ad; }
    QLabel[tone="strong"] { color: #e6e9ee; font-weight: 600; }
    QLabel[tone="accent"] { color: #7aabf7; }
    QLabel[tone="success"] { color: #3fbf8f; }
    QLabel[tone="warning"] { color: #d99b3f; }
    QLabel[tone="danger"] { color: #e0574d; }
    #roleLabel { font-size: 13px; font-weight: 600; }
    #statusLabel { font-size: 12px; }
    #errorLabel { font-size: 12px; }
    #shareIndicator {
        background-color: rgba(217,155,63,0.14);
        border: 1px solid rgba(217,155,63,0.55);
        border-radius: 4px;
        padding: 4px 10px;
        color: #d99b3f;
        font-size: 12px;
        font-weight: 600;
    }

    /* ================= 视频区 =================
       放在 QLabel 规则之后：VideoWidget 继承 QLabel，两条规则同为类型选择器，
       后写的生效。文字色固定用浅色（视频区底两套主题都是 #0b0e13，永远是深底） */
    VideoWidget {
        background-color: #0b0e13;
        border: 1px solid #262c36;
        border-radius: 8px;
        color: #98a1ad;
        font-size: 15px;
    }
    VideoWidget#localVideo { font-size: 13px; }
)";

const char *kStyleLight = R"(
    /* ================= 基础 ================= */
    QMainWindow { background-color: #f4f6f8; }
    QWidget {
        color: #1d2129;
        font-family: "Microsoft YaHei UI", "Microsoft YaHei", "Noto Sans SC",
                     "Noto Sans CJK SC", sans-serif;
        font-size: 13px;
    }
    QToolTip {
        background-color: #ffffff; color: #1d2129;
        border: 1px solid #d9dee6; border-radius: 4px;
        padding: 6px 8px; font-size: 12px;
    }
    QMessageBox { background-color: #ffffff; }
    QMessageBox QLabel { color: #1d2129; }

    /* ================= 分隔线（顶栏 / 右栏） ================= */
    /* 只画一条线，底色显式给 transparent，避免这层容器自己填一层颜色 */
    #topBar { background-color: transparent; border-bottom: 1px solid #d9dee6; }
    #rightPanel { background-color: transparent; border-left: 1px solid #d9dee6; }

    /* ================= 分区容器：不填底色，只靠 1px 线 ================= */
    QGroupBox {
        border: 1px solid #d9dee6;
        border-radius: 8px;
        margin-top: 14px;
        padding: 14px 12px 12px;
        color: #5a626e;
        font-size: 12px;
        font-weight: 600;
    }
    /* 标题背景色 = 窗口背景色，让边框线在标题处断开 */
    QGroupBox::title {
        subcontrol-origin: margin;
        subcontrol-position: top left;
        left: 12px;
        padding: 0 6px;
        background-color: #f4f6f8;
    }
    /* 登录页的分区标题其实是页面主标题，比其它分区标题大一号 */
    QGroupBox#loginGroup { padding: 16px; }
    QGroupBox#loginGroup::title { font-size: 15px; color: #1d2129; left: 14px; }

    /* ================= 输入 / 文本 / 列表 ================= */
    /* 默认描边 #8a94a2 对白底只有 2.43:1，同样是有意的（见深色主题里的说明）：
       识别路径 = 常驻 label + 白底与浅灰窗口底的颜色差 + focus 蓝环，不靠加粗边框。 */
    QLineEdit, QTextEdit, QListWidget {
        background-color: #ffffff;
        border: 1px solid #8a94a2;
        border-radius: 4px;
        padding: 4px;
        color: #1d2129;
        font-size: 13px;
    }
    QLineEdit { padding: 8px 10px; }
    /* 登录页输入 14px（主任务），会议页的房间名/消息保持 13px 与列表一致 */
    QGroupBox#loginGroup QLineEdit { font-size: 14px; }
    /* 聊天区自己就是正文容器（没有 ::item），8px 才是正文页边距 */
    QTextEdit { padding: 8px; }
    QLineEdit, QTextEdit {
        placeholder-text-color: #6b7480;
        selection-background-color: #2f6fe0;
        selection-color: #ffffff;
    }
    QLineEdit:focus, QTextEdit:focus, QListWidget:focus { border-color: #2f6fe0; }
    QLineEdit:disabled, QTextEdit:disabled, QListWidget:disabled {
        background-color: #eef1f5;
        border-color: #d9dee6;
        color: #9aa3af;
    }
    /* margin 1px 2px：没有它时相邻 item 的 4px 圆角互相贴住，
       选中块顶满整宽，看起来像"整行高亮"而不是"卡片" */
    QListWidget::item { padding: 6px 8px; margin: 1px 2px; border-radius: 4px; }
    QListWidget::item:hover { background-color: rgba(0,0,0,0.04); }
    QListWidget::item:selected { background-color: rgba(47,111,224,0.10); color: #1d2129; }

    /* ================= 按钮：基础样式即 secondary ================= */
    QPushButton {
        background-color: transparent;
        border: 1px solid #8a94a2;
        border-radius: 4px;
        padding: 8px 14px;
        color: #1d2129;
        font-size: 13px;
    }
    QPushButton:hover { background-color: rgba(0,0,0,0.04); border-color: #7c8695; }
    QPushButton:pressed { background-color: rgba(47,111,224,0.10); border-color: #7c8695; }
    QPushButton:disabled {
        background-color: transparent;
        border-color: #d9dee6;
        color: #9aa3af;
    }
    QPushButton[role="primary"] {
        background-color: #2f6fe0;
        border: 1px solid #2f6fe0;
        color: #ffffff;
        font-weight: 600;
        padding: 8px 16px;
    }
    QPushButton[role="primary"]:hover { background-color: #2a63cc; border-color: #2a63cc; }
    QPushButton[role="primary"]:pressed { background-color: #1f4fa8; border-color: #1f4fa8; }
    QPushButton[role="primary"]:disabled {
        background-color: #eef1f5;
        border-color: #d9dee6;
        color: #9aa3af;
    }
    QPushButton[role="secondary"] {
        background-color: transparent;
        border: 1px solid #8a94a2;
        color: #1d2129;
    }
    QPushButton[role="secondary"]:hover { background-color: rgba(0,0,0,0.04); border-color: #7c8695; }
    QPushButton[role="secondary"]:pressed { background-color: rgba(47,111,224,0.10); border-color: #2f6fe0; }
    QPushButton[role="secondary"]:disabled {
        background-color: transparent;
        border-color: #d9dee6;
        color: #9aa3af;
    }
    QPushButton[role="ghost"] {
        background-color: transparent;
        border: 1px solid transparent;
        color: #5a626e;
    }
    QPushButton[role="ghost"]:hover {
        background-color: rgba(0,0,0,0.04);
        border-color: transparent;
        color: #1d2129;
    }
    QPushButton[role="ghost"]:pressed { background-color: rgba(47,111,224,0.10); color: #1d2129; }
    QPushButton[role="ghost"]:disabled {
        background-color: transparent;
        border-color: transparent;
        color: #9aa3af;
    }

    /* ================= 状态色（主按钮焦点环 / 离开按钮的危险色） ================= */
    /* focus 只换颜色、不加宽：多 1px 会触发重新布局，40px 高的登录按钮会抖 */
    QPushButton[role="primary"]:focus { border-color: #ffffff; }
    QPushButton[tone="danger"] { color: #c9413a; border-color: rgba(201,65,58,0.55); }
    QPushButton[role="ghost"][tone="danger"] { border-color: transparent; color: #c9413a; }
    QPushButton[tone="danger"]:hover {
        color: #c9413a; border-color: #c9413a; background-color: rgba(201,65,58,0.10);
    }
    QPushButton[role="ghost"][tone="danger"]:hover {
        border-color: transparent; background-color: rgba(201,65,58,0.10);
    }

    /* ================= 状态型按钮（麦克风 / 摄像头 / 屏幕共享） =================
       左边框在任何状态下都是 3px，只换颜色：改宽度会让文字横移 2px、竖排三键错位。
       圆角置 0 是因为 Qt 在左右边框宽度不等时会把圆角弧线画歪/削平。
       padding 四边写死：3+12 与普通按钮的 1+14 都是 15px 内容起点，
       所以三个状态块和下面的「切换视角」左边缘严格对齐。 */
    QPushButton[role="toggle"] {
        background-color: transparent;
        border: 1px solid #8a94a2;
        border-left: 3px solid transparent;
        border-radius: 0;
        padding: 6px 14px 6px 12px;
        color: #1d2129;
        font-size: 13px;
        text-align: left;
    }
    /* on 态不染色：一排绿条是纯噪音，只有异常才发声 */
    QPushButton[role="toggle"][state="on"] { border-color: #8a94a2; color: #1d2129; }
    /* 浅色 off/share 不填底纹：状态已由"左条 + 全边框 + 文字色"三重表达，
       底纹是冗余的第四重；而且 #c9413a 叠任何红底纹都会从 4.51 掉到 4.06（跌破 AA） */
    QPushButton[role="toggle"][state="off"] { border-color: #c9413a; color: #c9413a; }
    QPushButton[role="toggle"][state="share"] { border-color: #9a6410; color: #9a6410; }
    /* hover/pressed 只动背景，边框宽度永远保持 1px/3px */
    QPushButton[role="toggle"][state="on"]:hover { background-color: rgba(0,0,0,4%); }
    QPushButton[role="toggle"][state="on"]:pressed { background-color: rgba(0,0,0,8%); }
    QPushButton[role="toggle"][state="off"]:hover { background-color: transparent; }
    QPushButton[role="toggle"][state="share"]:hover { background-color: transparent; }
    /* 禁用态（学生端）写最后：与 [role][state] 同权重，后写者生效 */
    QPushButton[role="toggle"]:disabled {
        background-color: transparent;
        border-color: #d9dee6;
        border-left-color: #d9dee6;   /* 与其余三边同色，否则 3px 轨道在左缘缺口 */
        color: #9aa3af;
    }

    /* ================= 下拉框 ================= */
    QComboBox {
        background-color: #ffffff;
        border: 1px solid #8a94a2;
        border-radius: 4px;
        padding: 4px 8px;
        color: #1d2129;
        font-size: 12px;
        min-height: 18px;
    }
    QComboBox:hover { border-color: #7c8695; }
    QComboBox:focus, QComboBox:on { border-color: #2f6fe0; }
    QComboBox:disabled { background-color: #eef1f5; border-color: #d9dee6; color: #9aa3af; }
    /* 同深色主题：只画 drop-down 区，不碰 ::down-arrow，让原生三角自己渲染 */
    QComboBox::drop-down {
        width: 20px;
        border: none;
        border-left: 1px solid #8a94a2;
        background-color: rgba(0,0,0,3%);
    }
    QComboBox::drop-down:hover { background-color: rgba(0,0,0,8%); }
    QComboBox QAbstractItemView {
        background-color: #ffffff;
        border: 1px solid #d9dee6;
        border-radius: 4px;
        padding: 2px;
        color: #1d2129;
        font-size: 12px;
        selection-background-color: rgba(47,111,224,0.10);
        selection-color: #1d2129;
        outline: none;
    }

    /* ================= 滑动条（特效强度） ================= */
    QSlider { min-height: 16px; }
    QSlider::groove:horizontal { height: 4px; border-radius: 2px; background-color: #d9dee6; }
    QSlider::sub-page:horizontal { height: 4px; border-radius: 2px; background-color: #2f6fe0; }
    QSlider::handle:horizontal {
        width: 12px; height: 12px; margin: -4px 0;
        border-radius: 6px; background-color: #2f6fe0;
    }
    QSlider::handle:horizontal:hover { background-color: #2a63cc; }

    /* ================= 滚动条 ================= */
    QScrollBar:vertical { background: transparent; width: 8px; margin: 0; border: none; }
    QScrollBar::handle:vertical { background-color: #c4cbd6; border-radius: 4px; min-height: 24px; }
    QScrollBar::handle:vertical:hover { background-color: #8a94a2; }
    QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical {
        height: 0; border: none; background: transparent;
    }
    QScrollBar::add-page:vertical, QScrollBar::sub-page:vertical { background: transparent; }
    QScrollBar:horizontal { background: transparent; height: 8px; margin: 0; border: none; }
    QScrollBar::handle:horizontal { background-color: #c4cbd6; border-radius: 4px; min-width: 24px; }
    QScrollBar::handle:horizontal:hover { background-color: #8a94a2; }
    QScrollBar::add-line:horizontal, QScrollBar::sub-line:horizontal {
        width: 0; border: none; background: transparent;
    }
    QScrollBar::add-page:horizontal, QScrollBar::sub-page:horizontal { background: transparent; }

    /* ================= 文字 ================= */
    QLabel { color: #5a626e; font-size: 13px; }
    QLabel[tone="muted"] { color: #5a626e; }
    QLabel[tone="strong"] { color: #1d2129; font-weight: 600; }
    QLabel[tone="accent"] { color: #2a63cc; }
    QLabel[tone="success"] { color: #17795a; }
    QLabel[tone="warning"] { color: #9a6410; }
    QLabel[tone="danger"] { color: #c9413a; }
    #roleLabel { font-size: 13px; font-weight: 600; }
    #statusLabel { font-size: 12px; }
    #errorLabel { font-size: 12px; }
    #shareIndicator {
        background-color: rgba(154,100,16,0.10);
        border: 1px solid rgba(154,100,16,0.45);
        border-radius: 4px;
        padding: 4px 10px;
        color: #9a6410;
        font-size: 12px;
        font-weight: 600;
    }

    /* ================= 视频区 =================
       视频区底色两套主题都是 #0b0e13（永远是深底），
       所以文字色固定用浅色 token，浅色主题下也不改成 #5a626e，否则看不清 */
    VideoWidget {
        background-color: #0b0e13;
        border: 1px solid #d9dee6;
        border-radius: 8px;
        color: #98a1ad;
        font-size: 15px;
    }
    VideoWidget#localVideo { font-size: 13px; }
)";

} // namespace

void MainWindow::applyStyles() {
    setStyleSheet(m_darkTheme ? kStyleDark : kStyleLight);

    // 两个入口（登录页 / 会议页顶栏）文字保持一致，否则一眼看不出当前是什么主题
    const QString text = m_darkTheme ? "日间" : "夜间";
    const QString tip  = m_darkTheme ? "切换到浅色界面" : "切换到深色界面";
    if (m_loginThemeBtn) {
        m_loginThemeBtn->setText(text);
        m_loginThemeBtn->setToolTip(tip);
    }
    if (m_themeBtn) {
        m_themeBtn->setText(text);
        m_themeBtn->setToolTip(tip);
    }
}

void MainWindow::onToggleTheme() {
    m_darkTheme = !m_darkTheme;
    applyStyles();

    // 记下来，下次启动保持上次的选择
    QSettings settings;
    settings.setValue("ui/theme", m_darkTheme ? "dark" : "light");
}

// ========== 登录注册 ==========

void MainWindow::onConnectionChanged(bool connected) {
    m_connected = connected;
    if (connected) {
        if (m_username == "__pending_register__") {
            m_signaling->registerUser(m_usernameEdit->text().trimmed(), m_passwordEdit->text().trimmed());
            m_username.clear();
        } else if (!m_username.isEmpty()) {
            m_signaling->login(m_username, m_passwordEdit->text().trimmed());
        }
    }
}

void MainWindow::onLogin() {
    QString user = m_usernameEdit->text().trimmed();
    QString pass = m_passwordEdit->text().trimmed();
    if (user.isEmpty() || pass.isEmpty()) {
        m_errorLabel->setText("请输入用户名和密码");
        applyTone(m_errorLabel, QStringLiteral("danger"));
        return;
    }
    m_username = user;
    m_errorLabel->setText("连接中...");
    applyTone(m_errorLabel, QStringLiteral("warning"));

    QString server = m_serverEdit->text().trimmed();
    QStringList parts = server.split(':');
    QString host = parts[0];
    int port = (parts.size() > 1) ? parts[1].toInt() : 8888;
    m_signaling->connectToServer(host, port);
}

void MainWindow::onRegister() {
    QString user = m_usernameEdit->text().trimmed();
    QString pass = m_passwordEdit->text().trimmed();
    if (user.isEmpty() || pass.isEmpty()) {
        m_errorLabel->setText("请输入用户名和密码");
        applyTone(m_errorLabel, QStringLiteral("danger"));
        return;
    }
    m_username = "__pending_register__";
    m_errorLabel->setText("连接中...");
    applyTone(m_errorLabel, QStringLiteral("warning"));

    QString server = m_serverEdit->text().trimmed();
    QStringList parts = server.split(':');
    QString host = parts[0];
    int port = (parts.size() > 1) ? parts[1].toInt() : 8888;
    m_signaling->connectToServer(host, port);
}

void MainWindow::onLoginResult(int code, int userId, const QString &token,
                               const QString &reason) {
    if (code == 0) {
        m_userId = userId;
        m_token = token;
        m_username = m_usernameEdit->text().trimmed();
        m_errorLabel->setText("登录成功！");
        applyTone(m_errorLabel, QStringLiteral("success"));
        // 登录页是紧凑窗口，进会议页要换回正常尺寸，否则视频区只有 400px 宽
        if (isMaximized() == false) {
            resize(kMeetingWindowSize);
        }
        m_stacked->setCurrentIndex(1);
        QTimer::singleShot(500, this, &MainWindow::onRefreshRooms);
    } else {
        // 优先显示服务端给的原因（"用户不存在，请先注册"），没有再退回 code。
        // 只显示 "登录失败 code=5" 的话，用户根本不知道该去注册。
        const QString text = reason.isEmpty()
                                 ? QString("登录失败 code=%1").arg(code)
                                 : QString("登录失败：%1").arg(reason);
        m_errorLabel->setText(text);
        applyTone(m_errorLabel, QStringLiteral("danger"));
    }
}

void MainWindow::onRegisterResult(int code, const QString &msg) {
    m_username.clear();
    if (code == 0) {
        m_errorLabel->setText("注册成功！请登录");
        applyTone(m_errorLabel, QStringLiteral("success"));
    } else {
        m_errorLabel->setText("注册失败: " + msg);
        applyTone(m_errorLabel, QStringLiteral("danger"));
    }
    m_signaling->disconnectFromServer();
}

void MainWindow::onDisconnected() {
    m_connected = false;
    m_statusLabel->setText("已断开连接");
    applyTone(m_statusLabel, QStringLiteral("danger"));
    stopMedia();
    m_inCall = false;
}

void MainWindow::onError(const QString &msg) {
    if (m_stacked->currentIndex() == 0) {
        m_errorLabel->setText("错误: " + msg);
        applyTone(m_errorLabel, QStringLiteral("danger"));
    } else {
        m_chatList->append(QString("<span style='color:#e74c3c;'>[错误] %1</span>").arg(msg));
    }
}

// ========== 会议室 ==========

void MainWindow::onCreateRoom() {
    QString name = m_roomNameEdit->text().trimmed();
    if (name.isEmpty()) name = m_username + "的会议室";
    m_signaling->createRoom(name);
}

void MainWindow::onJoinRoom() {
    auto item = m_roomList->currentItem();
    if (!item) {
        QMessageBox::warning(this, "提示", "请先选择一个会议室");
        return;
    }
    QString text = item->text();
    int roomId = text.split(':').first().toInt();
    if (roomId > 0) {
        m_signaling->joinRoom(roomId);
    }
}

void MainWindow::onLeaveRoom() {
    if (m_currentRoom > 0) {
        exitScreenShareFullScreen();
        m_signaling->leaveRoom(m_currentRoom);
        stopMedia();
        m_inCall = false;
        m_currentRoom = 0;
        m_isTeacher = false;
        m_userList->clear();
        m_statusLabel->setText("已离开会议室");
        m_roleLabel->setText("角色: 未加入");
        m_previewCombo->hide();
        m_qualityCombo->hide();
        m_effectCombo->hide();
        m_effectStrength->hide();
        setTeacherControlsEnabled(false);
    }
}

void MainWindow::onRefreshRooms() {
    m_signaling->requestRoomList();
}

void MainWindow::onRoomCreated(int roomId, const QString &roomName) {
    m_currentRoom = roomId;
    // 【角色】创建房间 = 教师端
    m_isTeacher = true;
    m_roleLabel->setText("角色: 教师 (创建者)");
    applyTone(m_roleLabel, QStringLiteral("success"));

    m_statusLabel->setText("已创建: " + roomName + " (ID:" + QString::number(roomId) + ")");
    applyTone(m_statusLabel, QStringLiteral("success"));

    // 教师端：启用控制按钮，显示预览下拉与画质档位
    setTeacherControlsEnabled(true);
    m_previewCombo->show();
    m_qualityCombo->show();
    m_effectCombo->show();
    // 重进房间时若仍选着特效，强度条要跟着回来（onEffectChanged 不会重复触发）
    m_effectStrength->setVisible(m_effect != VideoEffects::None);

    startMedia();
    m_inCall = true;
    QTimer::singleShot(500, this, &MainWindow::onRefreshRooms);
}

void MainWindow::onRoomJoined(int roomId, int rtpPort, const QString &/*rtpHost*/) {
    m_currentRoom = roomId;
    m_rtpPort = rtpPort;
    // 【角色】加入房间 = 学生端
    m_isTeacher = false;
    m_roleLabel->setText("角色: 学生 (加入者)");
    applyTone(m_roleLabel, QStringLiteral("warning"));

    m_statusLabel->setText("已加入房间 ID:" + QString::number(roomId));
    applyTone(m_statusLabel, QStringLiteral("warning"));

    // 学生端：禁用教师控制按钮
    setTeacherControlsEnabled(false);
    m_previewCombo->hide();
    m_qualityCombo->hide();
    m_effectCombo->hide();
    m_effectStrength->hide();

    startMedia();
    m_inCall = true;
}

void MainWindow::onUserJoined(int userId, const QString &username) {
    m_userList->addItem(QString("%1 (ID:%2)").arg(username).arg(userId));
    m_chatList->append(QString("[%1] %2 加入了会议")
        .arg(QTime::currentTime().toString("HH:mm:ss")).arg(username));
}

void MainWindow::onUserLeft(int userId, const QString &username) {
    for (int i = 0; i < m_userList->count(); i++) {
        if (m_userList->item(i)->text().contains(QString::number(userId))) {
            delete m_userList->takeItem(i);
            break;
        }
    }
    m_chatList->append(QString("[%1] %2 离开了会议")
        .arg(QTime::currentTime().toString("HH:mm:ss")).arg(username));
}

void MainWindow::onRoomUsers(int roomId, const QList<QPair<int, QString>> &users) {
    Q_UNUSED(roomId);
    m_userList->clear();
    for (const auto &u : users) {
        m_userList->addItem(QString("%1 (ID:%2)").arg(u.second).arg(u.first));
    }
}

void MainWindow::onBroadcastMsg(const QString &from, const QString &msg) {
    m_chatList->append(QString("[%1] %2: %3")
        .arg(QTime::currentTime().toString("HH:mm:ss")).arg(from).arg(msg));
}

// ========== 通话控制 ==========

void MainWindow::setTeacherControlsEnabled(bool enabled) {
    m_micBtn->setEnabled(enabled);
    m_cameraBtn->setEnabled(enabled);
    m_screenBtn->setEnabled(enabled);
    if (!enabled) {
        // 学生端按钮显示"仅教师端可用"。置灰完全交给 QSS 的 :disabled 规则，
        // 这里不再写内联样式（内联样式会连边框、圆角、hover 一起覆盖掉）
        m_micBtn->setText("麦克风 (教师)");
        m_cameraBtn->setText("摄像头 (教师)");
        m_screenBtn->setText("屏幕共享 (教师)");
    }
}

void MainWindow::onToggleMic() {
    // 学生端点击时提示
    if (!m_isTeacher) {
        QMessageBox::information(this, "提示", "麦克风控制仅教师端可用");
        return;
    }
    m_micOn = !m_micOn;
    if (m_micOn) {
        m_micBtn->setText("麦克风 开");
        setToggleState(m_micBtn, QStringLiteral("on"));
        if (m_inCall) m_audioRecorder->startRecording();
    } else {
        m_micBtn->setText("麦克风 关");
        setToggleState(m_micBtn, QStringLiteral("off"));
        m_audioRecorder->stopRecording();
    }
}

// 枚举摄像头填下拉框。选中的设备 id 存 QSettings，下次启动还认这一台。
void MainWindow::refreshCameraList() {
    if (!m_cameraCombo) return;

    // 用 id 而不是 index 记住选择：外接摄像头插拔后 index 会变，id 不会
    const QString saved = QSettings().value("ui/cameraDevice").toString();

    QStringList names;
    QStringList ids;
#if QT_VERSION >= QT_VERSION_CHECK(6, 5, 0)
    const auto cams = QMediaDevices::videoInputs();
    for (const auto &dev : cams) {
        names << dev.description();
        ids << dev.id();
    }
#endif

    m_cameraCombo->blockSignals(true);
    m_cameraCombo->clear();
    for (int i = 0; i < names.size(); ++i) {
        m_cameraCombo->addItem(names.at(i), ids.at(i));
    }

    if (names.isEmpty()) {
        m_cameraCombo->addItem("未检测到摄像头", QString());
        m_cameraCombo->setEnabled(false);
        m_cameraCombo->blockSignals(false);
        rebuildQualityListForCamera();     // 没有摄像头也把画质列表填出来，别留空下拉
        return;
    }

    m_cameraCombo->setEnabled(true);
    int idx = m_cameraCombo->findData(saved);
    if (idx < 0) idx = 0;                 // 上次那台没插，退回第一台
    m_cameraCombo->setCurrentIndex(idx);
    m_cameraCombo->setToolTip(m_cameraCombo->itemText(idx));
    m_cameraCapturer->setDeviceId(m_cameraCombo->itemData(idx).toString());
    m_cameraCombo->blockSignals(false);

    rebuildQualityListForCamera();
}

// 摄像头能力 → 画质列表：只列"摄像头真出得来"的档位，避免选了 1080p 但
// 摄像头只有 720p 时白白放大、白烧 CPU。摄像头够强也只到 1080p 封顶。
void MainWindow::rebuildQualityListForCamera() {
    if (!m_cameraCombo || !m_qualityCombo) return;

    const QString devId = m_cameraCombo->currentData().toString();
    int maxW = 0, maxH = 0;

#if QT_VERSION >= QT_VERSION_CHECK(6, 5, 0)
    for (const auto &dev : QMediaDevices::videoInputs()) {
        if (!devId.isEmpty() && dev.id() != devId) continue;
        for (const auto &fmt : dev.videoFormats()) {
            const QSize r = fmt.resolution();
            if (r.width() * r.height() > maxW * maxH) { maxW = r.width(); maxH = r.height(); }
        }
        break;
    }
#endif

    // 列表按摄像头的真实能力过滤：设备出得来的档位才列出来。
    // 拿不到能力（没摄像头/驱动不给格式）时退化成"全列"。
    const bool hasCap = (maxW > 0 && maxH > 0);
    const int capW = hasCap ? maxW : 4320;
    const int capH = hasCap ? maxH : 4320;

    m_qualityCombo->blockSignals(true);
    m_qualityCombo->clear();

    for (int i = 0; i < kQualityPresetCount; ++i) {
        if (kQualityPresets[i].width <= capW && kQualityPresets[i].height <= capH) {
            m_qualityCombo->addItem(QString::fromUtf8(kQualityPresets[i].label), i);
        }
    }

    if (m_qualityCombo->count() == 0) {
        // 摄像头比最低档还小，至少留一档，否则下拉是空的
        m_qualityCombo->addItem(QString::fromUtf8(kQualityPresets[0].label), 0);
    }

    // 默认选中：列表里最高、但不超过 1080p 的那一档。
    // 2K 摄像头默认落 1080p（软编扛得住），2K 仍可手动选。
    int bestItem = 0;
    for (int k = 0; k < m_qualityCombo->count(); ++k) {
        const int presetIdx = m_qualityCombo->itemData(k).toInt();
        if (kQualityPresets[presetIdx].width <= kAutoQualityMaxWidth) bestItem = k;
    }
    m_qualityCombo->setCurrentIndex(bestItem);
    m_qualityCombo->blockSignals(false);

    applyQualityPreset(m_qualityCombo->itemData(bestItem).toInt());

    qDebug() << "[Quality] 按摄像头能力重建画质列表: 摄像头最高" << maxW << "x" << maxH
             << " 选中:" << m_qualityCombo->currentText();
}

void MainWindow::onCameraDeviceChanged(int index) {
    if (!m_cameraCombo || index < 0) return;

    const QString id = m_cameraCombo->itemData(index).toString();
    if (id.isEmpty()) return;             // "未检测到摄像头" 那个占位项

    m_cameraCombo->setToolTip(m_cameraCombo->itemText(index));
    m_cameraCapturer->setDeviceId(id);
    QSettings().setValue("ui/cameraDevice", id);

    // 换设备就重新按新设备的能力定档，否则会继续用上一台的上限
    rebuildQualityListForCamera();

    // 摄像头只能在停止状态换设备，所以正在采的话要停一下再起。
    // 延迟 120ms 是给驱动释放设备的时间，立刻重启经常拿不到句柄。
    if (m_cameraCapturer->isCapturing()) {
        m_cameraCapturer->stopCapture();
        QTimer::singleShot(120, this, [this]() {
            if (m_cameraOn) m_cameraCapturer->startCapture();
        });
    }
}

void MainWindow::onToggleCamera() {
    if (!m_isTeacher) {
        QMessageBox::information(this, "提示", "摄像头控制仅教师端可用");
        return;
    }
    m_cameraOn = !m_cameraOn;
    if (m_cameraOn) {
        m_cameraBtn->setText("摄像头 开");
        setToggleState(m_cameraBtn, QStringLiteral("on"));
        if (m_inCall) {
            applyQualityToCamera();
            m_cameraCapturer->startCapture();
        }
    } else {
        m_cameraBtn->setText("摄像头 关");
        setToggleState(m_cameraBtn, QStringLiteral("off"));
        m_cameraCapturer->stopCapture();
    }
}

void MainWindow::onToggleScreenShare() {
    if (!m_isTeacher) {
        QMessageBox::information(this, "提示", "屏幕共享仅教师端可用");
        return;
    }
    if (m_currentRoom <= 0) {
        QMessageBox::information(this, "提示", "请先加入会议室再共享屏幕");
        return;
    }

    // 共享接力：先向服务端申请这一路，服务端确认（share_state）后才真正开始采集。
    // 原来这里是直接翻 m_screenSharing 就开采集——两个人同时点会两路同时推流，
    // 而中继只有一路输出，接收端收到的包混在一起，画面直接花。
    m_signaling->shareScreen(!m_screenSharing);

    // 等确认期间给个可见反馈。以前这里是直接禁用按钮，服务端不回话时
    // 用户只会看到"按钮点了没反应、然后就灰了"，根本不知道卡在哪。
    m_statusLabel->setText(m_screenSharing ? "正在结束共享…" : "已申请共享，等待服务器确认…");
    applyTone(m_statusLabel, QStringLiteral("warning"));
    QTimer::singleShot(3000, this, [this]() {
        if (!m_screenSharing && m_statusLabel->text().startsWith("已申请")) {
            m_statusLabel->setText("共享申请未得到响应（服务器未更新？）");
            applyTone(m_statusLabel, QStringLiteral("danger"));
        }
    });
}

void MainWindow::beginScreenShareLocal() {
    m_screenSharing = true;

    m_screenBtn->setEnabled(true);
    m_screenBtn->setText("停止共享");
    setToggleState(m_screenBtn, QStringLiteral("share"));

    // 屏幕共享时不再关闭摄像头（双路同时发送）

    // 把主窗口从屏幕采集中剔除：大窗预览显示的就是采集结果，
    // 不剔除的话"预览里有预览"，逐帧递归缩小，学生端会看到画面一直往中间挤（D50）
    m_captureExclusionOk = setWindowCaptureExclusion(this, true);
    if (!m_captureExclusionOk) {
        qWarning() << "[Capture] 无法把主窗口排除出屏幕采集，已关闭本机屏幕预览以避免递归";
    }

    m_screenCapturer->setTargetResolution(1280, 720);
    m_screenCapturer->startCapture();

    m_statusLabel->setText("屏幕共享中 · 10fps · 1280x720");
    applyTone(m_statusLabel, QStringLiteral("warning"));

    // 教师端自动切换预览到"预览屏幕共享"
    m_previewCombo->setCurrentIndex(1);
}

void MainWindow::endScreenShareLocal() {
    m_screenSharing = false;

    m_screenBtn->setEnabled(true);
    m_screenBtn->setText("屏幕共享");
    setToggleState(m_screenBtn, QStringLiteral("on"));

    m_screenCapturer->stopCapture();
    setWindowCaptureExclusion(this, false);   // 恢复主窗口的正常截图属性
    m_captureExclusionOk = false;


    if (m_inCall) {
        m_statusLabel->setText("通话中");
        applyTone(m_statusLabel, QStringLiteral("success"));
    }

    // 教师端恢复预览模式
    m_previewCombo->setCurrentIndex(0);

    exitScreenShareFullScreen();
}

void MainWindow::onShareState(int userId, const QString &userName) {
    const bool mine = (userId == m_userId);
    m_sharingUserId = userId;

    // 服务端是唯一的仲裁者：它说该我开始就开始，说别人在共享就停掉我这边
    if (mine && !m_screenSharing) {
        beginScreenShareLocal();
    } else if (!mine && m_screenSharing) {
        endScreenShareLocal();
    }

    // 按钮一律保持可点：禁用之后用户只知道"点不了"，不知道原因。
    // 让服务端回一句"xx 正在共享"比一个灰按钮有用得多。
    m_screenBtn->setEnabled(true);

    if (userId == 0) {
        m_screenBtn->setToolTip(QString());
        m_shareIndicator->hide();
    } else if (mine) {
        m_screenBtn->setToolTip(QString());
        m_shareIndicator->setText("  我在共享屏幕");
        m_shareIndicator->show();
    } else {
        m_screenBtn->setToolTip(userName + " 正在共享屏幕，等对方结束后可以再申请");
        m_shareIndicator->setText("  " + userName + " 正在共享");
        m_shareIndicator->show();
    }
}

void MainWindow::onSendMessage() {
    QString msg = m_msgEdit->text().trimmed();
    if (msg.isEmpty() || m_currentRoom == 0) return;
    m_signaling->broadcast(msg);
    m_msgEdit->clear();
}

// ========== 小窗视角切换 ==========

void MainWindow::onSwitchLocalView() {
    m_localViewMode = (m_localViewMode + 1) % 2;
    if (m_localViewMode == 0) {
        // 显示本地摄像头
        m_switchViewBtn->setText("切换: 本地摄像头");
        if (!m_lastLocalFrame.isNull()) {
            m_localVideo->showFrame(m_lastLocalFrame);
        } else {
            m_localVideo->setText("本地画面未开启");
            m_localVideo->setPixmap(QPixmap());
        }
    } else {
        // 显示远端视频
        m_switchViewBtn->setText("切换: 远端视频");
        if (!m_lastRemoteFrame.isNull()) {
            m_localVideo->showFrame(m_lastRemoteFrame);
        } else {
            m_localVideo->setText("远端画面未开启");
            m_localVideo->setPixmap(QPixmap());
        }
    }
}

// ========== 教师端大窗预览模式 ==========
void MainWindow::onTeacherPreviewModeChanged(int index) {
    m_teacherPreviewMode = index;
    updateMainVideo();
}

// ========== 大窗显示逻辑（核心） ==========

// 大窗当前应当显示哪一帧。updateMainVideo() 与全屏窗口共用这一套判断，
// 保证"全屏显示的"和"大窗显示的"永远是同一路流，不会选帧不一致。
QImage MainWindow::currentMainFrame() const {
    if (!m_inCall) return QImage();

    if (m_isTeacher) {
        if (m_teacherPreviewMode == 1) {   // 预览屏幕共享
            // 主窗口没能排除出采集时不做本机预览：任何"显示采集结果"的窗口
            // 都会被自己拍到，必然递归缩小。宁可没有预览，也不能把学生端画面搞坏。
            if (!m_captureExclusionOk) return QImage();
            return (m_screenSharing && !m_lastScreenFrame.isNull())
                       ? m_lastScreenFrame : QImage();
        }
        if (m_teacherPreviewMode == 2) {   // 预览摄像头
            return m_lastLocalFrame;
        }
        return QImage();                   // 模式 0：不预览
    }

    // 学生端：屏幕共享优先，其次教师摄像头
    if (!m_lastScreenFrame.isNull()) return m_lastScreenFrame;
    return m_lastRemoteFrame;
}

void MainWindow::updateMainVideo() {
    if (!m_inCall) return;

    if (m_isTeacher) {
        // === 教师端大窗逻辑 ===
        switch (m_teacherPreviewMode) {
        case 1: // 预览屏幕共享
            if (!m_captureExclusionOk) {
                m_remoteVideo->setText("共享中（本机不预览）\n系统不支持把本窗口排除出采集");
                m_remoteVideo->setPixmap(QPixmap());
            } else if (m_screenSharing && !m_lastScreenFrame.isNull()) {
                m_remoteVideo->showFrame(m_lastScreenFrame);
            } else if (m_screenSharing) {
                m_remoteVideo->setText("正在采集屏幕...");
                m_remoteVideo->setPixmap(QPixmap());
            } else {
                m_remoteVideo->setText("屏幕共享未开启");
                m_remoteVideo->setPixmap(QPixmap());
            }
            break;
        case 2: // 预览摄像头
            if (!m_lastLocalFrame.isNull()) {
                m_remoteVideo->showFrame(m_lastLocalFrame);
            } else {
                m_remoteVideo->setText("摄像头未开启");
                m_remoteVideo->setPixmap(QPixmap());
            }
            break;
        default: // 0 = 不预览
            m_remoteVideo->setText("教师端 - 等待学生加入");
            m_remoteVideo->setPixmap(QPixmap());
            break;
        }
    } else {
        // === 学生端大窗逻辑 ===
        // 大窗优先显示屏幕共享，无屏幕共享时显示摄像头
        if (!m_lastScreenFrame.isNull()) {
            m_remoteVideo->showFrame(m_lastScreenFrame);
        } else if (!m_lastRemoteFrame.isNull()) {
            m_remoteVideo->showFrame(m_lastRemoteFrame);
        } else {
            // 空态文案与大窗初始文案保持一致（"等待远端视频..." + 原因）
            m_remoteVideo->setText("<div style='font-size:15px;'>等待远端视频...</div>"
                       "<div style='font-size:12px;color:#8b95a3;'>教师尚未开始推流</div>");
        }
    }

    // 全屏窗口跟随大窗持续刷新。
    // 原实现只在"进入全屏"那一刻喂一帧，之后再也不更新，全屏画面是冻结的
    // —— 表现成"卡住/花屏"，实际是那张静态图被放大后的样子。
    if (m_screenShareFullScreen) {
        QImage frame = currentMainFrame();
        if (!frame.isNull()) {
            m_fullScreenWidget->showImage(frame);
        }
    }
}

// ========== 全屏控制 ==========

void MainWindow::onToggleFullScreen() {
    if (m_screenShareFullScreen) {
        exitScreenShareFullScreen();
    } else {
        enterScreenShareFullScreen();
    }
}

void MainWindow::enterScreenShareFullScreen() {
    if (m_screenShareFullScreen) return;

    // 取原始解码帧，而不是 m_remoteVideo->pixmap()。
    // 后者是已经按小窗尺寸缩过的位图，放大到全屏就是二次缩放（模糊/马赛克）；
    // 而且大窗处于"等待视频..."文字态时 pixmap 为空，原代码会直接 return，
    // 点了全屏毫无反应。
    QImage frame = currentMainFrame();
    if (frame.isNull()) return;

    m_screenShareFullScreen = true;
    m_fullScreenBtn->setText("退出全屏");

    m_fullScreenWidget->showFullScreen();

    // === 防自我捕获：把全屏窗口从屏幕采集里剔除 ===
    // ScreenCapturer 用 grabWindow(0) 抓整屏，全屏窗口若被拍进去，
    // 每帧都含上一帧的画面，按 1040/1080≈0.963 递减，几秒内塌成一个点
    // （教师端"缩小到没有"、学生端"上下往中间挤压"都是这一条）。
    m_capturePausedForPreview = false;
    if (!setWindowCaptureExclusion(m_fullScreenWidget, true)) {
        // 系统不支持时退回"暂停采集"：宁可冻结，也不能递归缩小
        m_screenCapturer->stopCapture();
        m_capturePausedForPreview = true;
        m_fullScreenWidget->showNotice(
            "当前系统不支持把预览窗口排除出屏幕采集，已暂停采集以避免画面递归缩小");
    }

    m_fullScreenWidget->showImage(frame);
}

void MainWindow::exitScreenShareFullScreen() {
    if (!m_screenShareFullScreen) return;
    m_screenShareFullScreen = false;
    m_fullScreenBtn->setText("全屏");
    m_fullScreenWidget->hide();
    setWindowCaptureExclusion(m_fullScreenWidget, false);   // 恢复该窗口的正常截图属性
    resumeCaptureAfterPreview();
}

void MainWindow::resumeCaptureAfterPreview() {
    if (!m_capturePausedForPreview) return;
    m_capturePausedForPreview = false;
    if (m_inCall && m_screenSharing) {
        m_screenCapturer->startCapture();
    }
}

void MainWindow::onFullScreenClosed() {
    m_screenShareFullScreen = false;
    m_fullScreenBtn->setText("全屏");
    resumeCaptureAfterPreview();
}

// ========== 媒体处理 ==========

void MainWindow::startMedia() {
    // 初始化解码器（两端都需要）
    m_videoDecoder->init();

    // 绑定随机UDP端口用于接收中继数据，绑定成功后注册到服务器
    bool bindOk = m_rtpReceiver->bind(0);  // 0 = 系统分配随机端口
    quint16 localRtpPort = m_rtpReceiver->getBoundPort();
    qDebug() << "[Media] startMedia() isTeacher=" << m_isTeacher
             << " RTP bind=" << bindOk << " localPort=" << localRtpPort;

    if (bindOk && localRtpPort > 0) {
        // 注册本地RTP接收端口到服务器中继
        m_signaling->registerRtp(localRtpPort);
        qDebug() << "[Media] 已注册RTP端口" << localRtpPort << "到服务器";
    }

    if (m_isTeacher) {
        // === 教师端：采集 + 发送 ===
        // 摄像头编码参数由画质档位决定，屏幕共享固定 1280x720@10（不参与档位）
        const QualityPreset &qp = kQualityPresets[m_qualityLevel];
        m_videoEncoder->init(qp.width, qp.height, qp.fps, qp.bitrate, false);
        m_screenEncoder->init(1280, 720, 10, 1500000, true);
        if (m_micOn) m_audioRecorder->startRecording();
        // RTP发送目标将在 onRtpRegistered 中设置，摄像头也将延迟到那时启动
        m_statusLabel->setText("教师端 - 采集中");
        applyTone(m_statusLabel, QStringLiteral("success"));
    } else {
        // === 学生端：接收 + 播放 ===
        m_audioPlayer->init();
        m_screenDecoder->init();
        qDebug() << "[Media] 学生端已初始化解码器和音频播放器";
        m_statusLabel->setText("学生端 - 接收中");
        applyTone(m_statusLabel, QStringLiteral("warning"));
    }

    // 小窗初始显示模式
    m_localViewMode = 0;
    m_switchViewBtn->setText("切换: 本地摄像头");
    m_teacherPreviewMode = 0;

    updateMainVideo();
}

void MainWindow::applyQualityToCamera()
{
    const QualityPreset &p = kQualityPresets[m_qualityLevel];
    m_cameraCapturer->setTargetResolution(p.width, p.height);
    m_cameraCapturer->setMaxFrameRate(p.fps);
}

void MainWindow::applyQualityPreset(int level)
{
    if (level < 0 || level >= kQualityPresetCount) return;
    m_qualityLevel = level;

    const QualityPreset &p = kQualityPresets[level];

    // 还没进房：只记住选择，startMedia() 会按这个档位初始化编码器
    if (!m_isTeacher || !m_inCall) {
        return;
    }

    // 1) 重建编码器。
    // VideoEncoder 没有运行中的 setter，改分辨率/帧率/码率只能 release + init。
    // init() 会把 m_pts 归零，但 RTP 时间戳由 RtpSender 内部累加
    // （RtpSender.cpp:172 `timestamp += VIDEO_TIMESTAMP_INC`），不受影响。
    // 新编码器的第一个 IDR 会带新的 SPS/PPS（repeat-headers=1，见 VideoEncoder.cpp:164），
    // 学生端 FFmpeg 能从码流里自行适配分辨率变化，不需要额外信令。
    m_videoEncoder->release();
    if (!m_videoEncoder->init(p.width, p.height, p.fps, p.bitrate, false)) {
        qCritical() << "[Quality] 编码器重建失败:" << p.label;
        m_statusLabel->setText("画质切换失败：编码器初始化错误");
        applyTone(m_statusLabel, QStringLiteral("danger"));
        return;
    }

    // 2) 采集端跟上同一分辨率/帧率。
    // 不跟的话 CameraCapturer 会先按旧目标缩一次、编码器再缩一次，
    // 每帧多两次缩放；且 KeepAspectRatio 与 IgnoreAspectRatio 不一致时画面会被拉伸。
    applyQualityToCamera();

    // 3) 摄像头正在采集：重新协商格式，否则驱动仍按旧分辨率出帧
    if (m_cameraOn && m_cameraCapturer->isCapturing()) {
        m_cameraCapturer->restartCapture();
    }

    m_statusLabel->setText(QString("教师端 - 画质: %1").arg(QString::fromUtf8(p.label)));
    applyTone(m_statusLabel, QStringLiteral("success"));
    qDebug() << "[Quality] 已切换档位:" << p.label
             << p.width << "x" << p.height << "@" << p.fps
             << "bitrate:" << p.bitrate;
}

void MainWindow::onEffectChanged(int index)
{
    if (index < 0 || index >= VideoEffects::Count) return;
    m_effect = VideoEffects::Type(index);

    // 只有真的选了特效才露出强度条：None 时它不起任何作用，占着顶栏反而更让人迷糊
    const bool hasEffect = (m_effect != VideoEffects::None);
    m_effectStrength->setVisible(hasEffect && m_effectCombo->isVisible());
    if (hasEffect) {
        // 换特效回到满强度。否则上次把强度调到 30% 后，换个新特效会觉得"怎么很弱"
        m_effectStrength->setValue(100);
    }

    // 特效在 onCameraFrameCaptured 里逐帧处理，切换本身不需要重建编码器、
    // 也不影响屏幕共享链路，所以这里只更新状态，下一帧采集自动生效。
    const QString name = QString::fromUtf8(VideoEffects::displayName(m_effect));

    if (m_effect == VideoEffects::None) {
        m_statusLabel->setText(QString("教师端 - 画质: %1　特效: 关闭")
                                   .arg(QString::fromUtf8(kQualityPresets[m_qualityLevel].label)));
    } else if (!m_cameraOn) {
        m_statusLabel->setText(QString("教师端 - 特效: %1（摄像头未开，开启后生效）").arg(name));
    } else {
        // 学生端看到的就是这个效果（教师端推流前处理，不是在显示层叠加），
        // 所以这里不是"预览特效"，而是真正发送出去的画面。
        m_statusLabel->setText(QString("教师端 - 特效: %1（强度 %2%，已随视频流发送给学生）")
                                   .arg(name)
                                   .arg(m_effectStrength->value()));
    }
    applyTone(m_statusLabel, QStringLiteral("success"));

    qDebug() << "[Effect] 已切换特效:" << name;
}

void MainWindow::onEffectStrengthChanged(int value)
{
    if (m_effect == VideoEffects::None) return;

    const QString name = QString::fromUtf8(VideoEffects::displayName(m_effect));
    m_statusLabel->setText(QString("教师端 - 特效: %1（强度 %2%）")
                               .arg(name)
                               .arg(value));
    applyTone(m_statusLabel, QStringLiteral("success"));

    // 拖动过程中每格都会打一行，日志量大但能对上"卡在哪一档"，调试期留着有用
    qDebug() << "[Effect] 强度:" << value << "%";
}

void MainWindow::stopMedia() {
    m_capturePausedForPreview = false;
    m_captureExclusionOk = false;
    setWindowCaptureExclusion(this, false);
    setWindowCaptureExclusion(m_fullScreenWidget, false);
    m_cameraCapturer->stopCapture();
    m_screenEncoder->release();
    m_screenDecoder->release();
    m_audioRecorder->stopRecording();
    m_screenCapturer->stopCapture();
    m_rtpReceiver->close();
    m_videoEncoder->release();
    m_localVideo->clear();
    m_localVideo->setText("本地画面未开启");
    m_remoteVideo->clear();
    m_remoteVideo->setText("<div style='font-size:15px;'>等待远端视频...</div>"
                       "<div style='font-size:12px;color:#8b95a3;'>教师尚未开始推流</div>");

    // 清除帧缓存
    m_lastRemoteFrame = QImage();
    m_lastLocalFrame = QImage();
    m_lastScreenFrame = QImage();

    // 重置按钮状态
    if (m_screenSharing) {
        m_screenSharing = false;
        m_screenBtn->setText("屏幕共享");
        setToggleState(m_screenBtn, QStringLiteral("on"));
        m_shareIndicator->hide();
    }
    m_cameraOn = true;
    m_cameraBtn->setText("摄像头 开");
    setToggleState(m_cameraBtn, QStringLiteral("on"));
    m_micOn = true;
    m_micBtn->setText("麦克风 开");
    setToggleState(m_micBtn, QStringLiteral("on"));
}

void MainWindow::updateMediaTarget() {
    QString server = m_serverEdit->text().trimmed().split(':').first();
    m_rtpSender->setDestination(server, m_rtpPort);
}

void MainWindow::onLocalVideoEncoded(const QByteArray &data, qint64 pts) {
    Q_UNUSED(pts);
    if (m_inCall && (m_cameraOn || m_screenSharing)) {
        m_rtpSender->sendVideoData(data);
        static int logCount = 0;
        if (++logCount <= 3) qDebug() << "[教师] 发送RTP视频数据:" << data.size() << "bytes";
    }
}

void MainWindow::onRemoteVideoReceived(const QByteArray &data) {
    static int logCount = 0;
    if (++logCount <= 3) qDebug() << "[接收] 收到RTP视频数据:" << data.size() << "bytes";

    QImage img = m_videoDecoder->decode(data);
    if (!img.isNull()) {
        // 缓存远端帧
        m_lastRemoteFrame = img;
        if (logCount <= 3) qDebug() << "[接收] 解码成功:" << img.width() << "x" << img.height();

        // 每解出一帧就刷新大窗：
        // 学生端由 updateMainVideo() 决定显示屏幕共享还是摄像头，
        // 不打这通调用的话大窗只在进房时刷一次，之后永远停在"等待教师视频..."。
        updateMainVideo();

        // 小窗逻辑（学生端）
        if (!m_isTeacher) {
            // 学生端小窗始终显示教师摄像头（PT=96 的视频）
            // 大窗显示屏幕共享由 onRemoteScreenReceived 处理
            m_localVideo->showFrame(img);
        }
    } else {
        if (logCount <= 10) qDebug() << "[接收] 解码失败，数据大小:" << data.size();
    }
}

void MainWindow::onLocalAudioRecorded(const QByteArray &pcm) {
    // 教师端：采集并发送
    if (m_inCall && m_micOn && m_isTeacher) {
        m_rtpSender->sendAudioData(pcm);
        static int logCount = 0;
        if (++logCount <= 3) qDebug() << "[教师] 发送RTP音频数据:" << pcm.size() << "bytes";
    }
}

void MainWindow::onRemoteAudioReceived(const QByteArray &data) {
    // 学生端：接收并播放
    if (m_inCall && !m_isTeacher) {
        m_audioPlayer->playAudio(data);
        static int logCount = 0;
        if (++logCount <= 3) qDebug() << "[学生] 播放RTP音频数据:" << data.size() << "bytes";
    }
}

void MainWindow::onScreenCaptured(const QImage &img) {
    if (!m_screenSharing || img.isNull()) return;

    // 缓存屏幕帧
    m_lastScreenFrame = img;

    // 用独立的屏幕编码器编码，通过 frameEncoded 信号触发 sendScreenData
    m_screenEncoder->encode(img);

    // 教师端：小窗始终显示摄像头（不显示屏幕）
    // 教师端：根据预览模式更新大窗
    if (m_isTeacher) {
        updateMainVideo();
    }
}

// ========== 摄像头采集处理 ==========

void MainWindow::onCameraFrameCaptured(const QImage &img) {
    if (!m_inCall || !m_cameraOn || img.isNull()) return;

    // === 视频特效（OpenCV）===
    // 处理位置很关键：在"编码前"而不是"显示前"。这样本地预览、编码、发送
    // 三者看到的是同一份画面，学生端收到的就是真实效果，不存在
    // "自己看到特效但对方看到原图"的错位。
    // 屏幕共享走 onScreenCaptured 另一条链路，天然不受影响——屏幕上的文字
    // 必须保持清晰，任何滤波都会损伤笔画边缘，直接影响学生看板书。
    QImage effectFrame;
    const QImage *frame = &img;
    // 强度 0 直接跳过：省掉一次整帧拷贝和两次颜色空间转换
    if (m_effect != VideoEffects::None && m_effectStrength->value() > 0) {
        effectFrame = img;                     // 隐式共享，apply 内 bits() 才触发 detach
        VideoEffects::apply(effectFrame, m_effect, m_effectStrength->value());
        frame = &effectFrame;
    }

    // 缓存本地帧（带特效，供大窗预览与全屏共用同一份画面）
    m_lastLocalFrame = *frame;

    // 本地预览显示在左下角小窗（教师端，仅在小窗模式=本地时）
    if (m_isTeacher && m_localViewMode == 0) {
        m_localVideo->showFrame(*frame);
    }

    // 编码发送（frameEncoded 信号会自动触发 onLocalVideoEncoded 发送 RTP）
    m_videoEncoder->encode(*frame);

    // 教师端：根据预览模式更新大窗
    if (m_isTeacher) {
        updateMainVideo();
    }
}

void MainWindow::onCameraError(const QString &errorMsg) {
    qWarning() << "[摄像头] 错误:" << errorMsg;
    if (m_stacked->currentIndex() == 1) {
        m_chatList->append(QString("<span style='color:#e74c3c;'>[摄像头错误] %1</span>").arg(errorMsg));
    }
    m_cameraOn = false;
    m_cameraBtn->setText("摄像头 关");
    setToggleState(m_cameraBtn, QStringLiteral("off"));
}

// ========== 屏幕共享视频接收 ==========

void MainWindow::onRemoteScreenReceived(const QByteArray &data) {
    static int logCount = 0;
    if (++logCount <= 3) qDebug() << "[接收] 收到RTP屏幕数据:" << data.size() << "bytes";

    QImage img = m_screenDecoder->decode(data);
    if (!img.isNull()) {
        m_lastScreenFrame = img;
        if (logCount <= 3) qDebug() << "[接收] 屏幕解码成功:" << img.width() << "x" << img.height();

        // 大窗显示屏幕共享
        m_remoteVideo->showFrame(img);

        // 全屏同步
        if (m_screenShareFullScreen && m_fullScreenWidget->isVisible()) {
            m_fullScreenWidget->showImage(img);
        }
    } else {
        if (logCount <= 10) qDebug() << "[接收] 屏幕解码失败，数据大小:" << data.size();
    }
}

// ========== RTP中继注册 ==========

void MainWindow::onRtpRegistered(int relayPort) {
    QString server = m_serverEdit->text().trimmed().split(':').first();
    m_rtpPort = relayPort;
    m_rtpSender->setDestination(server, relayPort);
    qDebug() << "[Media] RTP中继已注册，发送目标:" << server << relayPort;

    // 教师端：发送目标就绪后启动摄像头采集
    if (m_isTeacher && m_cameraOn && !m_cameraCapturer->isCapturing()) {
        applyQualityToCamera();
        m_cameraCapturer->startCapture();
        qDebug() << "[Media] 教师端摄像头采集已启动（RTP就绪后）";
    }
}

