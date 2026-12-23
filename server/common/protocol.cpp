// 【文件作用】protocol.h 的实现：手工拼 JSON、手写扫描式解析，不依赖任何第三方库
/**
 * @file    protocol.cpp
 * @brief   视频会议信令协议实现 - JSON序列化/反序列化/消息构建
 * @author  heqingde (911683831@qq.com)
 * @date    2025-07-19
 * 
 * {
 *  "user": "admin",
 *
 *   "records": [
 *
 *     {"time": "12:00", "action": "open", "ok": true},
 *
 *     {"time": "12:05", "action": "error", "ok": false}
 *
 *   ]
 *
 *  }
 */
#include "protocol.h"
#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <cstring>

// ==================== 简易JSON序列化 ====================

/**
 * 辅助函数：转义JSON字符串中的特殊字符
 */
// 转义引号/反斜杠/换行/制表符，保证拼出的 JSON 合法  避免破坏JSON结构
static std::string jsonEscape(const std::string &s) {  
    std::string result;
    result.reserve(s.size() + 16);
    for (char c : s) {
        switch (c) {
            case '"':  result += "\\\""; break;//追加\"
            case '\\': result += "\\\\"; break;//追加"\\"
            case '\n': result += "\\n";  break;//追加"\n"
            case '\t': result += "\\t";  break;//追加"\t"
            default:   result += c;
        }
    }
    return result;
}

/**
 * 辅助函数：输出JSON键值对（自动处理逗号分隔）
 */
struct JsonBuilder {
    std::ostringstream ss;
    bool first = true;

    //add函数重载
    // 添加字符串键值对
    void add(const std::string &key, const std::string &value) { 
        if (!first) ss << ",";//不是第一个，补一个逗号再加
        ss << "\"" << key << "\":\"" << jsonEscape(value) << "\"";
        first = false;//标记已经添加过一个键值对了
    }

    // 添加整型键值对
    void add(const std::string &key, int value) {  // 追加整型键值对
        if (!first) ss << ",";
        ss << "\"" << key << "\":" << value;
        first = false;
    }

    // 添加布尔型键值对
    void add(const std::string &key, bool value) {  // 追加布尔键值对
        if (!first) ss << ",";
        ss << "\"" << key << "\":" << (value ? "true" : "false");
        first = false;
    }

    // 添加 pair<id,name> 类型的用户数组
    void add(const std::string &key, const std::vector<std::pair<int, std::string>> &users) {  // 追加 [{"user_id":1,"username":"a"}] 数组
        if (!first) ss << ",";
        ss << "\"" << key << "\":[";
        for (size_t i = 0; i < users.size(); i++) {
            if (i > 0) ss << ",";
            ss << "{\"user_id\":" << users[i].first
               << ",\"username\":\"" << jsonEscape(users[i].second) << "\"}";
        }
        ss << "]";
        first = false;
    }

    // 添加简单字符串数组
    void addStrArray(const std::string &key, const std::vector<std::string> &arr) {  // 追加 ["a","b"] 字符串数组
        if (!first) ss << ",";
        ss << "\"" << key << "\":[";
        for (size_t i = 0; i < arr.size(); i++) {
            if (i > 0) ss << ",";
            ss << "\"" << jsonEscape(arr[i]) << "\"";
        }
        ss << "]";
        first = false;
    }

    std::string str() const { return ss.str(); }  // 取出拼好的 JSON 主体
};

// ==================== ProtocolMessage 序列化 ====================
// 空字段一律不输出，报文更短
std::string ProtocolMessage::serialize() const {  
    JsonBuilder b;
    b.add("type", type);

    // 响应码：响应消息或错误时输出
    if (code != 0 || type.find("_resp") != std::string::npos || type == "error")
        b.add("code", code);
    if (!message.empty()) b.add("message", message);//message非空时输出
    if (!session_token.empty()) b.add("session_token", session_token);//session_token非空时输出
    if (!username.empty()) b.add("username", username);//username非空时输出
    if (!password_hash.empty()) b.add("password_hash", password_hash);//password_hash非空时输出
    if (user_id != 0) b.add("user_id", user_id);//user_id非0时输出
    if (room_id != 0) b.add("room_id", room_id);//room_id非0时输出 
    if (!room_name.empty()) b.add("room_name", room_name);
    if (!from.empty()) b.add("from", from);
    if (!to.empty()) b.add("to", to);
    if (!codec.empty()) b.add("codec", codec);
    if (width != 0) b.add("width", width);
    if (height != 0) b.add("height", height);
    if (payload_type != 0) b.add("payload_type", payload_type);
    if (framerate != 0) b.add("framerate", framerate);
    if (rtp_port != 0) b.add("rtp_port", rtp_port);
    if (relay_port != 0) b.add("relay_port", relay_port);
    if (!rtp_host.empty()) b.add("rtp_host", rtp_host);
    if (expires_in != 0) b.add("expires_in", expires_in);
    if (!users.empty()) b.add("users", users);
    if (!user_list.empty()) b.addStrArray("user_list", user_list);
    if (is_host) b.add("is_host", is_host);
    if (!error_msg.empty()) b.add("error_msg", error_msg);
    if (sharing) b.add("sharing", sharing);
    if (sharing_user_id != 0) b.add("sharing_user_id", sharing_user_id);
    if (!sharing_user.empty()) b.add("sharing_user", sharing_user);

    return "{" + b.str() + "}\n";
}

// ==================== 简易JSON解析器 ====================
/**
 * 辅助函数：跳过空白字符
 */
// 跳过空格/制表/换行，解析每一步都要用
static const char* skipWS(const char *p) {  
    while (*p && std::isspace((unsigned char)*p)) p++;
    return p;
}

/**
 * 辅助函数：提取JSON字符串值（不含引号）
 */
 // 从引号里取字符串并解转义，end 带回新位置
static std::string extractString(const char *p, const char *&end) { 
    if (*p != '"') { end = p; return ""; }// 不是引号开头，返回空字符串
    p++;// 跳过开头的引号

    std::string result;
    while (*p && *p != '"') {// 取到结尾引号或字符串结束
        if (*p == '\\' && *(p+1)) {// 遇到转义符，取下一个字符
            p++;// 跳过反斜杠
            switch (*p) {
                case 'n': result += '\n'; break;// 换行
                case 't': result += '\t'; break;// 制表符
                default:  result += *p;// 其他字符直接追加
            }
        } else {
            result += *p;// 普通字符直接追加
        }
        p++;// 移动到下一个字符
    }
    if (*p == '"') p++;// 跳过结尾的引号
    end = p;// 带回新位置
    return result;
}

/**
 * 辅助函数：提取整数值
 */
static int extractInt(const char *p, const char *&end) {  // 取整数，支持负号
    int sign = 1;
    if (*p == '-') { sign = -1; p++; }
    int val = 0;
    while (*p >= '0' && *p <= '9') {
        val = val * 10 + (*p - '0');
        p++;
    }
    end = p;
    return sign * val;
}

/**
 * 辅助函数：提取布尔值
 */
static bool extractBool(const char *p, const char *&end) {  // 取 true / false
    if (strncmp(p, "true", 4) == 0) { end = p + 4; return true; }
    if (strncmp(p, "false", 5) == 0) { end = p + 5; return false; }
    end = p;
    return false;
}

/**
 * 辅助函数：解析简单字符串数组 ["a", "b", "c"]
 */
static std::vector<std::string> extractStringArray(const char *p, const char *&end) {  // 解析 ["a","b"]，用于 user_list
    std::vector<std::string> result;
    if (*p != '[') { end = p; return result; }
    p++;
    p = skipWS(p);
    while (*p && *p != ']') {
        p = skipWS(p);
        if (*p == ',') { p++; continue; }
        if (*p == '"') {
            std::string val = extractString(p, p);
            result.push_back(val);
        } else {
            p++; // 跳过未知字符
        }
        p = skipWS(p);
    }
    if (*p == ']') p++;
    end = p;
    return result;
}

/**
 * 辅助函数：解析用户对象数组 [{"user_id":1,"username":"alice"}, ...]
 */
static std::vector<std::pair<int, std::string>> extractUserArray(const char *p, const char *&end) {  // 解析 [{"user_id":1,"username":"a"}]，用于 users
    std::vector<std::pair<int, std::string>> result;
    if (*p != '[') { end = p; return result; }
    p++;
    p = skipWS(p);
    while (*p && *p != ']') {
        p = skipWS(p);
        if (*p == ',') { p++; continue; }
        if (*p == '{') {
            // 解析单个用户对象
            p++; // 跳过 {
            int uid = 0;
            std::string uname;
            p = skipWS(p);
            while (*p && *p != '}') {
                p = skipWS(p);
                if (*p == ',') { p++; continue; }
                if (*p == '"') {
                    std::string key = extractString(p, p);
                    p = skipWS(p);
                    if (*p == ':') p++;
                    p = skipWS(p);
                    if (*p == '"') {
                        std::string val = extractString(p, p);
                        if (key == "username") uname = val;
                    } else if (*p == '-' || (*p >= '0' && *p <= '9')) {
                        int val = extractInt(p, p);
                        if (key == "user_id") uid = val;
                    }
                } else {
                    p++;
                }
                p = skipWS(p);
            }
            if (*p == '}') p++;
            if (uid != 0 || !uname.empty()) {
                result.push_back({uid, uname});
            }
        } else {
            p++;
        }
        p = skipWS(p);
    }
    if (*p == ']') p++;
    end = p;
    return result;
}

// ==================== ProtocolMessage 反序列化 ====================

ProtocolMessage ProtocolMessage::deserialize(const std::string &json) {  // 按 key-value 扫描，按值的类型（字符串/数组/数字/布尔）分别处理
    ProtocolMessage msg;
    const char *p = json.c_str();

    // 跳过开头的 {
    p = skipWS(p);
    if (*p == '{') p++;
    else return msg;

    while (*p) {
        p = skipWS(p);
        if (*p == '}') break;
        if (*p == ',') { p++; continue; }

        const char *roundStart = p;   // 本轮起点，用于末尾检查是否前进过

        // 提取 key
        std::string key = extractString(p, p);
        p = skipWS(p);
        if (*p == ':') p++;
        p = skipWS(p);

        // 根据值的类型提取
        if (*p == '"') {
            std::string value = extractString(p, p);

            // 字符串值映射到对应字段
            if (key == "type")          msg.type = value;
            else if (key == "message") msg.message = value;
            else if (key == "session_token") msg.session_token = value;
            else if (key == "username") msg.username = value;
            else if (key == "password_hash") msg.password_hash = value;
            else if (key == "room_name") msg.room_name = value;
            else if (key == "from")     msg.from = value;
            else if (key == "to")       msg.to = value;
            else if (key == "codec")    msg.codec = value;
            else if (key == "rtp_host") msg.rtp_host = value;
            else if (key == "error_msg") msg.error_msg = value;
            else if (key == "sharing_user") msg.sharing_user = value;
        } else if (*p == '[') {
            // 数组类型：根据 key 决定解析方式
            if (key == "users") {
                msg.users = extractUserArray(p, p);
            } else {
                // 默认按字符串数组解析（user_list 等）
                msg.user_list = extractStringArray(p, p);
            }
        } else if (*p == '-' || (*p >= '0' && *p <= '9')) {
            int value = extractInt(p, p);

            if (key == "code")              msg.code = value;
            else if (key == "user_id")      msg.user_id = value;
            else if (key == "room_id")      msg.room_id = value;
            else if (key == "width")        msg.width = value;
            else if (key == "height")       msg.height = value;
            else if (key == "payload_type") msg.payload_type = value;
            else if (key == "framerate")    msg.framerate = value;
            else if (key == "rtp_port")     msg.rtp_port = value;
            else if (key == "relay_port")   msg.relay_port = value;
            else if (key == "expires_in")   msg.expires_in = value;
            else if (key == "sharing_user_id") msg.sharing_user_id = value;
        } else if (strncmp(p, "true", 4) == 0 || strncmp(p, "false", 5) == 0) {
            bool value = extractBool(p, p);
            if (key == "is_host") msg.is_host = value;
            else if (key == "sharing") msg.sharing = value;
        } else if (*p == '{') {
            // 嵌套对象（协议本身没有，但畸形/扩展报文会有）：按括号配平整块跳过。
            // 不跳过的话内层 '}' 会被当成报文结束，后面的 type 就全丢了。
            int depth = 0;
            while (*p) {
                if (*p == '"') {            // 字符串里的 {} 不算括号
                    extractString(p, p);
                    continue;
                }
                if (*p == '{') { ++depth; }
                else if (*p == '}') {
                    if (--depth == 0) { ++p; break; }
                }
                ++p;
            }
        }

        // 任何没被上面分支消费的值（null、非法 key 等）都必须跳过一字节，
        // 否则 p 原地不动，while(*p) 永远成立 —— 一行 {"a":{}} 就能卡死整个服务端。
        if (p == roundStart) ++p;
    }

    return msg;
}

// ==================== 消息构建工厂 ====================

// --- 登录相关 ---

ProtocolMessage ProtocolMessage::loginRequest(const std::string &username,
                                                const std::string &passwordHash) {  // 造 login 请求
    ProtocolMessage msg;
    msg.type = "login";
    msg.username = username;
    msg.password_hash = passwordHash;
    return msg;
}

ProtocolMessage ProtocolMessage::loginResponse(int code, int userId,
                                                 const std::string &token,
                                                 int expiresIn) {  // 造 login_resp 响应
    ProtocolMessage msg;
    msg.type = "login_resp";
    msg.code = code;
    msg.user_id = userId;
    msg.session_token = token;
    msg.expires_in = expiresIn;
    msg.message = (code == 0) ? "ok" : "error";
    return msg;
}

// --- 会议室相关 ---

ProtocolMessage ProtocolMessage::createRoomRequest(const std::string &token,
                                                     const std::string &roomName) {  // 造 create_room 请求
    ProtocolMessage msg;
    msg.type = "create_room";
    msg.session_token = token;
    msg.room_name = roomName;
    return msg;
}

ProtocolMessage ProtocolMessage::createRoomResponse(int code, int roomId,
                                                      const std::string &roomName) {  // 造 create_room_resp 响应
    ProtocolMessage msg;
    msg.type = "create_room_resp";
    msg.code = code;
    msg.room_id = roomId;
    msg.room_name = roomName;
    return msg;
}

ProtocolMessage ProtocolMessage::joinRoomRequest(const std::string &token,
                                                   int roomId) {  // 造 join_room 请求
    ProtocolMessage msg;
    msg.type = "join_room";
    msg.session_token = token;
    msg.room_id = roomId;
    return msg;
}

ProtocolMessage ProtocolMessage::joinRoomResponse(int code, int roomId,
                                                   int rtpPort,
                                                   const std::string &rtpHost) {  // 造 join_room_resp，带上中继地址
    ProtocolMessage msg;
    msg.type = "join_room_resp";
    msg.code = code;
    msg.room_id = roomId;
    msg.rtp_port = rtpPort;
    msg.rtp_host = rtpHost;
    return msg;
}

ProtocolMessage ProtocolMessage::roomUsersNotify(
    int roomId, const std::vector<std::pair<int, std::string>> &users) {  // 造 room_users 成员变更通知
    ProtocolMessage msg;
    msg.type = "room_users";
    msg.room_id = roomId;
    msg.users = users;
    return msg;
}

// --- SDP相关 ---

ProtocolMessage ProtocolMessage::sdpOffer(const std::string &from,
                                           const std::string &codec,
                                           int w, int h, int pt, int fps) {  // 造 sdp_offer（推流方参数）
    ProtocolMessage msg;
    msg.type = "sdp_offer";
    msg.from = from;
    msg.codec = codec;
    msg.width = w;
    msg.height = h;
    msg.payload_type = pt;
    msg.framerate = fps;
    return msg;
}

ProtocolMessage ProtocolMessage::sdpAnswer(const std::string &from,
                                             const std::string &to,
                                             const std::string &codec,
                                             int w, int h, int pt) {  // 造 sdp_answer（收流方确认）
    ProtocolMessage msg;
    msg.type = "sdp_answer";
    msg.from = from;
    msg.to = to;
    msg.codec = codec;
    msg.width = w;
    msg.height = h;
    msg.payload_type = pt;
    return msg;
}

// --- 用户加入/离开通知 ---

ProtocolMessage ProtocolMessage::userJoined(int roomId, int userId, const std::string &username) {  // 造 user_joined 通知
    ProtocolMessage msg;
    msg.type = "user_joined";
    msg.room_id = roomId;
    msg.user_id = userId;
    msg.username = username;
    return msg;
}

ProtocolMessage ProtocolMessage::userLeft(int roomId, int userId, const std::string &username) {  // 造 user_left 通知
    ProtocolMessage msg;
    msg.type = "user_left";
    msg.room_id = roomId;
    msg.user_id = userId;
    msg.username = username;
    return msg;
}

// --- 心跳相关 ---

ProtocolMessage ProtocolMessage::heartbeat(const std::string &token) {  // 造 heartbeat 请求
    ProtocolMessage msg;
    msg.type = "heartbeat";
    msg.session_token = token;
    return msg;
}

ProtocolMessage ProtocolMessage::heartbeatResponse() {  // 造 heartbeat_resp 响应
    ProtocolMessage msg;
    msg.type = "heartbeat_resp";
    msg.code = 0;
    return msg;
}

// --- 离开/退出 ---

ProtocolMessage ProtocolMessage::leaveRoomRequest(const std::string &token,
                                                     int roomId) {  // 造 leave_room 请求
    ProtocolMessage msg;
    msg.type = "leave_room";
    msg.session_token = token;
    msg.room_id = roomId;
    return msg;
}

ProtocolMessage ProtocolMessage::logoutRequest(const std::string &token) {  // 造 logout 请求
    ProtocolMessage msg;
    msg.type = "logout";
    msg.session_token = token;
    return msg;
}

// --- 广播消息 ---

ProtocolMessage ProtocolMessage::broadcastMessage(const std::string &from,
                                                   int roomId, const std::string &content) {  // 造房间里转发的聊天消息
    ProtocolMessage msg;
    msg.type = "broadcast";
    msg.from = from;
    msg.room_id = roomId;
    msg.message = content;
    return msg;
}

ProtocolMessage ProtocolMessage::broadcastResponse(int code, const std::string &msg) {  // 造广播结果回执
    ProtocolMessage resp;
    resp.type = "broadcast_resp";
    resp.code = code;
    resp.message = (code == 0) ? "ok" : "error";
    resp.error_msg = msg;
    return resp;
}

// --- RTP注册 ---
ProtocolMessage ProtocolMessage::registerRtpRequest(const std::string &token, int rtpPort) {  // 造 register_rtp 请求
    ProtocolMessage msg;
    msg.type = "register_rtp";
    msg.session_token = token;
    msg.rtp_port = rtpPort;
    return msg;
}

ProtocolMessage ProtocolMessage::registerRtpResponse(int code, int relayPort) {  // 造 register_rtp_resp，回中继端口
    ProtocolMessage msg;
    msg.type = "register_rtp_resp";
    msg.code = code;
    msg.relay_port = relayPort;
    msg.message = (code == 0) ? "ok" : "error";
    return msg;
}

// --- 屏幕共享（共享接力：同一时刻只允许一人）---

ProtocolMessage ProtocolMessage::shareRequest(const std::string &token, int roomId, bool start) {  // 造 share_screen 请求（start 真=开始，假=结束）
    ProtocolMessage msg;
    msg.type = "share_screen";
    msg.session_token = token;
    msg.room_id = roomId;
    msg.sharing = start;
    return msg;
}

ProtocolMessage ProtocolMessage::shareState(int roomId, int sharingUserId,
                                            const std::string &sharingUser) {  // 造 share_state，广播当前共享者
    ProtocolMessage msg;
    msg.type = "share_state";
    msg.room_id = roomId;
    msg.sharing_user_id = sharingUserId;
    msg.sharing_user = sharingUser;
    return msg;
}

// --- 错误响应 ---

ProtocolMessage ProtocolMessage::errorResp(const std::string &reqType, int code, const std::string &msg) {  // 造错误响应：reqType 为空则 type="error"
    ProtocolMessage resp;
    resp.type = reqType.empty() ? "error" : (reqType + "_resp");
    resp.code = code;
    resp.message = "error";
    resp.error_msg = msg;
    return resp;
}

