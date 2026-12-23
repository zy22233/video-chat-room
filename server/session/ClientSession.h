// 【文件作用】一个客户端会话：持有连接 + 登录/房间/RTP 状态，负责收包切片、分发和回复
/**
 * @file    ClientSession.h
 * @brief   客户端会话类（TCP连接 + 用户状态 + 消息处理）
 * @author  heqingde
 * @date    2025-07-21
 */
#pragma once

#include "../core/IEventHandler.h"
#include "../core/EventLoop.h"
#include "../core/TcpConnection.h"
#include "../utils/Logger.h"
#include "../common/protocol.h"
#include <memory>
#include <string>
#include <atomic>
#include <functional>

// 前向声明
class SessionManager;
class RoomManager;
class MessageDispatcher;

/**
 * ClientSession 客户端会话
 *
 * 职责：
 * 1. 作为 IEventHandler 处理 TCP 连接的 epoll 事件
 * 2. 管理用户的登录状态和房间状态
 * 3. 处理收到的协议消息，通过 MessageDispatcher 分发
 * 4. 提供向客户端发送消息的接口
 *
 * 设计模式：组合（包含 TcpConnection）+ 继承（IEventHandler）
 */
class ClientSession : public IEventHandler,
                      public std::enable_shared_from_this<ClientSession> {
public:
    // 构造：建 TcpConnection、记下三个管理器指针，所有状态清零
    ClientSession(int fd,
                  const struct sockaddr_in& localAddr,
                  const struct sockaddr_in& peerAddr,
                  EventLoop* loop,
                  SessionManager* sessionMgr,
                  RoomManager* roomMgr,
                  MessageDispatcher* dispatcher);
    ~ClientSession() override;               // 只打日志，真正的清理在 doClose()

    // IEventHandler 接口
    void handleRead() override;              // 收数据进 readBuf_，再切出完整消息分发
    void handleWrite() override {}           // 发送是一次性 write，不关注可写事件
    void handleError() override;             // 连接出错：走 doClose()
    void handleClose() override;             // 对端关闭：走 doClose()
    int fd() const override;                 // 取底层 fd（拿不到返回 -1）

    // 发送消息到客户端
    bool sendMessage(const ProtocolMessage& msg);  // 先序列化成一行 JSON 再发
    bool sendRaw(const std::string& data);         // 直接发原始字节

    // 用户状态
    bool isLoggedIn() const { return !username_.empty(); }        // 有用户名即视为已登录
    void setUsername(const std::string& name) { username_ = name; } // 登录成功后记录用户名
    std::string username() const { return username_; }            // 读用户名

    void setUserId(int id) { userId_ = id; }   // 记录服务端分配的用户 id
    int userId() const { return userId_; }     // 读用户 id

    void setToken(const std::string& token) { token_ = token; }   // 记录会话 token
    std::string token() const { return token_; }                  // 读会话 token

    // 房间状态
    int roomId() const { return roomId_; }     // 当前所在房间，0 表示不在任何房间
    void setRoomId(int id) { roomId_ = id; }   // 进出房间时更新

    // RTP 信息
    void setRtpInfo(const std::string& addr, int port);  // 客户端上报的收流地址与端口
    std::string rtpAddr() const { return rtpAddr_; }     // 客户端收流 IP
    int rtpPort() const { return rtpPort_; }             // 客户端收流 UDP 端口
    int rtpSrcPort() const { return rtpSrcPort_; }       // 客户端发流的源端口（中继用来认人）
    void setRtpSrcPort(int port) { rtpSrcPort_ = port; } // 第一次收到包时记录源端口

    // 设置关闭回调（连接销毁后通知外部）
    using CloseCallback = std::function<void(int fd)>;
    void setCloseCallback(CloseCallback cb) { closeCallback_ = std::move(cb); }

    // 对端 IP（错误提示、RTP 匹配都要用）
    std::string peerAddress() const;

private:
    std::unique_ptr<TcpConnection> conn_;   // 组合：连接对象，随会话一起销毁
    EventLoop* loop_;                       // 所属事件循环（不持有）
    SessionManager* sessionMgr_;            // 会话表（不持有）
    RoomManager* roomMgr_;                  // 房间表（不持有）
    MessageDispatcher* dispatcher_;         // 消息分发器（不持有）

    // 用户状态
    std::string username_;                  // 用户名，空 = 未登录
    int userId_;                            // 用户 id，0 = 未分配
    std::string token_;                     // 会话 token
    int roomId_;                            // 当前房间 id，0 = 不在房间

    // RTP 中继信息
    std::string rtpAddr_;                   // 客户端收流 IP
    int rtpPort_;                           // 客户端收流端口
    int rtpSrcPort_;                        // 客户端发流源端口

    // 读缓冲区（处理粘包）
    std::string readBuf_;                   // 收到的字节先堆这里，按 '\n' 切消息

    // 关闭回调
    CloseCallback closeCallback_;           // 关闭后通知外部

    // 从缓冲区里切出完整的一行一条消息，解析后交给 dispatcher
    void processBuffer();

    // 统一关闭：通知同房间成员 → 注销会话 → 注销 epoll → 关连接
    void doClose();
};

