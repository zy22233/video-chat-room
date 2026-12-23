// 【文件作用】一条 TCP 连接的 RAII 封装：构造接管 fd，析构自动 close，只管收发不管业务
/**
 * @file    TcpConnection.h
 * @brief   RAII封装的TCP连接类（Day 03 综合案例 - TcpConnection）
 * @author  heqingde
 * @date    2025-07-21
 */
#pragma once

#include <sys/socket.h>
#include <netinet/in.h>
#include <unistd.h>
#include <string>
#include <memory>
#include <atomic>

/**
 * TcpConnection 类
 *
 * 设计要点（RAII + 拷贝控制）：
 * 1. 构造函数接管 fd 所有权
 * 2. 析构函数自动 close(fd)
 * 3. 禁止拷贝（fd 资源唯一）
 * 4. 支持移动（所有权转移）
 * 5. 继承 enable_shared_from_this 支持安全获取 shared_ptr
 */
class TcpConnection : public std::enable_shared_from_this<TcpConnection> {
public:
    // 接管 fd 的所有权，同时记下本端/对端地址
    TcpConnection(int fd, const struct sockaddr_in& localAddr,const struct sockaddr_in& peerAddr);

    // RAII 收尾：自动 close(fd)，调用方不用再管
    ~TcpConnection();

    // 禁止拷贝构造，拷贝赋值：一个 fd 只能有一个主人
    TcpConnection(const TcpConnection&) = delete;
    TcpConnection& operator=(const TcpConnection&) = delete;

    // 移动语义：把 fd 的所有权转走，源对象置为 -1，避免双重 close     移动构造 移动赋值
    TcpConnection(TcpConnection&& other) noexcept;
    TcpConnection& operator=(TcpConnection&& other) noexcept;

    //函数重载
    // 发数据，返回实发字节数；MSG_NOSIGNAL 防止对端断开时被 SIGPIPE 杀掉
    ssize_t send(const char* data, size_t len);
    // 字符串重载，内部转成上面的版本
    ssize_t send(const std::string& data);

    // 收数据：>0 是字节数，0 表示对端关闭，-1 表示出错或没数据
    ssize_t receive(char* buffer, size_t len);

    // 优雅关闭：只关写端（SHUT_WR），让对方先收到 FIN
    void shutdown();

    // 强制关闭：直接 close 并置 fd=-1
    void forceClose();

    // 访问器
    int fd() const { return fd_; }                   // 取原始 fd
    bool connected() const { return connected_; }    // 连接是否还可用
    std::string peerAddress() const;                 // 对端 IP 字符串
    int peerPort() const;                            // 对端端口（已转主机序）
    std::string localAddress() const;                // 本端 IP 字符串
    int localPort() const;                           // 本端端口（已转主机序）

private:
    int fd_;                        // 持有的 socket fd，-1 表示已关闭
    struct sockaddr_in localAddr_;  // 本端地址
    struct sockaddr_in peerAddr_;   // 对端地址
    std::atomic<bool> connected_;   // 是否仍然连着（对端关闭/出错时置 false）
};

