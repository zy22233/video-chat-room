// 【文件作用】事件处理接口：EventLoop 只认这个接口，用多态把 fd 上的事件发给具体实现
/**
 * @file    IEventHandler.h
 * @brief   事件处理接口（Day 05 多态与Reactor核心）
 * @author  heqingde
 * @date    2025-07-21
 */
#pragma once

#include <cstdint>

/**
 * IEventHandler 接口
 * Reactor 模式的核心组件，所有需要处理 epoll 事件的类都必须实现此接口
 *
 * 设计要点：
 * 1. 纯虚函数定义统一接口
 * 2. 虚析构函数确保正确析构派生类
 * 3. EventLoop 通过多态分发事件到具体实现
 */
class IEventHandler {
public:
    virtual ~IEventHandler() = default;    // 虚析构：删基类指针时才能析构派生类

    virtual void handleRead() = 0;         // fd 可读（EPOLLIN）：收数据或 accept

    virtual void handleWrite() = 0;        // fd 可写（EPOLLOUT）：把没发完的数据补发

    virtual void handleError() = 0;        // 出错（EPOLLERR/EPOLLHUP）：一般直接清理

    virtual void handleClose() = 0;        // 对端断开（EPOLLRDHUP）：走关闭流程

    virtual int fd() const = 0;            // 返回自己管的 fd，EventLoop 拿它当查找的 key
};

