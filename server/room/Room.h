// 【文件作用】一个会议室：房间元信息 + 成员列表 + 当前屏幕共享者，广播时按成员遍历
//主要涉及会议室成员的增删、房主转移、共享者管理等操作。

#pragma once

#include <string>
#include <vector>
#include <memory>
#include <algorithm>

// 前向声明
class ClientSession;

/**
 * Room 会议室类
 * 管理房间信息和成员列表
 */
class Room {
public:
    // 只记房间号/名称/房主，成员列表从空开始
    Room(int roomId, const std::string& roomName, int hostId);

    // 房间属性
    int roomId() const { return roomId_; }        // 房间号
    std::string roomName() const { return roomName_; } // 房间名
    int hostId() const { return hostId_; }        // 房主 user_id

    // 成员管理
    bool addMember(std::shared_ptr<ClientSession> session);  // 去重后加入，已在房间则返回 false
    bool removeMember(int userId);                           // 按 user_id 移除
    bool hasMember(int userId) const;                        // 是否在房间里
   
    std::vector<std::shared_ptr<ClientSession>> members() const; // 成员列表副本
    size_t memberCount() const { return members_.size(); }   // 人数
    bool isEmpty() const { return members_.empty(); }        // 空房间可删

    // 获取房间内其他成员（排除指定用户），广播时用
    std::vector<std::shared_ptr<ClientSession>> getOtherMembers(int excludeUserId) const;

    // 房主转移：新房主必须在房间里才生效
    void transferHost(int newHostId);

    // 当前屏幕共享者（0 = 无人共享）。共享接力：同一时刻只允许一人。
    int sharingUserId() const { return sharingUserId_; }   // 读当前共享者
    void setSharingUserId(int id) { sharingUserId_ = id; } // 改当前共享者（0 = 释放）

private:
    int roomId_;                                              // 房间号
    std::string roomName_;                                    // 房间名
    int hostId_;                                              // 房主 user_id
    int sharingUserId_ = 0;                                   // 正在共享的人，0 = 没人共享
    std::vector<std::shared_ptr<ClientSession>> members_;     // 成员（持有 shared_ptr 保证存活）
};

