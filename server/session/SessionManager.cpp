// 【文件作用】SessionManager 的实现：维护 fd→会话、用户名→fd 两张表，全部加锁
//实现添加会话，移除会话，根据fd查找会话，根据用户名查找会话，根据userId查找会话，判断用户名是否在线，
//获取所有会话的副本，获取当前在线会话数等功能

/**
 * @file    SessionManager.cpp
 * @brief   SessionManager 实现
 */
#include "SessionManager.h"

//同时写两张索引，已登录的才写用户名表
void SessionManager::addSession(std::shared_ptr<ClientSession> session) {  
    if (!session) return;//没有会话直接返回
    std::lock_guard<std::mutex> lock(mutex_);//上锁
    sessions_[session->fd()] = session;//                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                
    if (!session->username().empty()) {
        usernameMap_[session->username()] = session->fd();
    }
    LOG_INFO("SessionManager", "添加会话 fd=", session->fd(),
             " 当前会话数=", sessions_.size());
}

// 两张索引一起删，避免留下悬空记录
void SessionManager::removeSession(int fd) {  
    std::lock_guard<std::mutex> lock(mutex_);
    auto it = sessions_.find(fd);
    if (it == sessions_.end()) return;
    auto session = it->second;
    if (!session->username().empty()) {
        usernameMap_.erase(session->username());
    }
    sessions_.erase(it);
    LOG_INFO("SessionManager", "移除会话 fd=", fd,
             " 当前会话数=", sessions_.size());
}

std::shared_ptr<ClientSession> SessionManager::findByFd(int fd) {  // epoll 事件进来时按 fd 查会话
    std::lock_guard<std::mutex> lock(mutex_);
    auto it = sessions_.find(fd);
    return (it != sessions_.end()) ? it->second : nullptr;
}

std::shared_ptr<ClientSession> SessionManager::findByUsername(const std::string& username) {  // 先查用户名表拿到 fd，再回查会话表
    std::lock_guard<std::mutex> lock(mutex_);
    auto it = usernameMap_.find(username);
    if (it == usernameMap_.end()) return nullptr;
    auto sit = sessions_.find(it->second);
    return (sit != sessions_.end()) ? sit->second : nullptr;
}

std::shared_ptr<ClientSession> SessionManager::findByUserId(int userId) {  // 没有反查索引，只能线性遍历
    std::lock_guard<std::mutex> lock(mutex_);
    for (const auto& pair : sessions_) {
        if (pair.second->userId() == userId) {
            return pair.second;
        }
    }
    return nullptr;
}

bool SessionManager::isUsernameOnline(const std::string& username) const {  // 用户名表里有就是在线，用于防重复登录
    std::lock_guard<std::mutex> lock(mutex_);
    return usernameMap_.count(username) > 0;
}

std::vector<std::shared_ptr<ClientSession>> SessionManager::allSessions() const {  // 拷一份出来再返回，避免遍历时表被改
    std::lock_guard<std::mutex> lock(mutex_);
    std::vector<std::shared_ptr<ClientSession>> result;
    for (const auto& pair : sessions_) {
        result.push_back(pair.second);
    }
    return result;
}

size_t SessionManager::sessionCount() const {  // 当前在线会话数
    std::lock_guard<std::mutex> lock(mutex_);
    return sessions_.size();
}

