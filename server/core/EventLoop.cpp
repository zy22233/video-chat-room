// 【文件作用】EventLoop 的实现：创建一个epoll监听所有的套接字fd，实现epoll 的增删改查 + 事件分发 + 跨线程任务队列
/**
 * @file    EventLoop.cpp
 * @brief   事件循环实现
 */
#include "EventLoop.h"
#include <errno.h>
#include <iostream>

EventLoop::EventLoop() {  // 建 epoll 实例，失败直接抛异常，不带病运行
    epollfd_ = epoll_create1(EPOLL_CLOEXEC);//创建一个epoll内核盯着fd
    if (epollfd_ < 0) {//没创建或创建失败
        LOG_ERROR("EventLoop", "epoll_create1 失败");
        throw std::runtime_error("epoll_create1 failed");
    }
}

EventLoop::~EventLoop() {  // 关掉 epollfd
    if (epollfd_ >= 0) {
        ::close(epollfd_);
    }
}

//注册处理器
void EventLoop::registerHandler(int fd, uint32_t events,
                                std::shared_ptr<IEventHandler> handler) {  // 先挂 epoll 再存映射，顺序反了会丢事件
    struct epoll_event ev;
    ev.events = events;//存事件
    ev.data.fd = fd;//存fd对象

    if (epoll_ctl(epollfd_, EPOLL_CTL_ADD, fd, &ev) < 0) {
        LOG_ERROR("EventLoop", "epoll_ctl ADD 失败, fd=", fd);
        return;
    }

    handlers_[fd] = std::move(handler);
    LOG_DEBUG("EventLoop", "注册处理器 fd=", fd);
}

//更改fd
void EventLoop::modifyEvents(int fd, uint32_t events) {  // 只改关注的事件，不动 handler 映射
    struct epoll_event ev;
    ev.events = events;
    ev.data.fd = fd;

            //epoll 实例的 fd    添加监听
    if (epoll_ctl(epollfd_, EPOLL_CTL_MOD, fd, &ev) < 0) {
        LOG_ERROR("EventLoop", "epoll_ctl MOD 失败, fd=", fd);
    }
}

//删掉监听的fd
void EventLoop::removeHandler(int fd) {  // 保证删除一定发生在 loop 线程
    // 如果不在 loop 线程，投递任务到 loop 线程执行
    if (!isInLoopThread()) {
        runInLoop([this, fd]() { this->doRemoveHandler(fd); });
        return;
    }
    doRemoveHandler(fd);
}

//查找并删除处理器
void EventLoop::doRemoveHandler(int fd) {  // epoll DEL + map erase，handler 在这里被释放
    auto it = handlers_.find(fd);//查找这个handler
    if (it == handlers_.end()) return;//没找到泽返回

    epoll_ctl(epollfd_, EPOLL_CTL_DEL, fd, nullptr);//在epoll中删掉fd并置空
    handlers_.erase(it);//从表中删掉记录
    LOG_DEBUG("EventLoop", "移除处理器 fd=", fd);
}

void EventLoop::loop() {  // 主循环：一次 epoll_wait → 分发事件 → 清任务队列
    running_ = true;
    loopThreadId_ = std::this_thread::get_id();
    struct epoll_event events[MAX_EVENTS];

    LOG_INFO("EventLoop", "事件循环已启动");

    while (running_) {
        //停下线程进入睡眠状态，epoll阻塞检查所有fd，有新动态的进入就绪态，把所有就绪的fd个数返回到nfds
        int nfds = epoll_wait(epollfd_, events, MAX_EVENTS, -1);
        if (nfds < 0) {
            if (errno == EINTR) continue;
            LOG_ERROR("EventLoop", "epoll_wait 错误, errno=", errno);
            break;
        }

        for (int i = 0; i < nfds; ++i) {
            int fd = events[i].data.fd;//取出具体 的fd
            uint32_t ev = events[i].events;//取出这个fd发生的事件码

            auto it = handlers_.find(fd);//查表找处理器
            if (it == handlers_.end()) continue;

            auto& handler = it->second;

            // 先处理错误和关闭
            if (ev & (EPOLLERR | EPOLLHUP)) {
                handler->handleError();
                continue;
            }
            //对端关闭了连接
            if (ev & EPOLLRDHUP) {
                handler->handleClose();
                continue;
            }
            //可读
            if (ev & EPOLLIN) {
                handler->handleRead();
            }
            //可写
            if (ev & EPOLLOUT) {
                handler->handleWrite();
            }
        }

        // 处理投递的任务
        processPendingTasks();
    }

    LOG_INFO("EventLoop", "事件循环已停止");
}

void EventLoop::stop() {  // 只置标志，等这次 epoll_wait 返回后退出
    running_ = false;
}

// 本线程直接执行，跨线程入队等 loop 线程处理
void EventLoop::runInLoop(std::function<void()> task) {  
    if (isInLoopThread()) {//是否是loop线程
        task();
    } else {//不是则上锁放进跨线程任务中
        std::lock_guard<std::mutex> lock(taskMutex_);
        pendingTasks_.push_back(std::move(task));
    }
}

// 比较当前线程 id 与 loop 线程 id
bool EventLoop::isInLoopThread() const {  
    return std::this_thread::get_id() == loopThreadId_;
}

 // swap 出任务再执行，避免持锁跑用户代码
void EventLoop::processPendingTasks() { 
    std::vector<std::function<void()>> tasks;
    {
        std::lock_guard<std::mutex> lock(taskMutex_);//上锁
        tasks.swap(pendingTasks_);//把跨线程投递过来的任务放进时间循环中处理
    }
    for (auto& task : tasks) {
        task();
    }
}

