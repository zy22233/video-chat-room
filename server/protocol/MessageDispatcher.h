// 【文件作用】消息路由中枢：按 type 查表调用对应处理函数，替代一长串 if-else
/**
 * @file    MessageDispatcher.h
 * @brief   消息分发器（用map替代if-else链，支持扩展）
 * @author  heqingde
 * @date    2025-07-21
 */
#pragma once

#include "../common/protocol.h"
#include <string>
#include <unordered_map>
#include <functional>
#include <memory>

// 前向声明
class ClientSession;
class SessionManager;
class RoomManager;

/**
 * MessageDispatcher 消息分发器
 *
 * 设计模式：命令模式 + 策略模式
 * 用 unordered_map 存储消息类型到处理函数的映射
 * 替代原来的长 if-else 链，便于扩展和维护
 */
class MessageDispatcher {
public:
    // 处理函数签名：谁发的 + 消息内容
    using HandlerFunc = std::function<void(std::shared_ptr<ClientSession>,
                                            const ProtocolMessage&)>;

    MessageDispatcher(SessionManager* sessionMgr, RoomManager* roomMgr);  // 只存两个管理器指针
    ~MessageDispatcher() = default;                                      // 无资源需手动释放

    // 注册「消息类型 → 处理函数」
    void registerHandler(const std::string& msgType, HandlerFunc handler);

    // 分发：按 msg.type 查表调用，查不到回一条 error 给客户端
    void dispatch(std::shared_ptr<ClientSession> session,
                  const ProtocolMessage& msg);

    // 一次性注册所有内置消息类型（register/login/create_room/...）
    void initDefaultHandlers();

private:
    SessionManager* sessionMgr_;   // 会话表（不持有）
    RoomManager* roomMgr_;         // 房间表（不持有）
    std::unordered_map<std::string, HandlerFunc> handlers_;//创建一个所有消息处理器的记录表

    // 默认处理器实现
    void handleRegister(std::shared_ptr<ClientSession> session,
                        const ProtocolMessage& msg);      // 注册：校验后写入 users.txt
    void handleLogin(std::shared_ptr<ClientSession> session,
                     const ProtocolMessage& msg);         // 登录：校验密码、分配 id 和 token
    void handleCreateRoom(std::shared_ptr<ClientSession> session,
                          const ProtocolMessage& msg);    // 建房：房主自动进房
    void handleJoinRoom(std::shared_ptr<ClientSession> session,
                        const ProtocolMessage& msg);      // 进房：退旧房、广播、补发共享状态
    void handleRegisterRtp(std::shared_ptr<ClientSession> session,
                           const ProtocolMessage& msg);   // 登记客户端收流地址和端口
    void handleSdpOffer(std::shared_ptr<ClientSession> session,
                        const ProtocolMessage& msg);      // 把 SDP 原样转给同房间其他人
    void handleHeartbeat(std::shared_ptr<ClientSession> session,
                         const ProtocolMessage& msg);     // 心跳：只回一个 heartbeat_resp
    void handleLeaveRoom(std::shared_ptr<ClientSession> session,
                         const ProtocolMessage& msg);     // 退房：通知他人、清共享状态
    void handleBroadcast(std::shared_ptr<ClientSession> session,
                         const ProtocolMessage& msg);     // 聊天广播：转发给同房间其他人
    void handleShareScreen(std::shared_ptr<ClientSession> session,
                           const ProtocolMessage& msg);   // 屏幕共享仲裁：同一时刻只放一个人
    void handleQuit(std::shared_ptr<ClientSession> session);  // 客户端主动退出：触发关闭流程
    void handleListRooms(std::shared_ptr<ClientSession> session); // 房间列表：回 room_list_resp
};

