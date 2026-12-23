// 【文件作用】账号库：把 users.txt（一行「用户名:密码」）读进内存，提供增/查/校验
/**
 * @file    UserStore.h
 * @brief   账号持久化（第一档：明文行格式）
 *
 * 文件格式：每行 `用户名:密码`，UTF-8，以 \n 结尾。
 *
 * 为什么不用 JSON：common/protocol.cpp 里的 JSON 解析有已知的死循环缺陷（缺陷清单 D01），
 * 拿它来解析账号文件风险太大。一行一条、按冒号切三段，是最难出错的格式。
 *
 * 为什么启动时整体加载、而不是登录时读文件：
 * 服务端跑在单线程 epoll 事件循环里（EventLoop），文件 I/O 是同步阻塞的，
 * 每次登录都读盘会拖慢同一时刻所有连接的心跳。
 *
 * 【安全边界】密码是明文存储。仅限内网演示，不要把这个服务挂到公网
 * （判据：不认识的人能不能连到 8888 端口）。上公网前必须换成盐哈希 + token 校验。
 */
#pragma once

#include <string>
#include <unordered_map>
#include <cstddef>

namespace UserStore {
struct Entry {
    std::string password;   // 明文密码（演示用，生产必须换成哈希）
};

// 启动时整体加载：清空旧表 → 逐行解析 → 坏行只跳过；文件不存在也算成功
bool load(const std::string &path);

// 新增账号：先落盘成功、再进内存，避免「内存有、文件没有」
bool add(const std::string &username, const std::string &password);

bool exists(const std::string &username);   // 用户名是否已注册
const Entry *find(const std::string &username); // 取账号条目，不存在返回 nullptr

/// 当前内存中的账号数量
std::size_t count();

/// 校验密码（账号不存在返回 false，不会和空密码误判）
bool verify(const std::string &username, const std::string &password);

// 用户名合法性：非空且不含 ':' 或换行，否则会把文件的行格式搞坏
bool isValidUsername(const std::string &username);

} // namespace UserStore

