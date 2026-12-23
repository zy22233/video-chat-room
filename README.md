# 多人音视频会议系统（Qt 6 客户端 + Linux C++ epoll Reactor 服务端）

基于 **Qt 6 + FFmpeg + OpenCV** 的多人音视频会议系统：Qt 客户端负责音视频采集、H.264 编解码、RTP 收发与界面；Linux 服务端用 **C++17 手写单线程 epoll Reactor**，负责房间/账号信令（TCP 8888，逐行 JSON）与 RTP 媒体包中继（UDP 10001），不转码、不解码。

## 功能特性

- **账号与房间**：注册 / 登录（账号落盘 `users.txt`）、房间列表、建房 / 进房 / 离房、房主转移、空房自动回收、在线成员与聊天消息转发
- **信令协议**：TCP 8888，一行一条 JSON，12 类请求（注册、登录、建房、进房、RTP 注册、SDP 协商、心跳、离房、广播、屏幕共享、退出、房间列表）；手写 `ProtocolMessage` 序列化（仅输出非空字段）
- **音视频链路**：FFmpeg 采集 → **libx264** 实时编码（zerolatency、无 B 帧、GOP = fps，四档画质 480p@15 ~ 1440p@25）→ 自研 **12 字节 RTP 头** + 1400 字节分片 + Marker 帧尾 → 服务端 UDP 中继 → 接收端 **SSRC 分桶重组**、seq 丢包检测 → FFmpeg 解码显示
- **屏幕共享与特效**：屏幕/摄像头采集切换；服务端仲裁同一时刻仅一人共享（冲突返回占用者）；**OpenCV** 实时视频特效：灰度 / 二值化 / 美颜 / 反色 / 浮雕（强度 0–100%，不作用于屏幕共享）
- **会话加固**：读缓冲上限防 OOM；`shared_ptr` + `shared_from_this()` 防会话自析构悬空；断连 / 离房先取成员快照；5 s 心跳、3 次无响应判为断线；畸形报文强制推进游标防死循环

## 架构

```
  客户端 A（Qt 6 Widgets）                服务端（C++17 / Linux）              客户端 B
 ┌───────────────────┐    TCP 8888   ┌─────────────────────────┐   TCP 8888   ┌───────────────────┐
 │ 界面 / 房间 / 聊天 │ ── JSON 信令 ─► │ epoll Reactor（单线程）  │ ── JSON 信令 ─► │ 界面 / 房间 / 聊天 │
 │ FFmpeg / OpenCV   │               │ Acceptor / TcpConnection │               │ FFmpeg / OpenCV   │
 │ SignallingClient  │               │ ClientSession / Room     │               │ SignallingClient  │
 │ RtpSender/Receiver│ ◄── UDP 10001 ─┤ UdpRelay（按房间转发）   ├─ UDP 10001 ─► │ RtpSender/Receiver│
 └───────────────────┘   RTP 音视频   └─────────────────────────┘   RTP 音视频   └───────────────────┘
```

| 通道 | 协议 | 端口 | 说明 |
|---|---|---|---|
| 信令 | TCP | 8888 | 一行一条 JSON（`\n` 分帧），逐条应答 |
| 媒体 | UDP | 10001 | 服务端按房间原样转发 RTP 包（不解码、不转码） |

## 技术栈

| 层 | 技术 |
|---|---|
| 服务端 | C++17、epoll（水平触发）、POSIX socket、GNU Make，零第三方依赖 |
| 客户端 | Qt 6.12 Widgets / Network / Multimedia（MinGW 64-bit） |
| 音视频 | FFmpeg 7.1.1（libx264 编码、解码、采集）、OpenCV 4.5.2（特效）、自研 RTP 封包 / 重组 |
| 平台 | 服务端 Linux（WSL 可编译）；客户端 Windows（Qt 6 MinGW） |

## 目录结构

```
.
├── server/                       服务端（C++17，Linux / WSL）
│   ├── Makefile
│   ├── main.cpp                  组件装配：UserStore / SessionManager / RoomManager / Dispatcher / Acceptor / UdpRelay
│   ├── core/                     EventLoop（epoll）、Acceptor、TcpConnection、IEventHandler
│   ├── session/                  ClientSession（用户态、读缓冲按行切包）、SessionManager
│   ├── room/                     Room、RoomManager（成员、房主、屏幕共享仲裁）
│   ├── protocol/                 MessageDispatcher：type → lambda 分发，12 类 handler
│   ├── data/                     UserStore：users.txt 账号加载 / 注册落盘
│   ├── media/                    UdpRelay：UDP RTP 中继
│   ├── common/                   ProtocolMessage JSON 序列化 / 反序列化
│   └── utils/                    Logger
└── client/                       Qt 6 客户端（qmake）
    ├── videomeeting.pro
    ├── src/                      MainWindow：登录、房间列表、成员、聊天、采集与共享开关
    ├── network/                  SignalingClient（TCP 信令 / 心跳）、RtpSender、RtpReceiver（重组）
    ├── media/                    VideoEncoder / VideoDecoder / CameraCapturer / ScreenCapturer / Audio* / VideoEffect
    └── common/                   与服务端同构的 ProtocolMessage
```

## 构建与运行

### 服务端（Linux / WSL）

```bash
cd server
make
./server                 # 监听 TCP 8888 + UDP 10001；首次运行自动生成 users.txt
```

> 依赖 `<sys/epoll.h>`，只能在 Linux 或 WSL 下编译，Windows 原生工具链（MinGW / MSVC）不支持。

### 客户端（Windows + Qt 6）

前置：Qt 6.12（含 Widgets、Network、Multimedia，MinGW 64-bit）、FFmpeg 7.1.1 开发库、OpenCV 4.5.2（core + imgproc）。

1. 打开 `client/videomeeting.pro`，把 `FFMPEG_ROOT`、`OPENCV_ROOT` 改成本机路径（Linux 下自动走 `pkg-config`）。
2. 构建运行：

```bash
cd client
qmake videomeeting.pro
mingw32-make -j8
```

启动客户端后填服务端地址（本机联调 `127.0.0.1:8888`），注册 / 登录后即可建房、进房、开摄像头或共享屏幕。

## 信令协议（摘要）

请求（客户端 → 服务端）：

| `type` | 说明 | `type` | 说明 |
|---|---|---|---|
| `register` | 注册账号 | `leave_room` | 离开房间 |
| `login` | 登录 | `broadcast` | 聊天消息 |
| `create_room` | 创建房间 | `share_screen` | 屏幕共享申请 / 结束 |
| `join_room` | 加入房间 | `heartbeat` | 心跳（5 s） |
| `register_rtp` | 上报 RTP 接收地址 / 端口 | `quit` | 退出 |
| `sdp_offer` | SDP 协商 | `list_rooms` | 房间列表 |

响应：`login_resp`、`create_room_resp`、`join_room_resp`、`register_rtp_resp`、`room_users`、`user_joined`、`user_left`、`broadcast_resp`、`room_list_resp`、`heartbeat_resp`、`error` 等。

RTP（UDP 10001）头部 12 字节，通过 PT / SSRC 区分视频、屏幕与音频；大帧按 1400 字节分片，末片置 Marker；接收端按 SSRC 分桶重组帧。

## 说明

- 服务端为单线程 Reactor，所有会话与房间状态在内存中，只有账号通过 `users.txt` 持久化。
- 媒体中继按会话的 RTP 地址转发，不做混流 / 转发策略优化；服务端不需要 FFmpeg 依赖。
- 客户端摄像头与屏幕采集基于 Qt 6 / FFmpeg，视频特效由 OpenCV 完成。

