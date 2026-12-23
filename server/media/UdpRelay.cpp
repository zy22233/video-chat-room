// 【文件作用】UdpRelay 的实现：建 UDP socket，收包后按 IP+端口认出是谁，再转给同房间成员
// 构造函数只保存参数，`start()` 才真正创建并注册 socket，`stop()` 或者析构函数负责清理；
// 收包后按“发送者 IP + 端口”反查会话，再转发给同房间其他人的 RTP 端口

/**
 * @brief   UdpRelay 实现
 */
#include "UdpRelay.h"
#include "../session/ClientSession.h"

//设置UDP socket为非阻塞模式，配合循环 recv 到 EAGAIN
static int setNonBlocking(int fd) {  
    int flags = fcntl(fd, F_GETFL, 0);//获取当前文件描述符的标志位
    if (flags < 0) return -1;//如果获取标志位失败，返回-1
    return fcntl(fd, F_SETFL, flags | O_NONBLOCK);//设置文件描述符的标志位，添加非阻塞标志
}

//构造函数，只记参数，socket 留到 start() 再建
UdpRelay::UdpRelay(int port, EventLoop* loop,SessionManager* sessionMgr, RoomManager* roomMgr)
    : port_(port), udpFd_(-1), loop_(loop), sessionMgr_(sessionMgr), roomMgr_(roomMgr) {//初始化成员变量
    //udpFd_=-1表示未启动
}

UdpRelay::~UdpRelay() {  // 兜底关闭，防止忘了调 stop()
    if (udpFd_ >= 0) {
        ::close(udpFd_);
    }
}

bool UdpRelay::start() {  // 建 socket → 放大缓冲 → bind → 非阻塞 → 注册 EPOLLIN
    udpFd_ = socket(AF_INET, SOCK_DGRAM, 0);//创建UDPsocket ip4协议  流式协议
    if (udpFd_ < 0) {
        LOG_ERROR("UdpRelay", "创建UDP socket失败");
        return false;
    }

    int optval = 1;//设置socket选项，允许重复使用地址
    setsockopt(udpFd_, SOL_SOCKET, SO_REUSEADDR, &optval, sizeof(optval));//设置socket选项，允许重复使用地址

    // 增大缓冲区
    int bufSize = 512 * 1024;
    setsockopt(udpFd_, SOL_SOCKET, SO_RCVBUF, &bufSize, sizeof(bufSize));//设置socket缓冲区大小，接收缓冲区
    setsockopt(udpFd_, SOL_SOCKET, SO_SNDBUF, &bufSize, sizeof(bufSize));//设置socket缓冲区大小，发送缓冲区

    struct sockaddr_in addr{};//初始化socket地址结构体
    addr.sin_family = AF_INET;//设置地址族为IPv4
    addr.sin_addr.s_addr = INADDR_ANY;//设置IP地址为任意地址
    addr.sin_port = htons(port_);//设置端口号为网络字节序

    if (bind(udpFd_, (struct sockaddr*)&addr, sizeof(addr)) < 0) {//绑定socket地址
        LOG_ERROR("UdpRelay", "绑定UDP端口 ", port_, " 失败");
        ::close(udpFd_);//关闭socket
        udpFd_ = -1;
        return false;
    }

    setNonBlocking(udpFd_);//设置socket为非阻塞模式
    //注册socket到EventLoop，监听EPOLLIN事件       EPOLLIN：有数据可读
    loop_->registerHandler(udpFd_, EPOLLIN,std::shared_ptr<IEventHandler>(this, [](IEventHandler*){}));


    LOG_INFO("UdpRelay", "RTP媒体中继已启动，监听UDP端口: ", port_);
    return true;
}

//从EventLoop中除socket，关闭socket
void UdpRelay::stop() {  // 从 epoll 摘掉再关 fd
    if (udpFd_ >= 0) {//如果socket已启动
        loop_->removeHandler(udpFd_);//从EventLoop中除socket
        ::close(udpFd_);//关闭socket
        udpFd_ = -1;
    }
}

//处理读事件，循环 recvfrom 到 EAGAIN
void UdpRelay::handleRead() {  
    char buf[BUF_SIZE];
    struct sockaddr_in senderAddr{};//初始化发送者地址结构体
    socklen_t senderLen = sizeof(senderAddr);//初始化发送者地址长度

    while (true) {//循环接收数据包
        //接收数据包 返回接收的字节数
        ssize_t n = recvfrom(udpFd_, buf, sizeof(buf), 0,(struct sockaddr*)&senderAddr, &senderLen);
        if (n <= 0) {//如果接收失败
            if (errno == EAGAIN || errno == EWOULDBLOCK) break;
            LOG_ERROR("UdpRelay", "recvfrom 错误: ", errno);
            break;
        }
        relayPacket(buf, n, senderAddr);//将数据包转发给同房间其他成员
    }
}

//将数据包转发给同房间其他成员
void UdpRelay::relayPacket(const char* data, ssize_t len,
                           const struct sockaddr_in& senderAddr) {  // 三轮匹配认发送者 → 给同房间其他人的收流端口 sendto
    std::string senderIp = inet_ntoa(senderAddr.sin_addr);//获取发送者IP地址
    int senderPort = ntohs(senderAddr.sin_port);//获取发送者端口号

    // 查找发送者（通过IP+端口匹配）
    int senderUserId = -1;
    int senderRoomId = 0;

    auto sessions = sessionMgr_->allSessions();//获取所有会话

    // 第一轮：精确匹配已记录的rtp_src_port
    for (const auto& s : sessions) {//遍历所有会话
        if (s->rtpPort() <= 0 || s->rtpAddr() != senderIp || s->roomId() <= 0) continue;
        if (s->rtpSrcPort() == senderPort) {
            senderUserId = s->userId();//获取发送者用户ID
            senderRoomId = s->roomId();//获取发送者房间ID
            break;
        }
    }

    // 第二轮：首次用房间host匹配
    if (senderUserId < 0) {//如果未找到发送者
        for (const auto& s : sessions) {//遍历所有会话
            if (s->rtpPort() <= 0 || s->rtpAddr() != senderIp || s->roomId() <= 0) continue;//如果会话无效
            //如果会话有效，继续匹配房间host

            if (s->rtpSrcPort() != 0) continue;//如果会话无效，继续匹配下一个会话
            
            Room* room = roomMgr_->findRoom(s->roomId());//获取房间
            if (room && room->hostId() == s->userId()) {//如果房间有效，且会话用户ID与房间hostID匹配
                s->setRtpSrcPort(senderPort);//设置会话源端口号为发送者端口号
                senderUserId = s->userId();//获取发送者用户ID
                senderRoomId = s->roomId();//获取发送者房间ID
                break;
            }
        }
    }

    // 第三轮：放宽条件取第一个同IP候选
    if (senderUserId < 0) {//如果未找到发送者
        for (const auto& s : sessions) {//遍历所有会话
            if (s->rtpPort() <= 0 || s->rtpAddr() != senderIp || s->roomId() <= 0) continue;//如果会话无效
            //如果会话有效，继续匹配IP地址
            
            if (s->rtpSrcPort() == 0) {//如果会话无效，继续匹配下一个会话
                s->setRtpSrcPort(senderPort);//设置会话源端口号为发送者端口号
                senderUserId = s->userId();//获取发送者用户ID
                senderRoomId = s->roomId();//获取发送者房间ID
                break;
            }
        }
    }

    if (senderUserId < 0 || senderRoomId == 0) {//如果未找到发送者
        return; // 未知发送者
    }

    // 转发给房间内其他成员
    Room* room = roomMgr_->findRoom(senderRoomId);//获取房间
    if (!room) return;

    auto targets = room->getOtherMembers(senderUserId);//获取房间内其他成员
    if (targets.empty()) return;//如果房间内没有其他成员

    for (const auto& target : targets) {//遍历房间内其他成员
        if (target->rtpPort() <= 0 || target->rtpAddr().empty()) continue;//如果会话无效

        struct sockaddr_in targetAddr{};//初始化目标地址结构体
        targetAddr.sin_family = AF_INET;//设置地址族为IPv4
        targetAddr.sin_addr.s_addr = inet_addr(target->rtpAddr().c_str());//设置目标地址为IP地址
        targetAddr.sin_port = htons(target->rtpPort());//设置目标端口号为端口号

        //将数据包转发给目标成员,返回发送的字节数
        sendto(udpFd_, data, len, 0,(struct sockaddr*)&targetAddr, sizeof(targetAddr));
    }
}

void UdpRelay::handleError() {  // UDP socket 出错只能记日志
    LOG_ERROR("UdpRelay", "UDP socket 错误");
}

