/**
 * @file    SignalingClient.h
 * @brief   信令客户端模块 - TCP信令连接与消息收发
 * @author  heqingde (911683831@qq.com)
 * @date    2025-07-19
 */
#pragma once

#include <QObject>
#include <QTcpSocket>
#include <QTimer>
#include <QString>
#include <QVector>
#include <QPair>
#include "../common/protocol.h"

/**
 * TCP信令客户端
 *
 * 基于Qt5 QTcpSocket实现，负责与信令服务器的所有交互。
 * 消息格式为JSON文本，以换行符\n分隔（参见 protocol.h）。
 * 后台自动接收并解析消息，通过Qt信号槽机制分发给UI层。
 */

class SignalingClient : public QObject {
    Q_OBJECT

public:
    explicit SignalingClient(QObject *parent = nullptr);
    ~SignalingClient();

    // ==================== 连接管理 ====================

    /**
     * 连接到信令服务器
     * @param host 服务器地址
     * @param port 服务器端口，默认8888
     */
    void connectToServer(const QString &host, quint16 port = 8888);

    /**
     * 断开与服务器的连接
     */
    void disconnectFromServer();

    /**
     * 是否已连接
     */
    bool isConnected() const;

    // ==================== 用户操作 ====================

    /**
     * 注册请求
     * @param username 用户名
     * @param passwordHash 密码哈希值
     */
    void registerUser(const QString &username, const QString &passwordHash);

    /**
     * 登录请求
     * @param username 用户名
     * @param passwordHash 密码哈希值
     */
    void login(const QString &username, const QString &passwordHash);

    /**
     * 注销请求
     */
    void logout();

    // ==================== 房间操作 ====================

    /**
     * 创建房间
     * @param roomName 房间名称
     */
    void createRoom(const QString &roomName);

    /**
     * 加入房间
     * @param roomId 房间ID
     */
    void joinRoom(int roomId);

    /**
     * 离开房间
     * @param roomId 房间ID
     */
    void leaveRoom(int roomId);

    // ==================== 广播操作 ====================

    /**
     * 发送广播消息到当前房间
     * @param content 消息内容
     */
    void broadcast(const QString &content);

    /**
     * 请求开始/结束屏幕共享（共享接力：同一时刻只允许一人，由服务端仲裁）
     */
    void shareScreen(bool start);

    // ==================== 列表操作 ====================

    /**
     * 请求房间列表
     */
    void requestRoomList();

    // ==================== RTP注册 ====================

    /**
     * 注册RTP接收端口到服务器
     * @param rtpPort 本地RTP接收端口
     */
    void registerRtp(int rtpPort);

    // ==================== 辅助操作 ====================

    /**
     * 获取当前会话Token
     */
    QString getToken() const { return m_token; }

    /**
     * 获取当前用户ID
     */
    int getUserId() const { return m_userId; }

    /**
     * 获取当前房间ID
     */
    int getCurrentRoomId() const { return m_currentRoomId; }

signals:
    // ==================== 响应信号 ====================

    /**
     * 登录结果信号
     * @param code 响应码，0为成功
     * @param userId 用户ID
     * @param token 会话令牌
     */
    // reason 是服务端给出的失败原因（error_msg）。之前只传 code，
    // 界面上只能显示"登录失败 code=5"，用户看不懂到底哪里错了。
    void loginResult(int code, int userId, const QString &token, const QString &reason);

    /**
     * 注册结果信号
     * @param code 响应码，0为成功
     * @param msg 响应描述
     */
    void registerResult(int code, const QString &msg);

    /**
     * 房间创建成功信号
     * @param roomId 房间ID
     * @param roomName 房间名称
     */
    void roomCreated(int roomId, const QString &roomName);

    /**
     * 加入房间成功信号
     * @param roomId 房间ID
     * @param rtpPort RTP端口
     * @param rtpHost RTP地址
     */
    void roomJoined(int roomId, int rtpPort, const QString &rtpHost);

    /**
     * 有新用户加入房间信号
     * @param userId 用户ID
     * @param username 用户名
     */
    void userJoined(int userId, const QString &username);

    /**
     * 有用户离开房间信号
     * @param userId 用户ID
     * @param username 用户名
     */
    void userLeft(int userId, const QString &username);

    /**
     * 房间用户列表更新信号
     * @param roomId 房间ID
     * @param userList 用户列表 (userId, username)
     */
    void roomUsers(int roomId, const QList<QPair<int, QString>> &userList);

    /**
     * 收到广播消息信号
     * @param from 发送者
     * @param msg 消息内容
     */
    void broadcastMsg(const QString &from, const QString &msg);

    /**
     * 房间内屏幕共享状态变化
     * @param userId 当前共享者 user_id，0 表示无人共享
     * @param userName 当前共享者用户名
     */
    void shareState(int userId, const QString &userName);

    /**
     * 房间列表信号
     * @param rooms 房间信息列表 "roomId:roomName(N人)" 格式
     */
    void roomListReceived(const QStringList &rooms);

    /**
     * 错误消息信号
     * @param msg 错误描述
     */
    void errorMsg(const QString &msg);

    /**
     * 断开连接信号（兼容别名）
     */
    void disconnected();

    /**
     * 连接状态变化信号
     * @param connected 是否已连接
     */
    void connectionChanged(bool connected);

    /**
     * 心跳超时信号（服务器未响应）
     */
    void heartbeatTimeout();

    /**
     * RTP注册结果信号
     * @param relayPort 服务器中继端口
     */
    void rtpRegistered(int relayPort);

private slots:
    /**
     * TCP socket已连接槽函数
     */
    void onConnected();

    /**
     * TCP socket断开连接槽函数
     */
    void onDisconnected();

    /**
     * TCP readyRead槽函数，接收并处理数据
     */
    void onReadyRead();

    /**
     * TCP错误槽函数
     */
    void onSocketError(QAbstractSocket::SocketError error);

    /**
     * 心跳定时器触发槽函数
     */
    void onHeartbeat();

private:
    /**
     * 发送ProtocolMessage到服务器
     */
    void sendMessage(const ProtocolMessage &msg);

    /**
     * 处理接收到的消息，解析后发射对应信号
     */
    void handleReceivedMessage(const ProtocolMessage &msg);

    // ==================== 成员变量 ====================

    QTcpSocket *m_socket;           // TCP套接字
    QTimer *m_heartbeatTimer;      // 心跳定时器
    QByteArray m_readBuffer;       // 读缓冲区，用于累积TCP数据流

    QString m_token;               // 当前会话令牌
    int m_userId;                  // 当前用户ID
    int m_currentRoomId;           // 当前所在房间ID
    int m_heartbeatMissCount;      // 心跳丢失计数

    static const int HEARTBEAT_INTERVAL = 5000;   // 心跳间隔（毫秒）
    static const int HEARTBEAT_MAX_MISS = 3;       // 最大心跳丢失次数
    static const int RECV_BUFFER_SIZE = 65536;     // 接收缓冲区大小
};

