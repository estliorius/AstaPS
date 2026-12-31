#pragma once

#include <io/xiaohua/storage/storage.hpp>

#include <span>

namespace io::xiaohua::storage {

struct Room {
    std::int64_t id = 0;
    std::int64_t version = 0;
    std::int64_t expires = 0;
    nlohmann::json state = nlohmann::json::object();
};

// The seat index enforces membership across concurrent game nodes. Room
// revisions guard lobby operations separately from ordinary player revisions.
class RoomStore {
public:
    explicit RoomStore(Repository& repo);
    std::optional<Room> load(std::int64_t id, std::int64_t now) const;
    std::optional<Room> current(std::int32_t uid, std::int64_t now) const;
    std::vector<Room> available(std::int32_t uid, std::int64_t now, std::int64_t after = 0) const;
    std::optional<Room> match(std::int32_t uid, std::int64_t now, std::int32_t dungeon,
                              std::int32_t capacity) const;
    bool can_share(std::int32_t uid, std::int32_t peer) const;
    void expect_revision(const Room& room, std::int64_t now) const;
    void purge(std::int64_t now);

    // Revisions are unique across all rooms. A packet with a stale revision
    // can never mutate a later room occupied by the same account. On victory, every
    // member's versioned save is part of the very same SQLite transaction.
    // With persist=false the supplied players are read dependencies only.
    void publish(Room& room, std::int32_t actor, std::int64_t now,
                 std::span<const Player> players = {}, bool persist = false,
                 std::int32_t match_capacity = 0);

private:
    Repository& repo_;
};

} // namespace io::xiaohua::storage
