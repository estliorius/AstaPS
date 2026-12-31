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

struct MatchCooldown {
    std::int32_t dungeon;
    std::int64_t expires;
};

struct Application {
    std::int32_t uid;
    std::int64_t expires;
};

enum class ApplicationResult { saved, pending, missing, limited, cooldown };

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
    // Only voluntary departures from explicitly configured public battles count.
    std::optional<MatchCooldown> cooldown(std::int32_t uid, std::int64_t now) const;
    bool can_share(std::int32_t uid, std::int32_t peer) const;
    std::vector<Application> applications(const Room& room, std::int64_t now,
                                          std::int32_t applicant = 0) const;
    // Non-members may only change their own application and the revision.
    ApplicationResult apply(Room& room, std::int32_t actor, std::int64_t now, bool withdraw);
    void expect_revision(const Room& room, std::int64_t now) const;
    void purge(std::int64_t now);

    // Revisions are unique across all rooms. A packet with a stale revision
    // can never mutate a later room occupied by the same account. On victory, every
    // member's versioned save is part of the very same SQLite transaction.
    // With persist=false the supplied players are read dependencies only.
    void publish(Room& room, std::int32_t actor, std::int64_t now,
                 std::span<const Player> players = {}, bool persist = false,
                 std::int32_t match_capacity = 0, std::int32_t responding_to = 0);

private:
    Repository& repo_;
};

} // namespace io::xiaohua::storage
