// 【文件作用】TcpConnection 的实现：fd 的 RAII 管理、收发数据、地址查询
/**
 * @file    TcpConnection.cpp
 * @brief   TcpConnection 实现
 */
#include "TcpConnection.h"
#include "../utils/Logger.h"
#include <arpa/inet.h>
#include <errno.h>

//普通构造  存放accpctor创造的fd
TcpConnection::TcpConnection(int fd, const struct sockaddr_in& localAddr,const struct sockaddr_in& peerAddr)
                : fd_(fd), localAddr_(localAddr), peerAddr_(peerAddr), connected_(true)  // 接管 fd，connected_ 置 true
                {}

TcpConnection::~TcpConnection() {  // RAII：对象销毁即关 fd，调用方不用手写 close
    if (fd_ >= 0) {
        ::close(fd_);
        LOG_DEBUG("TcpConnection", "fd=", fd_, " 已关闭（RAII）");
    }
}

//移动构造  将fd从临时栈中取出移到堆上
TcpConnection::TcpConnection(TcpConnection&& other) noexcept  // 转移所有权，源对象置 -1 防止二次 close
    : fd_(other.fd_)
    , localAddr_(other.localAddr_)
    , peerAddr_(other.peerAddr_)
    , connected_(other.connected_.load()) {
    other.fd_ = -1;
    other.connected_ = false;
}

//移动赋值
TcpConnection& TcpConnection::operator=(TcpConnection&& other) noexcept {  // 先关自己的 fd，再接管对方的
    if (this != &other) {
        if (fd_ >= 0) {
            ::close(fd_);
        }
        fd_ = other.fd_;
        localAddr_ = other.localAddr_;
        peerAddr_ = other.peerAddr_;
        connected_ = other.connected_.load();
        other.fd_ = -1;
        other.connected_ = false;
    }
    return *this;
}

//发送
ssize_t TcpConnection::send(const char* data, size_t len) {  
    if (!connected_ || fd_ < 0) return -1;
    ssize_t ret = ::send(fd_, data, len, MSG_NOSIGNAL);// MSG_NOSIGNAL：对端已断也只返回 -1，不会杀进程
    if (ret < 0 && errno != EAGAIN && errno != EWOULDBLOCK) {//阻塞状态
        connected_ = false;
    }
    return ret;
}

ssize_t TcpConnection::send(const std::string& data) {  // 转调 char* 版本
    return send(data.c_str(), data.size());
}

//接受
ssize_t TcpConnection::receive(char* buffer, size_t len) {  // 返回 0 或真错误时把 connected_ 置 false
    if (!connected_ || fd_ < 0) return -1;
    ssize_t ret = ::recv(fd_, buffer, len, 0);
    if (ret == 0) {
        connected_ = false; // 对端关闭
    } else if (ret < 0 && errno != EAGAIN && errno != EWOULDBLOCK) {
        connected_ = false;
    }
    return ret;
}

// 只关写端（SHUT_WR），读端还能收残留数据
void TcpConnection::shutdown() {  
    if (fd_ >= 0 && connected_) {
        ::shutdown(fd_, SHUT_WR);
        connected_ = false;
    }
}

//强制关闭 立刻关闭并置 -1，避免析构时重复 close
void TcpConnection::forceClose() {  
    if (fd_ >= 0) {
        ::close(fd_);
        fd_ = -1;
        connected_ = false;
    }
}

std::string TcpConnection::peerAddress() const {  // 对端 IP 转成字符串
    return inet_ntoa(peerAddr_.sin_addr);
}

int TcpConnection::peerPort() const {  // 对端端口，网络序→主机序
    return ntohs(peerAddr_.sin_port);
}

std::string TcpConnection::localAddress() const {  // 本端 IP 转成字符串
    return inet_ntoa(localAddr_.sin_addr);
}

int TcpConnection::localPort() const {  // 本端端口，网络序→主机序
    return ntohs(localAddr_.sin_port);
}

