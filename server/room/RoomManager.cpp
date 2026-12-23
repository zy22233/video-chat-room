// 【文件作用】RoomManager 的实现：建/查/删房间 + user_id→room_id 反查，全部加锁
//主要涉及房间的创建、查找、加入、离开、删除等操作。

#include "RoomManager.h"
#include "../session/ClientSession.h"

RoomManager::RoomManager() : nextRoomId_(1) {  // 房间号从 1 开始自增
}

// 分配 room_id 建房间，同时记下房主所在房间
Room* RoomManager::createRoom(const std::string& roomName, int hostId) {  
    std::lock_guard<std::mutex> lock(mutex_);
    int roomId = nextRoomId_++;
    // 没传房名时用真实房间号兜底。原实现在 handler 里拼 "会议室" + 0，
    // 导致所有默认房间都叫「会议室0」；房间号只有这里才知道，所以放在这里拼。
    const std::string finalName = roomName.empty()
                                  ? ("会议室" + std::to_string(roomId)) : roomName;
    auto room = std::make_unique<Room>(roomId, finalName, hostId);
    Room* ptr = room.get();
    rooms_[roomId] = std::move(room);
    userRoom_[hostId] = roomId;
    LOG_INFO("RoomManager", "创建房间 room_id=", roomId, " name=", finalName,
             " host_id=", hostId);
    return ptr;
}

// 按 id 查房间，返回裸指针（所有权仍在 RoomManager）
Room* RoomManager::findRoom(int roomId) {  
    std::lock_guard<std::mutex> lock(mutex_);
    auto it = rooms_.find(roomId);
    return (it != rooms_.end()) ? it->second.get() : nullptr;
}

// 加入房间：若用户已在别的房间，先退出旧房间再进新房间
bool RoomManager::joinRoom(int roomId, std::shared_ptr<ClientSession> session) { 
    if (!session) return false;
    std::lock_guard<std::mutex> lock(mutex_);

    auto it = rooms_.find(roomId);
    if (it == rooms_.end()) return false;

    // 如果已经在其他房间，先离开
    int userId = session->userId();
    auto uit = userRoom_.find(userId);
    if (uit != userRoom_.end() && uit->second != roomId) {
        auto oldRoom = rooms_.find(uit->second);
        if (oldRoom != rooms_.end()) {
            oldRoom->second->removeMember(userId);
            if (oldRoom->second->isEmpty()) {
                LOG_INFO("RoomManager", "房间 ", oldRoom->first, " 已空，自动删除");
                rooms_.erase(oldRoom);
            }
        }
    }

    if (!it->second->addMember(session)) return false;
    userRoom_[userId] = roomId;
    return true;
}

// 离开房间：清成员，房间空了就顺手删掉
bool RoomManager::leaveRoom(int userId) {  
    std::lock_guard<std::mutex> lock(mutex_);
    auto uit = userRoom_.find(userId);
    if (uit == userRoom_.end()) return false;

    int roomId = uit->second;
    auto it = rooms_.find(roomId);
    if (it != rooms_.end()) {
        it->second->removeMember(userId);
        if (it->second->isEmpty()) {
            LOG_INFO("RoomManager", "房间 ", roomId, " 已空，自动删除");
            rooms_.erase(it);
        }
    }
    userRoom_.erase(uit);
    return true;
}

// 反查某用户当前所在房间
Room* RoomManager::findRoomByUser(int userId) {  
    std::lock_guard<std::mutex> lock(mutex_);
    auto uit = userRoom_.find(userId);
    if (uit == userRoom_.end()) return nullptr;
    auto it = rooms_.find(uit->second);
    return (it != rooms_.end()) ? it->second.get() : nullptr;
}

// 房间已空则删除（给批量清理用）
bool RoomManager::removeRoomIfEmpty(int roomId) {  
    std::lock_guard<std::mutex> lock(mutex_);
    auto it = rooms_.find(roomId);
    if (it == rooms_.end()) return false;
    if (!it->second->isEmpty()) return false;
    rooms_.erase(it);
    return true;
}

// 房间列表「id → 名称(人数)」，用于 list_rooms
std::vector<std::pair<int, std::string>> RoomManager::getRoomList() const { 
    std::lock_guard<std::mutex> lock(mutex_);
    std::vector<std::pair<int, std::string>> result;
    for (const auto& pair : rooms_) {
        std::string info = pair.second->roomName() +
                           "(" + std::to_string(pair.second->memberCount()) + "人)";
        result.push_back({pair.first, info});
    }
    return result;

}

// 房间内成员「user_id → 用户名」，用于下发 room_users
std::vector<std::pair<int, std::string>> RoomManager::getRoomUsers(int roomId) const {  
    std::lock_guard<std::mutex> lock(mutex_);
    std::vector<std::pair<int, std::string>> result;
    auto it = rooms_.find(roomId);
    if (it == rooms_.end()) return result;
    for (const auto& s : it->second->members()) {
        if (s && !s->username().empty()) {
            result.push_back({s->userId(), s->username()});
        }
    }
    return result;
}

// 当前房间总数
size_t RoomManager::roomCount() const {  // 当前房间总数
    std::lock_guard<std::mutex> lock(mutex_);
    return rooms_.size();
}

