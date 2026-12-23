// 【文件作用】信令协议：一条消息 = 一行 JSON + '\n'，负责序列化/反序列化和各类消息的构造
/**
 * @file    protocol.h
 * @brief   视频会议信令协议定义 - JSON序列化/反序列化/消息工厂
 * @author  heqingde (911683831@qq.com)
 * @date    2025-07-19
 */
#ifndef PROTOCOL_H
#define PROTOCOL_H

/**
 * HyperServer(项目一) 和 VideoClient(项目三) 共用的信令协议解析库
 *
 * 消息格式: JSON文本，以换行符 \n 分隔
 * 传输方式: TCP长连接
 *
 * 使用方法:
 *   // 序列化（构建消息）
 *   auto msg = ProtocolMessage::loginRequest("zhangsan", "hash123");
 *   std::string json = ProtocolMessage::serialize(msg);
 *   send(socket, json.data(), json.size());
 *
 *   // 反序列化（解析消息）
 *   std::string received = recvLine(socket);  // 读取一行JSON
 *   auto msg = ProtocolMessage::deserialize(received);
 *   if (msg.type == "login_resp" && msg.code == 0) { ... }
 */

#include <string>
#include <unordered_map>
#include <vector>
#include <cstdint>
#include <sstream>
#include <stdexcept>
#include <functional>

// ==================== ProtocolMessage 结构体 ====================

/**
 * 信令协议消息结构体
 * 所有字段使用std::string便于JSON序列化，数值字段用stoi/stoi转换
 */
struct ProtocolMessage {
    // --- 消息类型 ---
    std::string type;            // 消息类型: "login", "login_resp", "create_room" 等

    // --- 通用字段 ---
    int code = 0;               // 响应码: 0=成功, 其他=错误
    std::string message;        // 响应描述
    std::string session_token;  // 会话令牌

    // --- 用户字段 ---
    std::string username;        // 用户名
    std::string password_hash;   // 密码哈希（当前实现里就是明文密码）
    int user_id = 0;            // 用户ID

    // --- 会议室字段 ---
    int room_id = 0;            // 会议室ID
    std::string room_name;      // 会议室名称

    // --- 视频参数 (SDP) ---
    std::string from;           // 发送者用户名
    std::string to;             // 接收者用户名
    std::string codec;          // 编解码器: "H264"
    int width = 0;              // 视频宽度
    int height = 0;             // 视频高度
    int payload_type = 0;       // RTP payload type
    int framerate = 0;          // 帧率
    int rtp_port = 0;           // RTP端口
    int relay_port = 0;         // 服务器RTP中继端口
    std::string rtp_host;       // RTP地址

    // --- 用户列表 ---
    std::vector<std::pair<int, std::string>> users;  // (user_id, username) 列表
    std::vector<std::string> user_list;              // 简单用户名列表（用于 room_users 消息）

    // --- 状态字段 ---
    bool is_host = false;       // 是否为房间主持人

    // --- 错误信息 ---
    std::string error_msg;      // 错误响应的详细描述信息

    // --- 屏幕共享（共享接力：同一时刻只允许一人共享）---
    bool sharing = false;        // share_screen 请求：true=开始共享，false=结束共享
    int sharing_user_id = 0;     // share_state 通知：当前共享者 user_id，0=无人共享
    std::string sharing_user;    // share_state 通知：当前共享者用户名

    // --- Token过期 ---
    int expires_in = 0;         // Token过期时间（秒）

    // ==================== 序列化 ====================

    // 结构体 → 一行 JSON（末尾带 '\n'，空字段不输出，省带宽）
    std::string serialize() const;

    // ==================== 反序列化 ====================

    // 一行 JSON → 结构体（手写状态机，不依赖第三方库）
    static ProtocolMessage deserialize(const std::string &json);

    // ==================== 消息构建工厂 ====================

    // --- 登录相关 ---
    static ProtocolMessage loginRequest(const std::string &username,
                                        const std::string &passwordHash);      // 造 login 请求
    static ProtocolMessage loginResponse(int code, int userId,
                                        const std::string &token, int expiresIn); // 造 login_resp 响应

    // --- 会议室相关 ---
    static ProtocolMessage createRoomRequest(const std::string &token,
                                             const std::string &roomName);     // 造 create_room 请求
    static ProtocolMessage createRoomResponse(int code, int roomId,
                                              const std::string &roomName);    // 造 create_room_resp

    static ProtocolMessage joinRoomRequest(const std::string &token, int roomId); // 造 join_room 请求
    static ProtocolMessage joinRoomResponse(int code, int roomId,
                                            int rtpPort, const std::string &rtpHost); // 造 join_room_resp（带中继地址）
                                            
    static ProtocolMessage roomUsersNotify(int roomId,
                                           const std::vector<std::pair<int, std::string>> &users); // 造 room_users 成员通知

    // --- SDP相关 ---
    static ProtocolMessage sdpOffer(const std::string &from,
                                   const std::string &codec,
                                   int w, int h, int pt, int fps);            // 造 sdp_offer（推流方能力）
    static ProtocolMessage sdpAnswer(const std::string &from,
                                     const std::string &to,
                                     const std::string &codec,
                                     int w, int h, int pt);                   // 造 sdp_answer（收流方确认）

    // --- 用户加入/离开通知 ---
    static ProtocolMessage userJoined(int roomId, int userId, const std::string &username); // 有人进房
    static ProtocolMessage userLeft(int roomId, int userId, const std::string &username);   // 有人离房

    // --- 心跳相关 ---
    static ProtocolMessage heartbeat(const std::string &token);   // 造 heartbeat 请求
    static ProtocolMessage heartbeatResponse();                   // 造 heartbeat_resp

    // --- 离开/退出 ---
    static ProtocolMessage leaveRoomRequest(const std::string &token, int roomId); // 造 leave_room 请求
    static ProtocolMessage logoutRequest(const std::string &token);                // 造 logout 请求

    // --- 广播消息 ---
    static ProtocolMessage broadcastMessage(const std::string &from,
                                           int roomId, const std::string &content); // 房间里转发的聊天内容
    static ProtocolMessage broadcastResponse(int code, const std::string &msg);     // 广播结果回执

    // --- RTP注册 ---
    static ProtocolMessage registerRtpRequest(const std::string &token, int rtpPort); // 客户端上报收流端口
    static ProtocolMessage registerRtpResponse(int code, int relayPort);              // 回中继端口 10001

    // --- 屏幕共享（共享接力）---
    static ProtocolMessage shareRequest(const std::string &token, int roomId, bool start); // start/stop 共享
    static ProtocolMessage shareState(int roomId, int sharingUserId,
                                      const std::string &sharingUser);   // 广播「现在谁在共享」

    // --- 错误响应 ---
    // reqType 为空 → type="error"；否则 type=reqType+"_resp"
    static ProtocolMessage errorResp(const std::string &reqType, int code, const std::string &msg);
};

#endif // PROTOCOL_H

