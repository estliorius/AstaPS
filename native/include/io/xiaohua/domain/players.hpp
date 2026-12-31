#pragma once

#include <io/xiaohua/domain/events.hpp>
#include <io/xiaohua/storage/storage.hpp>

namespace io::xiaohua::domain {
class Rooms;

// Build a validated, immutable set of rules before opening any storage. Keep
// the event index and the document it describes together across every retry.
class Rules {
public:
    explicit Rules(Json data);
    Json catalog() const;
    void apply(Json& state, std::string_view action, const Json& args, std::int64_t now, bool admin) const;

private:
    friend class Rooms;
    void clear_dungeon(Json& state, std::int32_t id, const Json& definition, std::int64_t room_id,
                       std::int64_t attempt, std::int32_t turns, std::int64_t now) const;
    Json data_;
    events::Events events_;
};

class Players {
public:
    explicit Players(storage::Repository& repository, Json rules = Json::object());
    Players(storage::Repository& repository, Rules rules);
    // A missing record for an existing account has version 0 until the first mutation.
    storage::Player get(std::int32_t uid) const;

    // Stage a bounded series of player actions on one private snapshot. The
    // caller may project/encode the result before committing. Dropping the
    // transaction or failing any action leaves the persisted snapshot intact.
    // Prices and random outcomes are disclosed only by an individual commit.
    static bool requires_single_commit(std::string_view action) noexcept;

    class Transaction {
    public:
        Transaction(Players& players, std::int32_t uid, std::int64_t revision);
        Transaction(const Transaction&) = delete;
        Transaction& operator=(const Transaction&) = delete;
        const Json& state() const noexcept { return player_.state; }
        std::int64_t now() const noexcept { return now_; }
        bool changed() const noexcept { return count_ != 0; }
        const Json& apply(std::string_view action, const Json& args);
        const Json& apply_many(std::string_view action, const Json& args_array);
        // A preview consumes the transaction without publishing or incrementing the revision.
        storage::Player preview();
        storage::Player commit();

    private:
        Players& players_;
        storage::Player player_;
        std::int64_t now_;
        std::size_t count_ = 0;
        bool closed_ = false;
        bool single_commit_ = false;
        bool needs_idle_room_ = false;
    };

    // A supplied revision is a compare-and-swap. Administrative methods must
    // never be exposed to a player connection.
    storage::Player execute(std::int32_t uid, std::string_view action, const Json& args,
                            std::optional<std::int64_t> revision = std::nullopt);
    storage::Player execute_many(std::int32_t uid, std::string_view action, const Json& args_array,
                                 std::int64_t revision);
    storage::Player administer(std::int32_t uid, std::string_view action, const Json& args);
    const Json& catalog() const noexcept { return catalog_; }

private:
    friend class Rooms;
    storage::Player apply(std::int32_t uid, std::string_view action, const Json& args, bool admin);
    storage::Repository& repository_;
    const Rules rules_;
    const Json catalog_;
};
} // namespace io::xiaohua::domain
