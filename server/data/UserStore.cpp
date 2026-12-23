// 【文件作用】UserStore 的实现：users.txt 一行一条账号，整体加载进内存，写入先落盘
//实现登录时候的验证逻辑,加载账号库文件；注册新增账号；判断账号是否存在；
//查找账号条目；获取当前内存中的账号数量；校验密码；判断用户名合法性等功能
/**
 * @file    UserStore.cpp
 * @brief   账号持久化实现
 */
#include "UserStore.h"
#include "../utils/Logger.h"

#include <fstream>
#include <vector>

namespace {//内部匿名命名空间，避免全局变量被外部访问
// 内存中的账号表，key=用户名，value=密码条目
std::unordered_map<std::string, UserStore::Entry> g_users;
std::string g_path;// 账号文件路径，add() 时落盘用

// 单线程 Reactor（EventLoop），这里不加锁。
// 若将来把 dispatcher 挪到线程池，这个全局表和 UserStore::add 都要加 mutex。

 // 去掉首尾空白，防止手写的账号文件带空格
std::string trim(const std::string &s) 
{
    const char *ws = " \t\r\n";//换行符也算空白，防止 Windows 下的 CRLF 损坏账号文件
    const auto b = s.find_first_not_of(ws);//找到第一个不是空白字符的位置并返回该下标
    if (b == std::string::npos) {//如果字符串中没有非空白字符，则返回 npos，表示整个字符串都是空白字符
        return {};
    }
    const auto e = s.find_last_not_of(ws);//找到最后一个不是空白字符的位置并返回该下标
    return s.substr(b, e - b + 1);//返回去掉首尾空白的子字符串
}

} // namespace

namespace UserStore {// UserStore 命名空间,可以被外部访问

//账号库的实现，主要是对账号文件的加载、添加、查找和验证密码等操作
bool load(const std::string &path) 
{
    g_path = path;
    g_users.clear();//清空旧表

    std::ifstream in(path);//打开文件流
    if (!in) {//文件不存在或无法打开
        // 首次运行没有文件是正常情况，不能当错误
        LOG_INFO("UserStore", "账号文件不存在，以空库启动: ", path);
        return true;
    }

    std::string line;//每次读取一行
    int lineNo = 0;//行号计数器
    int badLines = 0;//坏行计数器
    while (std::getline(in, line)) {//逐行读取文件内容
        ++lineNo;//行号计数器加1
        if (line.empty() || line[0] == '#') {
            continue;//空行或注释行直接跳过
        }

        const auto pos = line.find(':');//查找冒号分隔符的位置
        if (pos == std::string::npos || pos == 0) {//如果没有找到冒号或者冒号在第一位，说明格式错误
            // 坏行只跳过，不能让一条脏数据导致整个账号库加载失败
            ++badLines;
            LOG_WARN("UserStore", "跳过格式错误的行 ", lineNo);//记录日志，提示跳过了格式错误的行
            continue;
        }

        const std::string name = trim(line.substr(0, pos));
        const std::string pass = trim(line.substr(pos + 1));
        if (name.empty()) {
            ++badLines;
            continue;
        }
        g_users[name] = Entry{ pass };
    }

    //加载账号成功，写进日志
    LOG_INFO("UserStore", "已加载账号 ", g_users.size(), " 条，跳过坏行 ", badLines, " 条，来自 ", path);
    return true;
}

// 新增账号：先落盘成功、再进内存，避免「内存有、文件没有」
bool add(const std::string &username, const std::string &password)  
{
    if (!isValidUsername(username)) {
        LOG_WARN("UserStore", "非法用户名，拒绝写入: ", username);
        return false;
    }
    if (g_users.count(username) > 0) {//如果用户名已存在，拒绝写入
        return false;
    }
    if (g_path.empty()) {//如果没有指定账号文件路径，无法保存账号
        LOG_ERROR("UserStore", "还没有调用 load() 指定文件路径，无法保存账号");
        return false;
    }

    //打开文件追加写进账号信息，避免重启后账号丢失
    std::ofstream out(g_path, std::ios::app);//app   以追加模式打开文件流
    if (!out) {//如果文件无法打开，写入失败
        LOG_ERROR("UserStore", "账号文件无法写入: ", g_path);
        return false;
    }
    out << username << ':' << password << '\n';//写入账号文件，格式为 "用户名:密码"
    out.flush();//强制刷新缓冲区
    if (!out) {//打开后写入了但后面又失败了
        LOG_ERROR("UserStore", "账号写入失败（磁盘满或权限不足）: ", g_path);
        return false;
    }

    // 内存表也要更新，避免重启后账号丢失
    g_users[username] = Entry{ password };
    LOG_INFO("UserStore", "账号已落盘: ", username, "（当前 ", g_users.size(), " 条）");
    return true;
}

// 查表判断账号是否已存在
bool exists(const std::string &username)  
{
    return g_users.count(username) > 0;//count() 返回指定键的元素个数，若存在返回 1，否则返回 0
}

// 查找账号条目，不存在返回 nullptr
const Entry *find(const std::string &username)  
{
    auto it = g_users.find(username);//查找指定键的元素，返回一个迭代器，若不存在则返回 g_users.end()
    return it == g_users.end() ? nullptr : &it->second;//如果找不到，返回 nullptr；否则返回指向 Entry 的指针
}

// 当前内存里的账号条数
std::size_t count() 
{
    return g_users.size();//返回当前内存中账号表的大小，即账号条数
}

// 账号存在且密码相等才算通过
bool verify(const std::string &username, const std::string &password)  
{
    const Entry *e = find(username);//查找账号条目，如果不存在返回 nullptr
    return e != nullptr && e->password == password;//如果账号存在且密码匹配，返回 true；否则返回 false
}

// 用户名合法性：非空且不含 ':' 或换行，否则会把文件的行格式搞坏
bool isValidUsername(const std::string &username)  
{
    if (username.empty()) {
        return false;
    }
    return username.find(':') == std::string::npos
        && username.find('\n') == std::string::npos
        && username.find('\r') == std::string::npos
        ;
}

} // namespace UserStore

