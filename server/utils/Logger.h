// 【文件作用】单例日志器：按等级过滤，线程安全地打印「时间 + 等级 + 模块 + 内容」
/**
 * @file    Logger.h
 * @brief   简单日志系统（Day 01 综合案例）
 * @author  heqingde
 * @date    2025-07-21
 * 
 * 根据不同事件给他们设定对应的等级，声明定义会用到的库函数，自定义的事件函数
 * 目的，最后服务器会根据用户的行为 打印出何时何事件何物干了何事
 * 设立一个简短的日志系统
 */
#pragma once

#include <iostream>
#include <sstream>
#include <string>
#include <mutex>
#include <chrono>
#include <iomanip>

/**
 * 日志级别枚举（数值越大越严重，低于当前阈值的直接丢弃）
 */
enum class LogLevel {
    DEBUG = 0,   // 调试细节
    INFO  = 1,   // 正常流程
    WARN  = 2,   // 可恢复的异常
    ERROR = 3    // 出错但进程还活着
};

/**
 * 简单线程安全日志类
 * 使用单例模式，支持级别控制和格式化输出
 * 
 */
class Logger {
public:
    // 单例：C++11 局部静态保证只构造一次且线程安全
    static Logger& instance() {
        static Logger inst;
        return inst;
    }

    //设置级别
    void setLevel(LogLevel level) { level_ = level; }

    // 核心输出：过滤等级 → 加锁 → 打时间/等级/模块 → 展开变参
    template<typename... Args>
    void log(LogLevel level, const std::string& tag, Args&&... args) {
        if (level < level_) return;
        std::lock_guard<std::mutex> lock(mutex_);//上锁
        std::cout << "[" << timestamp() << "]"
                  << "[" << levelString(level) << "]"
                  << "[" << tag << "] ";//当前改动者
        (std::cout << ... << args);//打印动作   把 << 这个操作，沿着参数包里的每个参数依次串起来  一元右折叠
        std::cout << std::endl;
    }

    //设置对应事件的级别 
    template<typename... Args>
    void debug(const std::string& tag, Args&&... args) {//debug 0
        log(LogLevel::DEBUG, tag, std::forward<Args>(args)...);
    }

    template<typename... Args>
    void info(const std::string& tag, Args&&... args) { //INFO  = 1,
        log(LogLevel::INFO, tag, std::forward<Args>(args)...);
    }

    template<typename... Args>
    void warn(const std::string& tag, Args&&... args) {//WARN  = 2,
        log(LogLevel::WARN, tag, std::forward<Args>(args)...);
    }

    template<typename... Args>
    void error(const std::string& tag, Args&&... args) { //ERROR = 3
        log(LogLevel::ERROR, tag, std::forward<Args>(args)...);
    }

private:
    Logger() : level_(LogLevel::INFO) {}          // 默认只打 INFO 及以上
    ~Logger() = default;                          // 进程退出时随静态对象销毁
    Logger(const Logger&) = delete;  //禁止拷贝构造
    Logger& operator=(const Logger&) = delete;   //禁止拷贝赋值

    std::mutex mutex_;  //互斥锁
    LogLevel level_;    // 当前输出阈值

    // 生成 "YYYY-MM-DD HH:MM:SS" 时间戳
    std::string timestamp() const {
        auto now = std::chrono::system_clock::now();  //获取当前时刻
        auto t = std::chrono::system_clock::to_time_t(now);  //转换成C语言中的 time_t格式
        std::tm tm{};  //tm结构体清0
        localtime_r(&t, &tm);  //把1970至今的秒数转换后存进  tm中
        std::ostringstream oss; //创建一个写缓冲区   
        oss << std::put_time(&tm, "%Y-%m-%d %H:%M:%S");//往缓冲区中按照格式写
        return oss.str();//返回出字符串格式
    }

    // 等级枚举 → 打印用的定宽字符串
    const char* levelString(LogLevel level) const {//根据等级打印对应的事件
        switch (level) {
            case LogLevel::DEBUG: return "DEBUG";//调试
            case LogLevel::INFO:  return "INFO ";//信息
            case LogLevel::WARN:  return "WARN ";//警告
            case LogLevel::ERROR: return "ERROR";//错误
            default: return "UNKNOWN";
        }
    }
};

// 便捷宏：LOG_INFO("模块", "内容", 变量...) 一行搞定
#define LOG_DEBUG(tag, ...) Logger::instance().debug(tag, __VA_ARGS__)
#define LOG_INFO(tag, ...)  Logger::instance().info(tag, __VA_ARGS__)
#define LOG_WARN(tag, ...)  Logger::instance().warn(tag, __VA_ARGS__)
#define LOG_ERROR(tag, ...) Logger::instance().error(tag, __VA_ARGS__)

