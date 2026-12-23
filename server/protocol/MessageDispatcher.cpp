// 【文件作用】MessageDispatcher 的实现：消息类型→处理函数的注册表，加 12 个业务处理流程
// 【文件内容】
// 1. 注册与分发消息处理函数
// 2. 初始化所有客户端内置消息类型分发器（register/login/create_room/...)
// 3. 处理客户端消息：按 msg.type 查表调用，查不到回一条 error 给客户端
// 4. 处理服务器端消息：按 msg.type 查表调用，查不到回一条 error 给服务器端
//整合所有、处理函数、分发器、初始化函数
/**
 * @file    MessageDispatcher.cpp
 * @brief   MessageDispatcher 实现
 */
#include "MessageDispatcher.h"
#include "../session/ClientSession.h"
#include "../session/SessionManager.h"
#include "../room/RoomManager.h"
#include "../room/Room.h"
#include "../data/UserStore.h"
#include <ctime>

// 账号存放在 UserStore（data/UserStore.{h,cpp}），落盘到 users.txt，进程重启不再丢。
// 这里不再保留内存静态表，避免出现"两处各存一份、状态对不上"。
static int g_nextUserId = 1001;
static constexpr int TOKEN_EXPIRE = 1800;

//构造并初始化消息分发器
MessageDispatcher::MessageDispatcher(SessionManager* sessionMgr, RoomManager* roomMgr)
    : sessionMgr_(sessionMgr), roomMgr_(roomMgr) {  // 只存两个管理器指针，不持有
}

//注册与分发 
void MessageDispatcher::registerHandler(const std::string& msgType, HandlerFunc handler) {
    handlers_[msgType] = std::move(handler);// 查/建 msgType 对应的表项，将 handler 移动装入（已存在则覆盖）
}

// 分发：按 msg.type 查表调用，查不到回一条 error 给客户端
    void MessageDispatcher::dispatch(std::shared_ptr<ClientSession> session,
                                 const ProtocolMessage& msg) {  // 查表调用，查不到回 error 给客户端
    auto it = handlers_.find(msg.type);// 查表
    if (it != handlers_.end()) {// 找到对应的处理函数
        it->second(session, msg);// 调用处理函数
    } else {
        LOG_WARN("MessageDispatcher", "未知消息类型: ", msg.type);
        session->sendMessage(ProtocolMessage::errorResp("", 30,
                              "未知的消息类型: " + msg.type));
    }
}

//初始化所有内置消息类型分发器（register/login/create_room/...）
void MessageDispatcher::initDefaultHandlers() {  // 用 Lambda 批量注册全部内置消息类型
    // 使用 Lambda 注册所有消息处理器（C++11特性）
    registerHandler("register", [this](auto s, auto& m) { handleRegister(s, m); });//注册
    registerHandler("login", [this](auto s, auto& m) { handleLogin(s, m); });//登录
    registerHandler("create_room", [this](auto s, auto& m) { handleCreateRoom(s, m); });//创建房间
    registerHandler("join_room", [this](auto s, auto& m) { handleJoinRoom(s, m); });//加入房间
    registerHandler("register_rtp", [this](auto s, auto& m) { handleRegisterRtp(s, m); });//RTP注册
    registerHandler("sdp_offer", [this](auto s, auto& m) { handleSdpOffer(s, m); });//SDP 协商
    registerHandler("heartbeat", [this](auto s, auto& m) { handleHeartbeat(s, m); });//心跳包
    registerHandler("leave_room", [this](auto s, auto& m) { handleLeaveRoom(s, m); });//离开房间
    registerHandler("broadcast", [this](auto s, auto& m) { handleBroadcast(s, m); });//广播
    registerHandler("share_screen", [this](auto s, auto& m) { handleShareScreen(s, m); });//共享屏幕
    registerHandler("quit", [this](auto s, auto& m) { (void)m; handleQuit(s); });//退出
    registerHandler("list_rooms", [this](auto s, auto& m) { (void)m; handleListRooms(s); });//展示所有房间
}


// 下面是每个消息类型的处理函数实现，按功能模块分组
//注册处理器
void MessageDispatcher::handleRegister(std::shared_ptr<ClientSession> session,
                                       const ProtocolMessage& msg) {  // 注册：校验用户名/密码 → 写盘 → 回成功
    if (msg.username.empty()) {
        session->sendMessage(ProtocolMessage::errorResp("register", 1, "用户名不能为空"));
        return;
    }
    if (msg.password_hash.empty()) {
        session->sendMessage(ProtocolMessage::errorResp("register", 2, "密码不能为空"));
        return;
    }
    // 冒号是账号文件的分隔符，混进去会把整份文件的格式搞坏
    if (!UserStore::isValidUsername(msg.username)) {
        session->sendMessage(ProtocolMessage::errorResp("register", 6,
                              "用户名不能包含冒号或换行"));
        return;
    }
    if (UserStore::exists(msg.username)) {//账号已存在
        session->sendMessage(ProtocolMessage::errorResp("register", 5, "用户名已存在"));
        LOG_INFO("MessageDispatcher", "注册失败，用户名已存在: ", msg.username);
        return;
    }
    if (!UserStore::add(msg.username, msg.password_hash)) {//添加失败
        session->sendMessage(ProtocolMessage::errorResp("register", 7, "保存账号失败，请稍后重试"));
        return;
    }
    session->sendMessage(ProtocolMessage::errorResp("register", 0, "注册成功"));
    LOG_INFO("MessageDispatcher", "用户注册成功: ", msg.username);
}

//登录处理器
void MessageDispatcher::handleLogin(std::shared_ptr<ClientSession> session,
                                    const ProtocolMessage& msg) {  // 登录：查重 → 校验密码 → 分配 user_id 和 token
    if (msg.username.empty()) {//不为空
        session->sendMessage(ProtocolMessage::errorResp("login", 30, "用户名不能为空"));
        return;
    }
    if (sessionMgr_->isUsernameOnline(msg.username)) {//查重
        session->sendMessage(ProtocolMessage::errorResp("login", 3, "该用户名已在线"));
        return;
    }

    // 账号必须存在才能登录。
    // 这里原本是"查得到才校验密码、查不到直接放行"，等于任何人都能随便起个名字进会议室，
    // 属于缺陷清单 D03。改成查不到即失败。
    if (!UserStore::exists(msg.username)) {
        session->sendMessage(ProtocolMessage::errorResp("login", 5, "用户不存在，请先注册"));
        LOG_INFO("MessageDispatcher", "登录失败，账号不存在: ", msg.username);
        return;
    }
    if (!UserStore::verify(msg.username, msg.password_hash)) {
        session->sendMessage(ProtocolMessage::errorResp("login", 4, "密码错误"));
        LOG_INFO("MessageDispatcher", "登录失败，密码错误: ", msg.username);
        return;
    }

    int userId = g_nextUserId++;//用户个数加1

    //拼出用户信息
    std::string token = "token-" + std::to_string(userId) + "-" + std::to_string(time(nullptr));

    session->setUsername(msg.username);//设置用户名
    session->setUserId(userId);//设置用户ID
    session->setToken(token);//设置token

    session->sendMessage(ProtocolMessage::loginResponse(0, userId, token, TOKEN_EXPIRE));
    LOG_INFO("MessageDispatcher", "用户登录成功: ", msg.username,
             " user_id=", userId, " fd=", session->fd());
}

//建房处理器
void MessageDispatcher::handleCreateRoom(std::shared_ptr<ClientSession> session,
                                         const ProtocolMessage& msg) {  // 建房：房主自动进房，回房间号 + 成员列表
    if (!session->isLoggedIn()) {//未登录
        session->sendMessage(ProtocolMessage::errorResp("create_room", 10, "请先登录"));
        return;
    }

    // 房间名为空时由 RoomManager 用真实 room_id 兜底，这里不再自己拼名字
    Room* room = roomMgr_->createRoom(msg.room_name, session->userId());
    if (!room) {//房间创建失败
        session->sendMessage(ProtocolMessage::errorResp("create_room", 1, "创建失败"));
        return;
    }

    // 房主自动加入房间
    room->addMember(session);//添加房间成员
    session->setRoomId(room->roomId());//设置房间ID
    //向房主发送创建房成功消息
    session->sendMessage(ProtocolMessage::createRoomResponse(0, room->roomId(), room->roomName()));

    // 发送房间用户列表
    auto users = roomMgr_->getRoomUsers(room->roomId());
    //向房主发送房间用户列表
    session->sendMessage(ProtocolMessage::roomUsersNotify(room->roomId(), users));

    LOG_INFO("MessageDispatcher", "用户 ", session->username(),
             " 创建了会议室: ", room->roomName(), " room_id=", room->roomId());
}

//加入房间处理器
void MessageDispatcher::handleJoinRoom(std::shared_ptr<ClientSession> session,
                                       const ProtocolMessage& msg) {  // 进房：退旧房 → 广播 user_joined → 补发共享状态
    if (!session->isLoggedIn()) {
        session->sendMessage(ProtocolMessage::errorResp("join_room", 10, "请先登录"));
        return;
    }

    Room* room = roomMgr_->findRoom(msg.room_id);//查找房间
    if (!room) {//房间不存在
        session->sendMessage(ProtocolMessage::errorResp("join_room", 20, "会议室不存在"));
        return;
    }
    if (session->roomId() == msg.room_id) {//已在该会议室中
        session->sendMessage(ProtocolMessage::errorResp("join_room", 22, "已在该会议室中"));
        return;
    }

    // 离开旧房间
    if (session->roomId() != 0) {//已在旧会议室中
        int oldRoomId = session->roomId();//旧会议室ID
        Room* oldRoom = roomMgr_->findRoom(oldRoomId);//查找旧会议室

        // 自己是旧房共享者时必须顺手释放。不清的话旧房会永久停在「有人在共享」， 剩下的人谁都点不动共享

        const bool wasSharing = (oldRoom && oldRoom->sharingUserId() == session->userId());//是否是旧房共享者
        if (wasSharing) {//是旧房共享者
            oldRoom->setSharingUserId(0);//释放共享
        }
        auto members = roomMgr_->getRoomUsers(oldRoomId);//获取旧会议室成员
        // 通知旧房间成员自己离开了
        ProtocolMessage leftMsg = ProtocolMessage::userLeft(oldRoomId, session->userId(), session->username());
        ProtocolMessage resetMsg = wasSharing//如果是旧房共享者
            ? ProtocolMessage::shareState(oldRoomId, 0, std::string())//释放共享
            : ProtocolMessage();//不是旧房共享者，不释放共享
        for (const auto& pair : members) {//遍历所有旧会议室成员
            if (pair.first != session->userId()) {//第一个不是当前用户
                auto other = sessionMgr_->findByUserId(pair.first);//查找其他用户
                if (other) {//其他用户存在
                    other->sendMessage(leftMsg);//向其他用户发送自己离开了消息
                    if (wasSharing) other->sendMessage(resetMsg);//如果当前用户是旧房共享者，向其他用户发送释放共享消息
                }
            }
        }
        roomMgr_->leaveRoom(session->userId());//离开旧会议室
    }

    // 加入新房间
    if (!roomMgr_->joinRoom(msg.room_id, session)) {
        session->sendMessage(ProtocolMessage::errorResp("join_room", 1, "加入失败"));
        return;
    }
    session->setRoomId(msg.room_id);

    // 通知房间内其他成员
    ProtocolMessage joinMsg = ProtocolMessage::userJoined(
        msg.room_id, session->userId(), session->username());
    auto others = room->getOtherMembers(session->userId());
    for (const auto& other : others) {
        other->sendMessage(joinMsg);
    }

    // 发送加入成功响应
    session->sendMessage(ProtocolMessage::joinRoomResponse(
        0, msg.room_id, 10001, "127.0.0.1"));

    // 发送房间用户列表
    auto users = roomMgr_->getRoomUsers(msg.room_id);
    session->sendMessage(ProtocolMessage::roomUsersNotify(msg.room_id, users));

    // 把"当前谁在共享"补发给新进来的人。
    // 只在变化时广播的话，后进来的人看到的是黑屏，也不知道有人在共享。
    if (room->sharingUserId() != 0) {
        std::string sharingName;
        for (const auto& member : room->members()) {
            if (member->userId() == room->sharingUserId()) {
                sharingName = member->username();
                break;
            }
        }
        session->sendMessage(ProtocolMessage::shareState(
            msg.room_id, room->sharingUserId(), sharingName));
    }

    LOG_INFO("MessageDispatcher", "用户 ", session->username(),
             " 加入了会议室 room_id=", msg.room_id);
}

// 注册RTP地址和端口处理器
void MessageDispatcher::handleRegisterRtp(std::shared_ptr<ClientSession> session,
                                          const ProtocolMessage& msg) {  // 登记客户端收流地址和端口，回中继端口
    if (!session->isLoggedIn()) {
        session->sendMessage(ProtocolMessage::errorResp("register_rtp", 10, "请先登录"));
        return;
    }
    session->setRtpInfo(session->peerAddress(), msg.rtp_port);//登记RTP地址和端口
    LOG_INFO("MessageDispatcher", "用户 ", session->username(),
             " 注册RTP: ", session->peerAddress(), ":", msg.rtp_port);
    session->sendMessage(ProtocolMessage::registerRtpResponse(0, 10001));//发送注册成功响应
}

// SDP （实时通信协议）原样转给同房间其他人，服务端不解析
void MessageDispatcher::handleSdpOffer(std::shared_ptr<ClientSession> session,
                                       const ProtocolMessage& msg) {  // SDP 原样转给同房间其他人，服务端不解析
    if (session->roomId() == 0) {//没有加入任何会议室
        session->sendMessage(ProtocolMessage::errorResp("sdp_offer", 30, "不在任何会议室中"));
        return;
    }
    Room* room = roomMgr_->findRoom(session->roomId());//查找当前会议室
    if (!room) return;//当前会议室不存在
    auto others = room->getOtherMembers(session->userId());//获取当前会议室其他成员
    for (const auto& other : others) {//遍历所有当前会议室其他成员
        other->sendMessage(msg);//向其他用户发送SDP消息
    }
    LOG_INFO("MessageDispatcher", "转发 sdp_offer: ", session->username(),
             " -> 会议室 ", session->roomId());//记录日志
}

// 心跳处理器
void MessageDispatcher::handleHeartbeat(std::shared_ptr<ClientSession> session,
                                        const ProtocolMessage& /*msg*/) {  // 心跳只回一个 heartbeat_resp，不做业务
    session->sendMessage(ProtocolMessage::heartbeatResponse());//发送心跳响应
}

// 退房处理器
void MessageDispatcher::handleLeaveRoom(std::shared_ptr<ClientSession> session,
                                        const ProtocolMessage& /*msg*/) {  // 退房：通知他人 → 清共享状态 → 刷新成员列表
    if (session->roomId() == 0) {//没有加入任何会议室
        session->sendMessage(ProtocolMessage::errorResp("leave_room", 30, "不在任何会议室中"));
        return;
    }

    int roomId = session->roomId();//获取当前会议室ID

    // 先把"除自己以外的成员"取成快照，后面一律只用快照，不再碰 Room 裸指针。
    // 原因：roomMgr_->leaveRoom() 在房间变空时会把 Room 从 rooms_ 里 erase 掉，
    // 对象当场销毁。原代码在那之后还读 room->isEmpty() 和 room->members()，
    // 是确定的"释放后使用"——最后一个人离房必走这条路径。
    std::vector<std::shared_ptr<ClientSession>> others;//当前会议室其他成员
    Room* room = roomMgr_->findRoom(roomId);//查找当前会议室
    if (room) {//当前会议室存在
        // 通知其他成员
        ProtocolMessage leftMsg = ProtocolMessage::userLeft(roomId, session->userId(), session->username());//创建用户离开消息
        others = room->getOtherMembers(session->userId());//获取当前会议室其他成员
        for (const auto& other : others) {//遍历所有当前会议室其他成员
            other->sendMessage(leftMsg);//向其他用户发送用户离开消息
        }

        // 离开的人如果正在共享，必须把状态清掉并通知剩下的人。
        // 不清的话这个房间会永远显示"有人在共享"，其他人都开不了（共享接力的死锁）。
        if (room->sharingUserId() == session->userId()) {//离开的人正在共享
            room->setSharingUserId(0);//清空共享状态
            ProtocolMessage resetMsg = ProtocolMessage::shareState(roomId, 0, std::string());//创建共享状态消息
            for (const auto& other : others) {//遍历所有当前会议室其他成员
                other->sendMessage(resetMsg);//向其他用户发送共享状态消息
            }
        }
    }

    roomMgr_->leaveRoom(session->userId());
    session->setRoomId(0);

    session->sendMessage(ProtocolMessage::errorResp("leave_room", 0, "已离开会议室"));

    // 房间还有其他人时刷新成员列表。
    // others 是 leaveRoom 之前的快照，离开后房间里剩下的正是这批人，
    // 语义与原来的 room->members() 等价，但不会碰到已销毁的 Room。
    if (!others.empty()) {
        auto users = roomMgr_->getRoomUsers(roomId);
        ProtocolMessage usersMsg = ProtocolMessage::roomUsersNotify(roomId, users);
        for (const auto& member : others) {
            member->sendMessage(usersMsg);
        }
    }

    LOG_INFO("MessageDispatcher", "用户 ", session->username(),
             " 离开了会议室 room_id=", roomId);
}

// 广播处理器
void MessageDispatcher::handleBroadcast(std::shared_ptr<ClientSession> session,
                                        const ProtocolMessage& msg) {  // 聊天：先回自己，再转给同房间其他人
    if (session->roomId() == 0) {//没有加入任何会议室
        session->sendMessage(ProtocolMessage::errorResp("broadcast", 30, "不在任何会议室中"));
        return;
    }
    // 先发送响应给发送者
    session->sendMessage(ProtocolMessage::broadcastResponse(0, "广播成功"));//发送广播成功响应

    // 转发给房间内其他用户
    ProtocolMessage bcast = ProtocolMessage::broadcastMessage(session->username(), session->roomId(), msg.message);//创建广播消息

    Room* room = roomMgr_->findRoom(session->roomId());//查找当前会议室
    if (room) {//当前会议室存在
        auto others = room->getOtherMembers(session->userId());//获取当前会议室其他成员
        for (const auto& other : others) {//遍历所有当前会议室其他成员
            other->sendMessage(bcast);//向其他用户发送广播消息
        }
    }

    LOG_INFO("MessageDispatcher", "广播消息: ", session->username(),
             " -> 会议室 ", session->roomId(), ": ", msg.message);
}

// 主动退出处理器
void MessageDispatcher::handleQuit(std::shared_ptr<ClientSession> session) {  // 主动退出等价于走一次关闭流程
    LOG_INFO("MessageDispatcher", "用户请求退出: fd=", session->fd());
    // 触发关闭流程
    session->handleClose();
}

// 列出所有会议室处理器
void MessageDispatcher::handleListRooms(std::shared_ptr<ClientSession> session) {  // 拼 room_list_resp 返回所有房间
    ProtocolMessage resp;//创建响应消息
    resp.type = "room_list_resp";//设置响应类型
    resp.code = 0;//设置响应码
    resp.message = "ok";//设置响应消息
    auto rooms = roomMgr_->getRoomList();
    for (const auto& pair : rooms) {
        resp.user_list.push_back(std::to_string(pair.first) + ":" + pair.second);
    }
    session->sendMessage(resp);//发送响应消息
}

// 屏幕共享（共享接力）：同一时刻只允许一个人在共享，先到先得。先到的是教师端
// 服务端是中继式的，两路同时推流会在接收端混成一路，画面直接花，所以仲裁必须放在服务端。
void MessageDispatcher::handleShareScreen(std::shared_ptr<ClientSession> session,
                                          const ProtocolMessage& msg) {  // 共享仲裁：先到先得，有人占用就拒绝并告诉是谁
    if (session->roomId() == 0) {//没有加入任何会议室
        session->sendMessage(ProtocolMessage::errorResp("", 30, "不在任何会议室中"));
        return;
    }
    Room* room = roomMgr_->findRoom(session->roomId());//查找当前会议室
    if (!room) return;

    const int me = session->userId();//获取用户ID
    const int current = room->sharingUserId();//获取当前共享用户ID

    // 结束共享：只有正在共享的人能结束
    if (!msg.sharing) {//结束共享
        if (current != me) {//当前用户不是共享用户
            session->sendMessage(ProtocolMessage::errorResp("", 31, "你当前没有在共享屏幕"));
            return;
        }
        room->setSharingUserId(0);//设置当前共享用户ID为0
        ProtocolMessage st = ProtocolMessage::shareState(room->roomId(), 0, std::string());//创建共享状态消息
        for (const auto& member : room->members()) {
            member->sendMessage(st);//向其他用户发送共享状态消息
        }
        return;
    }

    // 开始共享：已经是自己在共享，重复请求直接回一次状态（幂等）
    if (current == me) {//如果当前是我在共享
        ProtocolMessage st = ProtocolMessage::shareState(room->roomId(), me, session->username());//创建共享状态消息
        for (const auto& member : room->members()) {
            member->sendMessage(st);//向其他用户发送共享状态消息
        }
        return;
    }

    // 别人正在共享，拒绝并告诉是谁占着
    if (current != 0) {//如果当前有共享用户
        std::string who;
        for (const auto& member : room->members()) {
            if (member->userId() == current) { who = member->username(); break; }
        }
        if (who.empty()) who = "其他成员";
        // reqType 传空 -> type=="error"，客户端才会走 errorMsg 分支弹提示。
        // 传 "share_screen" 会变成 "share_screen_resp"，客户端不认识，提示直接丢掉。
        session->sendMessage(ProtocolMessage::errorResp(
            "", 32, who + " 正在共享，请等对方结束后再试"));
        return;
    }

    room->setSharingUserId(me);//设置当前共享用户ID为我
    ProtocolMessage st = ProtocolMessage::shareState(room->roomId(), me, session->username());//创建共享状态消息
    for (const auto& member : room->members()) {
        member->sendMessage(st);//向其他用户发送共享状态消息
    }
}

