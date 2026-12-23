/**
 * @file    SignalingClient.cpp
 * @brief   信令客户端模块实现 - JSON信令解析与信号发射
 * @author  heqingde (911683831@qq.com)
 * @date    2025-07-19
 */
#include "SignalingClient.h"
#include <QDebug>

// ==================== 构造/析构 ====================

SignalingClient::SignalingClient(QObject *parent)
    : QObject(parent)
    , m_socket(new QTcpSocket(this))
    , m_heartbeatTimer(new QTimer(this))
    , m_userId(0)
    , m_currentRoomId(0)
    , m_heartbeatMissCount(0)
{
    // 设置接收缓冲区大小
    m_socket->setSocketOption(QAbstractSocket::ReceiveBufferSizeSocketOption, RECV_BUFFER_SIZE);

    // 连接TCP socket信号
    connect(m_socket, &QTcpSocket::connected, this, &SignalingClient::onConnected);
    connect(m_socket, &QTcpSocket::disconnected, this, &SignalingClient::onDisconnected);
    connect(m_socket, &QTcpSocket::readyRead, this, &SignalingClient::onReadyRead);
    connect(m_socket, static_cast<void (QTcpSocket::*)(QAbstractSocket::SocketError)>(&QTcpSocket::errorOccurred),
            this, &SignalingClient::onSocketError);

    // 心跳定时器：每5秒发送一次心跳
    connect(m_heartbeatTimer, &QTimer::timeout, this, &SignalingClient::onHeartbeat);
}

SignalingClient::~SignalingClient()
{
    // 停止心跳定时器
    m_heartbeatTimer->stop();

    // 断开连接
    if (m_socket->state() != QAbstractSocket::UnconnectedState) {
        m_socket->disconnectFromHost();
    }
}

// ==================== 连接管理 ====================

void SignalingClient::connectToServer(const QString &host, quint16 port)
{
    // 清空读缓冲区
    m_readBuffer.clear();

    // 重置状态
    m_token.clear();
    m_userId = 0;
    m_currentRoomId = 0;
    m_heartbeatMissCount = 0;

    // 发起TCP连接
    qDebug() << "正在连接信令服务器:" << host << port;
    m_socket->connectToHost(host, port);
}

void SignalingClient::disconnectFromServer()
{
    // 先发送注销请求
    if (!m_token.isEmpty()) {
        logout();
    }

    // 停止心跳
    m_heartbeatTimer->stop();

    // 断开TCP连接
    m_socket->disconnectFromHost();
}

bool SignalingClient::isConnected() const
{
    return m_socket->state() == QAbstractSocket::ConnectedState;
}

// ==================== 用户操作 ====================

void SignalingClient::registerUser(const QString &username, const QString &passwordHash)
{
    // 构建注册请求
    // protocol.h 中没有专门的注册请求工厂方法，使用 login 类型的变体
    // 实际注册使用 register 类型
    ProtocolMessage msg;
    msg.type = "register";
    msg.username = username.toStdString();
    msg.password_hash = passwordHash.toStdString();
    sendMessage(msg);
}

void SignalingClient::login(const QString &username, const QString &passwordHash)
{
    // 使用协议工厂方法构建登录请求
    ProtocolMessage msg = ProtocolMessage::loginRequest(
        username.toStdString(),
        passwordHash.toStdString()
    );
    sendMessage(msg);
}

void SignalingClient::logout()
{
    if (m_token.isEmpty()) return;

    // 使用协议工厂方法构建注销请求
    ProtocolMessage msg = ProtocolMessage::logoutRequest(m_token.toStdString());
    sendMessage(msg);

    // 清除本地状态
    m_token.clear();
    m_userId = 0;
    m_currentRoomId = 0;
}

// ==================== 房间操作 ====================

void SignalingClient::createRoom(const QString &roomName)
{
    if (m_token.isEmpty()) {
        emit errorMsg("未登录，无法创建房间");
        return;
    }

    // 使用协议工厂方法构建创建房间请求
    ProtocolMessage msg = ProtocolMessage::createRoomRequest(
        m_token.toStdString(),
        roomName.toStdString()
    );
    sendMessage(msg);
}

void SignalingClient::joinRoom(int roomId)
{
    if (m_token.isEmpty()) {
        emit errorMsg("未登录，无法加入房间");
        return;
    }

    // 使用协议工厂方法构建加入房间请求
    ProtocolMessage msg = ProtocolMessage::joinRoomRequest(
        m_token.toStdString(),
        roomId
    );
    sendMessage(msg);
}

void SignalingClient::leaveRoom(int roomId)
{
    if (m_token.isEmpty()) {
        emit errorMsg("未登录，无法离开房间");
        return;
    }

    // 使用协议工厂方法构建离开房间请求
    ProtocolMessage msg = ProtocolMessage::leaveRoomRequest(
        m_token.toStdString(),
        roomId
    );
    sendMessage(msg);

    // 更新本地状态
    if (m_currentRoomId == roomId) {
        m_currentRoomId = 0;
    }
}

// ==================== 广播操作 ====================

void SignalingClient::shareScreen(bool start)
{
    if (m_token.isEmpty() || m_currentRoomId == 0) {
        emit errorMsg("未加入房间，无法共享屏幕");
        return;
    }
    // 不在这里直接开采集：先问服务端能不能占住这一路。
    // 两个人都直接开的话，中继只有一路输出，接收端会混流花屏。
    ProtocolMessage msg = ProtocolMessage::shareRequest(
        m_token.toStdString(), m_currentRoomId, start);
    sendMessage(msg);
}

void SignalingClient::broadcast(const QString &content)
{
    if (m_token.isEmpty() || m_currentRoomId == 0) {
        emit errorMsg("未加入房间，无法发送广播");
        return;
    }

    // 使用协议工厂方法构建广播消息
    ProtocolMessage msg = ProtocolMessage::broadcastMessage(
        QString::number(m_userId).toStdString(),
        m_currentRoomId,
        content.toStdString()
    );
    sendMessage(msg);
}

// ==================== 列表操作 ====================

void SignalingClient::requestRoomList()
{
    if (m_token.isEmpty()) {
        emit errorMsg("未登录，无法获取房间列表");
        return;
    }

    // 构建房间列表请求
    ProtocolMessage msg;
    msg.type = "list_rooms";
    msg.session_token = m_token.toStdString();
    sendMessage(msg);
}

// ==================== RTP注册 ====================

void SignalingClient::registerRtp(int rtpPort)
{
    if (m_token.isEmpty()) {
        emit errorMsg("未登录，无法注册RTP");
        return;
    }

    ProtocolMessage msg = ProtocolMessage::registerRtpRequest(
        m_token.toStdString(), rtpPort);
    sendMessage(msg);
}

// ==================== 私有方法：发送消息 ====================

void SignalingClient::sendMessage(const ProtocolMessage &msg)
{
    if (!isConnected()) {
        emit errorMsg("未连接到服务器");
        return;
    }

    // 序列化消息并写入TCP socket
    std::string json = msg.serialize();
    QByteArray data(json.c_str(), static_cast<int>(json.size()));
    m_socket->write(data);

    qDebug() << "发送信令消息:" << QString::fromStdString(msg.type);
}

// ==================== 私有方法：处理接收到的消息 ====================

void SignalingClient::handleReceivedMessage(const ProtocolMessage &msg)
{
    qDebug()<<"收到的信息:"<<msg.serialize();
    qDebug() << "收到信令消息:" << QString::fromStdString(msg.type)
             << "code:" << msg.code;

    // 根据消息类型分发处理
    const std::string &type = msg.type;

    // ---------- 登录响应 ----------
    if (type == "login_resp") {
        if (msg.code == 0) {
            // 登录成功，保存token和userId
            m_token = QString::fromStdString(msg.session_token);
            m_userId = msg.user_id;
            emit loginResult(0, msg.user_id, m_token, QString());
        } else {
            // 登录失败：把服务端写的原因一起带给界面，否则只剩一个 code 谁也看不懂
            QString errMsg = QString::fromStdString(msg.error_msg);
            if (errMsg.isEmpty()) {
                errMsg = QString::fromStdString(msg.message);
            }
            emit loginResult(msg.code, 0, "", errMsg);
        }
    }
    // ---------- 注册响应 ----------
    else if (type == "register_resp") {
        // 服务端用 errorResp() 构造注册响应，message 恒为 "error"，
        // 真正的原因（用户名已存在 / 密码为空）在 error_msg 里，所以优先取它。
        QString responseMsg = QString::fromStdString(msg.error_msg);
        if (responseMsg.isEmpty()) {
            responseMsg = QString::fromStdString(msg.message);
        }
        if (responseMsg.isEmpty()) {
            responseMsg = (msg.code == 0) ? "注册成功" : "注册失败";
        }
        emit registerResult(msg.code, responseMsg);
    }
    // ---------- 创建房间响应 ----------
    else if (type == "create_room_resp") {
        if (msg.code == 0) {
            m_currentRoomId = msg.room_id;
            emit roomCreated(msg.room_id, QString::fromStdString(msg.room_name));
        } else {
            emit errorMsg(QString("创建房间失败: %1").arg(QString::fromStdString(msg.error_msg)));
        }
    }
    // ---------- 加入房间响应 ----------
    else if (type == "join_room_resp") {
        if (msg.code == 0) {
            m_currentRoomId = msg.room_id;
            emit roomJoined(msg.room_id, msg.rtp_port,
                            QString::fromStdString(msg.rtp_host));
        } else {
            emit errorMsg(QString("加入房间失败: %1").arg(QString::fromStdString(msg.error_msg)));
        }
    }
    // ---------- 用户加入通知 ----------
    else if (type == "user_joined") {
        emit userJoined(msg.user_id, QString::fromStdString(msg.username));
    }
    // ---------- 用户离开通知 ----------
    else if (type == "user_left") {
        emit userLeft(msg.user_id, QString::fromStdString(msg.username));
    }
    // ---------- 房间用户列表 ----------
    else if (type == "room_users") {
        QList<QPair<int, QString>> userList;
        for (const auto &user : msg.users) {
            userList.append(qMakePair(user.first, QString::fromStdString(user.second)));
        }
        emit roomUsers(msg.room_id, userList);
    }
    // ---------- 屏幕共享状态 ----------
    else if (type == "share_state") {
        emit shareState(msg.sharing_user_id, QString::fromStdString(msg.sharing_user));
    }
    // ---------- 广播消息 ----------
    else if (type == "broadcast") {
        emit broadcastMsg(QString::fromStdString(msg.from),
                          QString::fromStdString(msg.message));
    }
    // ---------- 心跳响应 ----------
    else if (type == "heartbeat_resp") {
        // 收到心跳响应，重置丢失计数
        m_heartbeatMissCount = 0;
    }
    // ---------- 房间列表响应 ----------
    else if (type == "room_list_resp") {
        QStringList rooms;
        for (const auto &r : msg.user_list) {
            rooms.append(QString::fromStdString(r));
        }
        emit roomListReceived(rooms);
    }
    // ---------- RTP注册响应 ----------
    else if (type == "register_rtp_resp") {
        if (msg.code == 0) {
            emit rtpRegistered(msg.relay_port);
        } else {
            emit errorMsg(QString("RTP注册失败: %1").arg(QString::fromStdString(msg.error_msg)));
        }
    }
    // ---------- 错误响应 ----------
    else if (type == "error") {
        QString errMsg = QString::fromStdString(msg.error_msg);
        if (errMsg.isEmpty()) {
            errMsg = QString::fromStdString(msg.message);
        }
        emit errorMsg(errMsg);
    }
    // ---------- 未知消息类型 ----------
    else {
        qDebug() << "未知的消息类型:" << QString::fromStdString(type);
    }
}

// ==================== 私有槽函数 ====================

void SignalingClient::onConnected()
{
    qDebug() << "已连接到信令服务器";
    m_readBuffer.clear();
    m_heartbeatMissCount = 0;

    // 启动心跳定时器
    m_heartbeatTimer->start(HEARTBEAT_INTERVAL);

    emit connectionChanged(true);
}

void SignalingClient::onDisconnected()
{
    qDebug() << "已断开与信令服务器的连接";

    // 停止心跳
    m_heartbeatTimer->stop();

    // 清除状态
    m_readBuffer.clear();
    m_heartbeatMissCount = 0;

    emit connectionChanged(false);
    emit disconnected();
}

void SignalingClient::onReadyRead()
{
    // 将新到达的数据追加到读缓冲区
    m_readBuffer.append(m_socket->readAll());
    qDebug()<<"接收到最初数据:"<<m_readBuffer;

    // 循环提取完整的行消息（以\n分隔）
    while (!m_readBuffer.isEmpty()) {
        int newlinePos = m_readBuffer.indexOf('\n');
        if (newlinePos < 0) {
            // 没有找到完整的行，等待更多数据
            break;
        }

        // 提取一行JSON数据
        QByteArray line = m_readBuffer.left(newlinePos).trimmed();
        m_readBuffer.remove(0, newlinePos + 1);

        if (line.isEmpty()) continue;

        // 反序列化消息
        try {
            std::string jsonStr(line.constData(), line.size());
            ProtocolMessage msg = ProtocolMessage::deserialize(jsonStr);
            handleReceivedMessage(msg);
        } catch (const std::exception &e) {
            qWarning() << "解析消息异常:" << e.what()
                       << "原始数据:" << line;
        }
    }
}

void SignalingClient::onSocketError(QAbstractSocket::SocketError error)
{
    Q_UNUSED(error);

    QString errStr = m_socket->errorString();
    qWarning() << "Socket错误:" << errStr;
    emit errorMsg(errStr);
}

void SignalingClient::onHeartbeat()
{
    if (!isConnected()) {
        m_heartbeatTimer->stop();
        return;
    }

    // 检查心跳是否超时
    if (m_heartbeatMissCount >= HEARTBEAT_MAX_MISS) {
        qWarning() << "心跳超时，断开连接";
        m_heartbeatTimer->stop();
        m_socket->disconnectFromHost();
        emit heartbeatTimeout();
        return;
    }

    // 发送心跳请求
    if (!m_token.isEmpty()) {
        ProtocolMessage msg = ProtocolMessage::heartbeat(m_token.toStdString());
        sendMessage(msg);
        m_heartbeatMissCount++;
    } else {
        // 未登录（还没有 token）：不发心跳，也不参与超时判定。
        // 原实现这里做了 m_heartbeatMissCount++，导致停在登录页 5s×3=15 秒后
        // 被误判为"心跳超时"并强制断开，用户表现为"什么都没干就连不上了"。
        m_heartbeatMissCount = 0;
        return;
    }
}

