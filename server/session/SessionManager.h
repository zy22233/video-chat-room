// 【文件作用】会话表：fd → 会话、用户名 → fd 双向索引，负责会话的增删查
/**
 * @file    SessionManager.h
 * @brief   会话管理器（Day 08 综合案例 - 用户会话管理）
 * @author  heqingde
 * @date    2025-07-21
 */
#pragma once

#include "ClientSession.h"
#include "../utils/Logger.h"
#include <unordered_map>
#include <map>
#include <memory>
#include <mutex>

/**
 * SessionManager 会话管理器
 *
 * 容器选择：
 * - sessions_: unordered_map<int, shared_ptr<ClientSession>>  fd -> session
 * - usernameMap_: map<string, int>  username -> fd
 *
 * 使用 shared_ptr 管理会话生命周期，weak_ptr 可用于观察
 */
class SessionManager {
public:
    SessionManager() = default;      // 两张表都是空表，无需额外初始化
    ~SessionManager() = default;     // shared_ptr 自动释放剩余会话

    // 禁止拷贝：会话表是全局唯一的一份
    SessionManager(const SessionManager&) = delete;
    SessionManager& operator=(const SessionManager&) = delete;

    // 新增会话：同时写 fd→session 和 用户名→fd 两个索引
    void addSession(std::shared_ptr<ClientSession> session);

    // 删除会话：两张索引一起摘，缺一个就会留下野数据
    void removeSession(int fd);

    // 按 fd 查（epoll 事件进来时最常用）
    std::shared_ptr<ClientSession> findByFd(int fd);

    // 按用户名查（登录去重、定向发消息）
    std::shared_ptr<ClientSession> findByUsername(const std::string& username);

    // 按 userId 查（房间广播时用，只能线性遍历）
    std::shared_ptr<ClientSession> findByUserId(int userId);

    // 该用户名是否已在线（防重复登录）
    bool isUsernameOnline(const std::string& username) const;

    // 取所有会话的副本：避免遍历时表被修改
    std::vector<std::shared_ptr<ClientSession>> allSessions() const;

    // 当前在线会话数
    size_t sessionCount() const;

private:
    mutable std::mutex mutex_;   // 保护两张表（const 方法也要锁）    
    std::map<std::string, int> usernameMap_; // username -> fd
    std::unordered_map<int, std::shared_ptr<ClientSession>> sessions_;
};

