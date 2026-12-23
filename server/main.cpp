// 【文件作用】服务端入口：建 epoll 循环 + TCP 监听 + 三个管理器 + UDP 中继，最后阻塞跑起来
/**
 * @file    main.cpp
 * @brief   视频会议室信令+RTP媒体中继服务器（重构版）
 * @author  heqingde
 * @date    2025-07-21
 *
 * 架构设计（对应课件知识点）：
 * - Day 01: Logger 日志系统
 * - Day 03: TcpConnection RAII资源管理
 * - Day 05: EventLoop + IEventHandler Reactor模式
 * - Day 08: SessionManager 智能指针会话管理
 * - Day 09: RoomManager STL容器会议室管理
 * - Day 10: UdpRelay UDP中转 + Lambda/C++11
 */
//自定义函数
#include "core/EventLoop.h"
#include "core/Acceptor.h"
#include "session/SessionManager.h"
#include "session/ClientSession.h"
#include "room/RoomManager.h"
#include "protocol/MessageDispatcher.h"
#include "media/UdpRelay.h"
#include "utils/Logger.h"
#include "data/UserStore.h"
#include "common/protocol.h"

//调用的库函数
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <unistd.h>
#include <fcntl.h>
#include <signal.h> //信号库函数
#include <cstring>
#include <cstdlib>
#include <iostream>
#include <memory>

// ==================== 常量配置 ====================
constexpr int SERVER_PORT = 8888;
constexpr int RTP_RELAY_PORT = 10001;

// ==================== 全局状态（用于信号处理） ====================
static EventLoop* g_loop = nullptr;
// sig_atomic_t 是信号处理函数里唯一能安全读写的类型，
// 真正的退出判据是 EventLoop::running_，这里只负责记下"收到过信号"。
static volatile sig_atomic_t g_stopRequested = 0;

// ==================== 信号处理 ====================
static void signalHandler(int sig) {  // 收到 Ctrl+C / kill：只置标志并停事件循环
    if (sig == SIGINT || sig == SIGTERM) {//关闭信号Ctrl+c kill
        // 信号处理函数里不能调 std::cout / mutex（非 async-signal-safe），
        // 一旦信号打断主线程正在打印的日志就会死锁。日志统一挪到 loop() 退出后打。
        g_stopRequested = 1;//设置为关闭标志
        if (g_loop) {
            g_loop->stop();
        }
    }
}

// ==================== 主函数 ====================
int main() {  // 组装全部组件，最后进入阻塞事件循环
    // 忽略 SIGPIPE，避免向已关闭的连接写数据导致进程终止
    signal(SIGPIPE, SIG_IGN);   //忽略 SIGPIPE——防“写已断开的 socket 崩程序”
    signal(SIGINT, signalHandler);//捕获 SIGINT / SIGTERM——把“被杀”变成退出
    signal(SIGTERM, signalHandler);

    // 设置日志级别
    Logger::instance().setLevel(LogLevel::INFO);

    std::cout << "======================================" << std::endl;
    std::cout << "[Server] 视频会议室信令+RTP中继服务器" << std::endl;
    std::cout << "[Server] 重构版 - 基于Reactor模式" << std::endl;
    std::cout << "======================================" << std::endl;

    try {
        // 1. 创建 EventLoop（Reactor 事件循环）
        EventLoop loop;
        g_loop = &loop;//取别名

        // 2. 创建核心管理器
        SessionManager sessionMgr;
        RoomManager roomMgr;

        // 2.5 加载账号库（进程重启后账号不丢）
        //     避免从别的目录启动时读不到自己的账号文件。
        const char *userFile = std::getenv("VM_USERS");//获取系统环境变量路径作为指定路径
        UserStore::load(userFile ? userFile : "users.txt");//如果环境变量配置了则使用环境变量，如果没有就使用默认文件

        // 3. 创建消息分发器并注册默认处理器
        MessageDispatcher dispatcher(&sessionMgr, &roomMgr);//从会话中发给房间
        dispatcher.initDefaultHandlers();//注册处理器

        // 4. 创建 TCP 监听 socket
        int listenFd = socket(AF_INET, SOCK_STREAM, 0);
        if (listenFd < 0) {
            LOG_ERROR("Server", "创建监听socket失败");
            return 1;
        }

        //設置地址復用
        int optval = 1;
        //即允许该端口在断开后，允许别人或自己立即重新绑定
        //设置的套接字        通用类型     允许地址重用    指针指向    字节大小       
        setsockopt(listenFd, SOL_SOCKET, SO_REUSEADDR, &optval, sizeof(optval));

        struct sockaddr_in addr{};//清0
        addr.sin_family = AF_INET;//IPv4
        addr.sin_addr.s_addr = INADDR_ANY;//接收所有网卡
        addr.sin_port = htons(SERVER_PORT);//设置端口

        if (bind(listenFd, (struct sockaddr*)&addr, sizeof(addr)) < 0) {//监听的套接字没有被创建
            LOG_ERROR("Server", "绑定端口 ", SERVER_PORT, " 失败");
            close(listenFd);
            return 1;
        }

        if (::listen(listenFd, 128) < 0) {//设置全局监听  最多同时128个
            LOG_ERROR("Server", "listen 失败");
            close(listenFd);
            return 1;
        }

        LOG_INFO("Server", "TCP信令服务器已启动，端口: ", SERVER_PORT);

        // 5. 创建 Acceptor 并设置新连接回调（Lambda - C++11）
        Acceptor acceptor(listenFd, &loop);//处理者  管理套接字中的信连接  返回指针给上层

        //设置当有新客户端链接的时候，要调用的回调函数
        acceptor.setNewConnectionCallback(
            [&](int connFd, const struct sockaddr_in& localAddr,const struct sockaddr_in& peerAddr) {
                // 创建 ClientSession
                //std::shared_ptr<ClientSession> session(new ClientSession(构造函数参数列表))
                //通信fd，本地IP,对面IP，放进事件循环，客户会话表，房间表，消息分发表
                auto session = std::make_shared<ClientSession>(connFd, localAddr, peerAddr,
                                                                &loop, &sessionMgr, &roomMgr, &dispatcher);
                                                                
                // 设置关闭回调
                session->setCloseCallback([](int fd) {
                    LOG_DEBUG("Server", "连接关闭回调 fd=", fd);
                });

                // 注册到 SessionManager
                sessionMgr.addSession(session);
                // 注册到 EventLoop（使用 EPOLLIN | EPOLLRDHUP）
                loop.registerHandler(connFd, EPOLLIN | EPOLLRDHUP,
                                     std::static_pointer_cast<IEventHandler>(session));
            });
        acceptor.listen();//设非阻塞 + 把监听 fd 注册进 EventLoop

        // 6. 创建并启动 UDP RTP 中继
        UdpRelay udpRelay(RTP_RELAY_PORT, &loop, &sessionMgr, &roomMgr);
        if (!udpRelay.start()) {//启动失败
            LOG_ERROR("Server", "RTP中继初始化失败");
            close(listenFd);
            return 1;
        }

        LOG_INFO("Server", "========================================");
        LOG_INFO("Server", "服务器启动完成，等待客户端连接...");
        LOG_INFO("Server", "========================================");

        // 7. 启动事件循环（阻塞）  一直监听
        loop.loop();

        // 8. 清理资源
        if (g_stopRequested) {
            LOG_INFO("Server", "收到退出信号，准备关闭...");
        }
        LOG_INFO("Server", "正在清理资源...");
        udpRelay.stop();
        close(listenFd);

        LOG_INFO("Server", "服务器已关闭");

    } catch (const std::exception& e) {
        LOG_ERROR("Server", "异常: ", e.what());
        return 1;
    }

    return 0;
}

