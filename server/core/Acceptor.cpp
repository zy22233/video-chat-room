// 【文件作用】Acceptor 的实现：把监听 fd 挂到 epoll，accept 到新连接后回调上层
/**
 * @file    Acceptor.cpp
 * @brief   Acceptor 实现
 */
#include "Acceptor.h"
#include <fcntl.h>
#include <arpa/inet.h>

// 设置非阻塞
static int setNonBlocking(int fd) {  // 加 O_NONBLOCK，epoll 边沿触发下必须非阻塞
    int flags = fcntl(fd, F_GETFL, 0);//读取当前fd的状态
    if (flags < 0) return -1;
    return fcntl(fd, F_SETFL, flags | O_NONBLOCK);//把原来fd的状态加上非阻塞写入 
}

Acceptor::Acceptor(int listenFd, EventLoop* loop)
    : listenFd_(listenFd), loop_(loop), listening_(false) {  // 只记参数，listening_ 初始为 false
}

Acceptor::~Acceptor() {  // 监听 fd 由 main 创建，这里不负责关
    // 监听fd由外部创建和关闭，这里不负责
}

void Acceptor::listen() {  // 幂等：设非阻塞 + 注册 EPOLLIN，只做一次
    if (listening_) return;
    setNonBlocking(listenFd_);
    //注册fd为EPOLLIN (可读)  设置该ACCEPTOR只随程序结束，而不被析构回收
    loop_->registerHandler(listenFd_, EPOLLIN,
                           std::shared_ptr<IEventHandler>(this, [](IEventHandler*){}));
    listening_ = true;//设置为正在监听状态
    LOG_INFO("Acceptor", "开始监听 fd=", listenFd_);
}

void Acceptor::handleRead() {  // accept 一个连接 → 设非阻塞 → 取本端地址 → 回调上层
    struct sockaddr_in clientAddr{};//客户端清空
    socklen_t addrLen = sizeof(clientAddr);

    //从listenfd中获取套接字里连接的client的ip    最后返回一个新的fd
    int connFd = ::accept(listenFd_, (struct sockaddr*)&clientAddr, &addrLen);
    if (connFd < 0) {
        if (errno != EAGAIN && errno != EWOULDBLOCK) {
            LOG_ERROR("Acceptor", "accept 失败: ", errno);
        }
        return;
    }

    setNonBlocking(connFd);

    // 获取本地地址
    struct sockaddr_in localAddr{};
    socklen_t localLen = sizeof(localAddr);
    //用connfd从内核中查到localaddr
    getsockname(connFd, (struct sockaddr*)&localAddr, &localLen);

    LOG_INFO("Acceptor", "新连接 fd=", connFd,
             " 来自 ", inet_ntoa(clientAddr.sin_addr),
             ":", ntohs(clientAddr.sin_port));

    if (newConnCallback_) {
        newConnCallback_(connFd, localAddr, clientAddr);
    }
}

void Acceptor::handleError() {  // 监听 fd 出错基本等于该 socket 已废
    LOG_ERROR("Acceptor", "监听fd错误 fd=", listenFd_);
}

