// 【文件作用】UDP 中继：收 RTP 包 → 认出是谁发的 → 转发给同房间其他成员的收流端口
/**
 * @file    UdpRelay.h
 * @brief   UDP RTP媒体中继（Day 10 C++11与UDP中转）
 * @author  heqingde
 * @date    2025-07-21
 */
#pragma once

#include "../core/IEventHandler.h"
#include "../core/EventLoop.h"
#include "../session/SessionManager.h"
#include "../room/RoomManager.h"
#include "../utils/Logger.h"
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <unistd.h>
#include <fcntl.h>
#include <cstring>
#include <string>
#include <vector>
#include <memory>

/**
 * UdpRelay UDP媒体中继类
 *
 * 职责：
 * 1. 监听 UDP 端口接收 RTP 数据包
 * 2. 识别发送者，将数据转发到同房间的其他成员
 * 3. 作为 IEventHandler 注册到 EventLoop
 *
 * 设计模式：组合（包含 SessionManager/RoomManager 引用）
 */
class UdpRelay : public IEventHandler {
public:
    // 只记参数，socket 留到 start() 再建
    UdpRelay(int port, EventLoop* loop,
             SessionManager* sessionMgr, RoomManager* roomMgr);
    ~UdpRelay() override;                   // 析构时关掉 udp fd

    // 建 UDP socket + 放大收发缓冲 + bind + 注册 EPOLLIN
    bool start();

    // 从 epoll 摘除并关闭 socket
    void stop();

    // IEventHandler 接口
    void handleRead() override;             // 循环 recvfrom 直到 EAGAIN，每包交给 relayPacket
    void handleWrite() override {}          // UDP 只收不发（发是 sendto 直接发），空实现
    void handleError() override;            // socket 出错只打日志
    void handleClose() override {}          // UDP 无连接，空实现
    int fd() const override { return udpFd_; }  // 返回 udp fd

    int port() const { return port_; }      // 中继监听的端口

private:
    int port_;                  // 监听端口
    int udpFd_;                 // udp socket，-1 表示未启动
    EventLoop* loop_;           // 所属事件循环（不持有）
    SessionManager* sessionMgr_; // 会话表，用来按 IP/端口找发送者（不持有）
    RoomManager* roomMgr_;       // 房间表，用来取同房间的转发目标（不持有）

    static constexpr int BUF_SIZE = 65536;  // 单个 UDP 包最大 64KB

    // 认出发送者是谁，再把整包原样转发给同房间其他人的 RTP 端口
    void relayPacket(const char* data, ssize_t len,
                     const struct sockaddr_in& senderAddr);
};

