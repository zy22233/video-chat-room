// 【文件作用】Reactor 核心：封装 epoll，维护「fd → Handler」映射，事件到来时多态分发
/**
 * @file    EventLoop.h
 * @brief   事件循环（Day 05 综合案例 - Reactor模式）
 * @author  heqingde
 * @date    2025-07-21
 */
#pragma once

#include "IEventHandler.h"
#include "../utils/Logger.h"
#include <sys/epoll.h>
#include <unistd.h>
#include <memory>
#include <unordered_map>
#include <vector>
#include <functional>
#include <atomic>
#include <thread>
#include <mutex>

/**
 * EventLoop 事件循环类
 *
 * 核心职责：
 * 1. 封装 epoll，提供统一的 IO 多路复用接口
 * 2. 管理 IEventHandler 的注册、修改和移除
 * 3. 事件分发：通过多态调用具体 Handler 的处理函数
 *
 * 设计模式：Reactor（反应器模式）
 */
class EventLoop {
public:
    EventLoop();                    // 构造：epoll_create1 建 epoll 实例
    ~EventLoop();                   // 析构：close 掉 epollfd

    // 禁止拷贝构造，拷贝赋值：epollfd 唯一，不能有两个对象管同一个
    EventLoop(const EventLoop&) = delete;
    EventLoop& operator=(const EventLoop&) = delete;
    // 禁止移动构造，移动赋值
    EventLoop(EventLoop&&) = delete;
    EventLoop& operator=(EventLoop&&) = delete;

    // 把 fd 注册进 epoll，并记下它的事件处理器
    void registerHandler(int fd, uint32_t events, std::shared_ptr<IEventHandler> handler);

    // 改关注的事件（比如从只读改成读+写）
    void modifyEvents(int fd, uint32_t events);

    // 从 epoll 和映射表里摘掉 fd（不在 loop 线程会自动转投递）
    void removeHandler(int fd);

    // 主循环：epoll_wait 阻塞 → 分发事件 → 执行投递任务
    void loop();

    // 置 running_=false，让 loop() 尽快退出
    void stop();

    // 线程安全投递任务：本线程就是 loop 线程则立即执行
    void runInLoop(std::function<void()> task);

    // 判断当前线程是不是 loop 线程
    bool isInLoopThread() const;

private:
    static constexpr int MAX_EVENTS = 128;// 一次 epoll_wait 最多取多少个就绪事件

    int epollfd_;                                             // epoll 实例 fd
    std::atomic<bool> running_{false};                         // 循环是否在跑（信号处理里会改）
    std::unordered_map<int, std::shared_ptr<IEventHandler>> handlers_; // fd → 处理器
    std::vector<std::function<void()>> pendingTasks_;          // 跨线程投递过来的任务
    std::mutex taskMutex_;                                     // 保护 pendingTasks_
    std::thread::id loopThreadId_;                             // loop 所在线程 id

    void processPendingTasks();     // 把任务表整体换出来再逐个执行，缩短持锁时间
    void doRemoveHandler(int fd);   // 删除的真正实现，必须在 loop 线程里跑
};

