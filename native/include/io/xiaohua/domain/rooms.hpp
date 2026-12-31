#pragma once

#include <io/xiaohua/domain/players.hpp>
#include <io/xiaohua/storage/rooms.hpp>

namespace io::xiaohua::domain {

// One room owns a versioned, serializable fight. A member can control only
// the fighter for their authenticated account. No socket or thread owns a turn.
class Rooms {
public:
    using TimeSource = std::function<std::int64_t()>;
    explicit Rooms(Players& players, TimeSource clock = {});
    Json view(std::int32_t uid, std::int64_t after = 0) const;
    Json current(std::int32_t uid) const;
    std::optional<storage::MatchCooldown> cooldown(std::int32_t uid) const;
    // The binary request identifies a host, not a room ID. Revisions are global.
    std::int64_t apply(std::int32_t uid, std::int32_t host, std::int64_t version);
    Json execute(std::int32_t uid, const Json& command);
    void purge();

private:
    Json update(std::int32_t uid, const Json& command, std::int32_t match_capacity = 0);
    Json describe(const storage::Room& room, std::int32_t uid, std::int64_t now) const;
    const Json& definition(std::int32_t id) const;
    const Json& encounter(const Json& definition) const;
    storage::Player inspect(std::int32_t uid, std::int32_t avatar_id, const Json& state,
                            std::int64_t now) const;
    void begin(Json& state, std::vector<storage::Player>& snapshots, std::int64_t now) const;
    bool turn(storage::Room& room, std::int32_t uid, const Json& args, bool skip,
              std::vector<storage::Player>& snapshots, std::int64_t now) const;
    Players& players_;
    storage::RoomStore store_;
    TimeSource clock_;
};

} // namespace io::xiaohua::domain
