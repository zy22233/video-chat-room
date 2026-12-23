// 【文件作用】Room 的实现：成员去重加入/移除、取其他成员、房主转移
//主要涉及会议室成员的增删、房主转移、共享者管理等操作。

#include "Room.h"
#include "../session/ClientSession.h"
#include "../utils/Logger.h"

//账号存在且密码相等才算通过
Room::Room(int roomId, const std::string& roomName, int hostId)
    : roomId_(roomId), roomName_(roomName), hostId_(hostId) { //房间初始化,房间号，房间名，房主id
}

// 成员管理：去重加入、按 user_id 移除、是否在房间里
bool Room::addMember(std::shared_ptr<ClientSession> session) { 
    if (!session) return false;//如果会话没有被创建
    int uid = session->userId();//获取会话的用户id
    // 检查是否已在房间中
    auto it = std::find_if(members_.begin(), members_.end(),
                           [uid](const auto& s) { return s->userId() == uid; });
    if (it != members_.end()) return false;
    members_.push_back(session);//将会话加入成员列表
    return true;
}

// 按 user_id 找到并删除
bool Room::removeMember(int userId) {  
    // 在member中找到user_id 
    auto it = std::find_if(members_.begin(), members_.end(),
                           [userId](const auto& s) { return s->userId() == userId; });
    if (it == members_.end()) return false;//如果没找到返回false
    members_.erase(it);//如果找到了就删除
    return true;
}

// 判断 user_id 是否在房间里
bool Room::hasMember(int userId) const {  // any_of 判断在不在房间
    return std::any_of(members_.begin(), members_.end(),
                       [userId](const auto& s) { return s->userId() == userId; });
}

std::vector<std::shared_ptr<ClientSession>> Room::members() const {  // 返回成员副本，防止外部改内部容器
    return members_;
}
//共享指针管理 获取其他成员信息
std::vector<std::shared_ptr<ClientSession>> Room::getOtherMembers(int excludeUserId) const {  // 排除自己，用于房间内广播
    std::vector<std::shared_ptr<ClientSession>> result;//创建一个空的共享指针向量
    for (const auto& s : members_) {//遍历成员列表
        if (s->userId() != excludeUserId) {//如果成员的用户id不等于排除的用户id
            result.push_back(s);//将该成员加入结果列表
        }
    }
    return result;//返回结果列表
}

void Room::transferHost(int newHostId) {  // 新房主必须已在房间里才转移
    if (hasMember(newHostId)) {//如果新房主在房间里
        hostId_ = newHostId;//将房主id设置为新房主id
        LOG_INFO("Room", "房间 ", roomId_, " 房主转移给 user_id=", newHostId);
    }
}

