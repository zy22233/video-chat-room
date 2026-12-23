// 【文件作用】房间表：按 id 建/查/删房间，并维护 user_id → room_id 反查
//主要涉及房间的创建、查找、加入、离开、删除等操作。
/**
 * @file    RoomManager.h
 * @brief   会议室管理器（Day 09 综合案例 - 会议室管理系统）
 * @author  heqingde
 * @date    2025-07-21
 */
#pragma once

#include "Room.h"
#include "../utils/Logger.h"
#include <unordered_map>
#include <map>
#include <vector>
#include <string>
#include <memory>
#include <mutex>

// 前向声明
class ClientSession;

/**
 * RoomManager 会议室管理器
 *
 * 容器选择：
 * - rooms_: unordered_map<int, unique_ptr<Room>>  快速按ID查找房间
 * - userRoom_: map<int, int>  用户ID -> 房间ID，快速查找用户所在房间
 */
class RoomManager {
public:
    RoomManager();            // 房间号从 1 开始自增
    ~RoomManager() = default; // unique_ptr 自动删除所有房间

    // 禁止拷贝：房间表全局唯一
    RoomManager(const RoomManager&) = delete;
    RoomManager& operator=(const RoomManager&) = delete;

    // 建房间：分配自增 room_id，并直接记录房主所在房间；失败返回 nullptr
    Room* createRoom(const std::string& roomName, int hostId);

    // 按 id 查房间，返回裸指针（所有权仍在 RoomManager）
    Room* findRoom(int roomId);

    // 加入房间：若用户已在别的房间，先退出旧房间再进新房间
    bool joinRoom(int roomId, std::shared_ptr<ClientSession> session);

    // 离开房间：清成员，房间空了就顺手删掉
    bool leaveRoom(int userId);

    // 反查某用户当前所在房间
    Room* findRoomByUser(int userId);

    // 房间已空则删除（给批量清理用）
    bool removeRoomIfEmpty(int roomId);

    // 房间列表「id → 名称(人数)」，用于 list_rooms
    std::vector<std::pair<int, std::string>> getRoomList() const;

    // 房间内成员「user_id → 用户名」，用于下发 room_users
    std::vector<std::pair<int, std::string>> getRoomUsers(int roomId) const;

    // 当前房间总数
    size_t roomCount() const;

private:
    mutable std::mutex mutex_;                                // 保护下面两张表
    std::unordered_map<int, std::unique_ptr<Room>> rooms_;    // room_id → Room
    std::map<int, int> userRoom_;                             // user_id → room_id
    int  nextRoomId_;                                          // 下一个可分配的房间号
};

