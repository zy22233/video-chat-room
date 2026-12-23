// 【文件作用】ClientSession 的实现：收包切片、交给分发器、断开时统一清理
//实现客户端客户的信息 如用户态、房间号、RTP 端口、发送封装、解封
//实现收包切片、交给分发器、断开时统一清理
//处理读，写，错误，关闭连接，发送消息，接收消息，处理消息：根据消息类型，调用分发器处理
/**
 * @file    ClientSession.cpp
 * @brief   ClientSession 实现
 */
#include "ClientSession.h"
#include "SessionManager.h"
#include "../room/RoomManager.h"
#include "../room/Room.h"
#include "../protocol/MessageDispatcher.h"

// 构造函数：初始化连接对象、状态字段
ClientSession::ClientSession(int fd,
                             const struct sockaddr_in& localAddr,
                             const struct sockaddr_in& peerAddr,
                             EventLoop* loop,
                             SessionManager* sessionMgr,
                             RoomManager* roomMgr,
                             MessageDispatcher* dispatcher)
    : conn_(std::make_unique<TcpConnection>(fd, localAddr, peerAddr))
    , loop_(loop)
    , sessionMgr_(sessionMgr)
    , roomMgr_(roomMgr)
    , dispatcher_(dispatcher)
    , userId_(0)
    , roomId_(0)
    , rtpPort_(0)
    , rtpSrcPort_(0) {  // 建连接对象，状态字段全部清零
}

ClientSession::~ClientSession() {  // 只打日志，真正的清理在 doClose() 里做完了
    LOG_DEBUG("ClientSession", "析构 fd=", fd(), " user=", username_);
}

// 读进缓冲区：>0 继续切包，=0 对端关闭，<0 真错误
void ClientSession::handleRead() {  
    char buf[4096];
    ssize_t n = conn_->receive(buf, sizeof(buf) - 1);//返回接收的字节数
    if (n > 0) {
        buf[n] = '\0';//手动补0
        readBuf_.append(buf, n);//追加写入
        processBuffer();//切包处理
    } else if (n == 0) {
        LOG_INFO("ClientSession", "客户端关闭连接 fd=", fd());
        doClose();
    } else {// n < 0
        if (errno != EAGAIN && errno != EWOULDBLOCK) {//非阻塞模式下，EAGAIN/EWOULDBLOCK 表示暂时没有数据可读，不算错误
            LOG_WARN("ClientSession", "recv 错误 fd=", fd(), " errno=", errno);
            doClose();
        }
    }
}

void ClientSession::handleError() {  // 连接出错：直接走统一下线流程
    LOG_WARN("ClientSession", "连接错误 fd=", fd());
    doClose();
}
void ClientSession::handleClose() {  // 对端断开的正常路径
    LOG_INFO("ClientSession", "连接关闭 fd=", fd());
    doClose();
}

int ClientSession::fd() const {  // 连接对象可能已释放，取不到就返回 -1
    return conn_ ? conn_->fd() : -1;
}

bool ClientSession::sendMessage(const ProtocolMessage& msg) {  // 先序列化再发，失败返回 false
    if (!conn_ || !conn_->connected()) return false;//连接对象不存在或已断开，直接返回 false
    std::string data = msg.serialize();//序列化成一行 JSON
    return sendRaw(data);//发送原始字节
}

bool ClientSession::sendRaw(const std::string& data) {  // 直接发原始字节，返回是否发出
    if (!conn_ || !conn_->connected()) return false;
    ssize_t ret = conn_->send(data);
    return ret > 0;
}

void ClientSession::setRtpInfo(const std::string& addr, int port) {  // 记录客户端上报的收流地址和端口
    rtpAddr_ = addr;
    rtpPort_ = port;
}

std::string ClientSession::peerAddress() const {  // 对端 IP，中继匹配和日志都要用
    return conn_ ? conn_->peerAddress() : "";//连接对象存在就返回对端地址，否则返回空字符串
}

// 按换行符切出完整消息 → 解析 → 分发；带 64KB/256KB 上限防内存打爆
void ClientSession::processBuffer() {
    // 读缓冲上限：单条消息 64KB、缓冲区总量 256KB。
    // 原实现只按 '\n' 切分，没有任何上限 —— 客户端连上后持续发送不含换行的
    // 数据流，readBuf_ 就会无限增长直到 OOM，而服务端是单线程，等于整服挂掉。
    static const size_t kMaxLineLength = 64 * 1024;
    static const size_t kMaxBufferSize = 256 * 1024;

    if (readBuf_.size() > kMaxBufferSize) {//缓冲区超过上限，直接断开连接
        LOG_WARN("ClientSession", "读缓冲区超过上限，断开连接 fd=", fd(),
                 " size=", readBuf_.size());
        readBuf_.clear();
        doClose();
        return;
    }

    size_t pos;//查找换行符位置
    while ((pos = readBuf_.find('\n')) != std::string::npos) {//找到换行符就切包 std::string::npos 无效位置
        // 单条消息过长：多半是恶意构造或客户端协议错乱，直接断开
        if (pos > kMaxLineLength) {
            LOG_WARN("ClientSession", "单条消息超过上限，断开连接 fd=", fd(),
                     " len=", pos);
            readBuf_.clear();
            doClose();
            return;
        }

        std::string line = readBuf_.substr(0, pos);//取出一行消息
        readBuf_.erase(0, pos + 1);//删除已处理的部分，包括换行符 取出一行就删掉一行

        // 去掉可能的回车符
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();//删除回车符
        }
        if (line.empty()) continue;

        try {
            ProtocolMessage msg = ProtocolMessage::deserialize(line);//解析 JSON 成 ProtocolMessage
            if (msg.type.empty()) {
                LOG_WARN("ClientSession", "解析出空消息类型 fd=", fd());
                continue;
            }
            // 记录日志：收到消息的 fd 和类型
            LOG_DEBUG("ClientSession", "收到: fd=", fd(), " type=", msg.type);
            if (dispatcher_) {//分发给 MessageDispatcher 处理
                // 这里用 shared_from_this() 传递 shared_ptr<ClientSession>，保证在分发处理期间本对象不会被析构
                dispatcher_->dispatch(shared_from_this(), msg);
            }
        } catch (const std::exception& e) {//解析异常：记录日志并回一条 error 给客户端
            LOG_ERROR("ClientSession", "消息解析异常: ", e.what(), " fd=", fd());//解析异常，记录日志
            sendMessage(ProtocolMessage::errorResp("", 30, "消息格式错误"));//回一条 error 给客户端
        }
    }
}
 

// 统一收尾：通知同房间 → 注销会话 → 注销 epoll → 关 fd
// 保命引用：本函数会从 SessionManager::sessions_ 和 EventLoop::handlers_
// 两处 erase 掉对本对象的 shared_ptr，而这两处就是全部持有者。不在这里
// 延长生命周期的话，removeHandler() 返回的瞬间 this 就被析构，接下来的
// conn_->forceClose()、closeCallback_、username_ 全是访问已释放内存。
// 这是"任何一次断开都会走"的路径，不是偶发。
void ClientSession::doClose() {  
    auto self = shared_from_this();//保命引用，防止本函数执行过程中对象被析构

    int currentFd = fd();//获取当前 fd
    if (currentFd < 0) return;

    // 如果用户在房间中，通知其他成员
    if (roomId_ != 0) {
        Room* room = roomMgr_->findRoom(roomId_);//查找当前房间
        if (room) {//房间存在，通知其他成员
            ProtocolMessage leftMsg = ProtocolMessage::userLeft(roomId_, userId_, username_);
           
            auto others = room->getOtherMembers(userId_);//获取房间中除自己外的其他成员
            for (const auto& other : others) {//遍历所有成员
                other->sendMessage(leftMsg);//发送用户离开消息
            }
            // 掉线时如果自己正在共享，必须释放共享位并通知剩下的人。
            // 否则旧房永久显示「有人在共享」，其他人都开不了（共享接力死锁）。
            if (room->sharingUserId() == userId_) {
                room->setSharingUserId(0);
                ProtocolMessage resetMsg = ProtocolMessage::shareState(
                    roomId_, 0, std::string());
                for (const auto& other : others) {
                    other->sendMessage(resetMsg);
                }
            }
        }
        roomMgr_->leaveRoom(userId_);//离开房间，清理房间成员，如果房间空了就顺手删掉
        roomId_ = 0;
    }

    // 从 SessionManager 移除
    if (sessionMgr_) {
        sessionMgr_->removeSession(currentFd);
    }

    // 从 EventLoop 移除
    if (loop_) {
        loop_->removeHandler(currentFd);
    }

    // 关闭连接
    if (conn_) {
        conn_->forceClose();
    }

    // 触发关闭回调
    if (closeCallback_) {
        closeCallback_(currentFd);
    }

    LOG_INFO("ClientSession", "会话清理完成 fd=", currentFd,
             " user=", username_.empty() ? "(未登录)" : username_);
}

