// 【文件作用】监听 socket 的处理器：accept 到新连接后回调上层，由上层创建 ClientSession
/**
 * @file    Acceptor.h
 * @brief   监听Socket处理器（接受新连接）
 * @author  heqingde
 * @date    2025-07-21
 */
#pragma once

#include "IEventHandler.h"
#include "EventLoop.h"
#include "TcpConnection.h"
#include "../utils/Logger.h"
#include <functional>
#include <memory>

/**
 * Acceptor 类
 * 封装监听 socket，负责接受新客户端连接
 * 当有新连接到来时，通过回调通知上层
 */
class Acceptor : public IEventHandler {//虚继承
public:
    // 新连接回调：交给上层决定怎么建会话
    using NewConnectionCallback = std::function<void(int fd,
                                                       const struct sockaddr_in& local,
                                                       const struct sockaddr_in& peer)>;

    Acceptor(int listenFd, EventLoop* loop);   // 只记下监听 fd 和 loop，不接管 fd 生命周期
    ~Acceptor() override;                      // 不关 listenFd（谁创建谁关闭）

    // IEventHandler 接口实现 继承基类虚函数并重写
    void handleRead() override;                // 可读 = 有新连接：accept 后回调上层
    void handleWrite() override {}             // 监听 fd 不写，空实现
    void handleError() override;               // 监听 fd 出错：只打日志
    void handleClose() override {}             // 监听 fd 不会半关闭，空实现
    int fd() const override { return listenFd_; }  // 返回监听 fd

    // 设置新连接回调（main 里塞一个建 ClientSession 的 Lambda 进来）
    void setNewConnectionCallback(NewConnectionCallback cb) {
        newConnCallback_ = std::move(cb);
    }

    // 设非阻塞 + 把监听 fd 注册进 EventLoop（重复调用只有第一次生效）
    void listen();

private:
    int listenFd_;                          // 监听 socket
    EventLoop* loop_;                       // 所属事件循环（不持有）
    NewConnectionCallback newConnCallback_; // 新连接回调
    bool listening_;                        // 是否已经注册过，防止重复 listen()
};

