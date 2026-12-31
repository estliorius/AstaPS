#include <io/xiaohua/storage/rooms.hpp>
#include <io/xiaohua/support/json.hpp>
#include "sqlite.hpp"

#include <set>

namespace io::xiaohua::storage {
namespace {
using namespace internal;
using Json = nlohmann::json;

constexpr std::size_t max_room_bytes = 256U << 10;
constexpr std::int64_t max_js_integer = 9007199254740991LL;

struct Seats {
    std::set<std::int32_t> present, invited;
    bool listed;
};

std::int32_t participant(const Json& uid) {
    if (!uid.is_number_integer() || uid < 1 || uid > INT32_MAX ||
        (uid.is_number_unsigned() && uid.get<std::uint64_t>() > INT32_MAX))
        throw std::invalid_argument("Invalid room participant");
    return uid.get<std::int32_t>();
}

Seats seats(const Json& state) {
    Seats result{};
    const auto& members = state.at("members");
    const auto& invites = state.at("invites");
    if (!members.is_array() || members.size() > 4 || !invites.is_array() || invites.size() > 16)
        throw std::invalid_argument("Room capacity exceeded");
    for (const auto& member : members)
        if (!result.present.insert(participant(member.at("uid"))).second)
            throw std::invalid_argument("Duplicate room member");
    if (!members.empty() && !result.present.contains(participant(state.at("hostUid"))))
        throw std::invalid_argument("Missing room leader");
    for (const auto& value : invites) {
        const auto uid = participant(value);
        if (result.present.contains(uid) || !result.invited.insert(uid).second)
            throw std::invalid_argument("Duplicate room invite");
    }
    const auto& phase = state.at("phase");
    if (phase != "lobby" && phase != "active" && phase != "cleared" && phase != "defeat" && phase != "abandoned")
        throw std::invalid_argument("Invalid room phase");
    result.listed = phase == "lobby" && state.at("public").get<bool>();
    return result;
}

Room extract(const Statement& query) {
    auto state = support::document(query.text(3, max_room_bytes), max_room_bytes);
    return {query.integer(0), query.integer(1), query.integer(2), std::move(state)};
}

void expire(sqlite3* db, std::int64_t now) {
    Statement query(db, "DELETE FROM party_rooms WHERE expires_at<=?");
    query.bind(1, now);
    query.run();
}

bool has_blocks(sqlite3* db) {
    return scalar(db, "SELECT count(*) FROM sqlite_schema WHERE type='table' AND name='social_blocks'") != 0;
}

bool blocked(sqlite3* db, std::int32_t uid, std::int32_t peer) {
    Statement block(db, "SELECT 1 FROM social_blocks WHERE (owner=?1 AND peer=?2) OR (owner=?2 AND peer=?1)");
    block.bind(1, uid);
    block.bind(2, peer);
    return block.row();
}

Seats indices(sqlite3* db, std::int64_t id) {
    Seats result{};
    Statement users(db, R"(SELECT uid,1 FROM party_members WHERE room_id=?1 UNION ALL
                            SELECT uid,0 FROM party_invites WHERE room_id=?1)");
    users.bind(1, id);
    while (users.row()) {
        auto& list = users.integer(1) ? result.present : result.invited;
        list.insert(static_cast<std::int32_t>(users.integer(0)));
    }
    return result;
}

void ensure_user(sqlite3* db, std::int32_t uid) {
    Statement query(db, "SELECT 1 FROM accounts WHERE uid=? AND disabled=0");
    query.bind(1, uid);
    if (!query.row()) throw Conflict("Unavailable participant");
}
} // namespace

bool internal::verify_rooms(sqlite3* db) {
    if (!scalar(db, "SELECT count(*) FROM sqlite_schema WHERE type='table' AND name GLOB 'party_*'")) return true;
    // Check both indexes even when the room table is empty. A partial backup
    // or divergent seat index must not be published as a working database.
    Statement index(db, "SELECT uid,room_id FROM party_members UNION ALL SELECT uid,room_id FROM party_invites LIMIT 0");
    const auto latest = scalar(db, "SELECT revision FROM party_clock WHERE id=1");
    Statement rooms(db, "SELECT id,version,expires_at,state,listed,dungeon FROM party_rooms");
    while (rooms.row()) {
        auto room = extract(rooms);
        auto indexed = seats(room.state);
        if (room.version > latest || participant(room.state.at("dungeonId")) != rooms.integer(5)) return false;
        if (indexed.present.empty() || static_cast<int>(indexed.listed) != rooms.integer(4)) return false;
        const auto stored = indices(db, room.id);
        if (stored.present != indexed.present || stored.invited != indexed.invited) return false;
    }
    return true;
}

RoomStore::RoomStore(Repository& repo) : repo_(repo) {
    std::lock_guard lock(repo_.impl_->mutex);
    auto* db = repo_.impl_->handle.get();
    Transaction tx(db);
    if (!scalar(db, "SELECT count(*) FROM sqlite_schema WHERE type='table' AND name GLOB 'party_*'")) {
        execute(db, R"(
            CREATE TABLE party_clock(
                id INTEGER PRIMARY KEY CHECK(id=1),
                revision INTEGER NOT NULL CHECK(revision BETWEEN 0 AND 9007199254740991)
            ) STRICT;
            INSERT INTO party_clock VALUES(1,0);
            CREATE TABLE party_rooms(
                id INTEGER PRIMARY KEY AUTOINCREMENT CHECK(id BETWEEN 1 AND 9007199254740991),
                version INTEGER NOT NULL CHECK(version BETWEEN 1 AND 9007199254740991),
                expires_at INTEGER NOT NULL CHECK(expires_at>0),
                listed INTEGER NOT NULL CHECK(listed IN (0,1)),
                dungeon INTEGER NOT NULL CHECK(dungeon BETWEEN 1 AND 2147483647),
                state TEXT NOT NULL
            ) STRICT;
            CREATE UNIQUE INDEX party_revision ON party_rooms(version);
            CREATE INDEX party_match ON party_rooms(listed,dungeon,id);
            CREATE INDEX party_expiry ON party_rooms(expires_at);
            CREATE INDEX party_listing ON party_rooms(listed,id);
            CREATE TABLE party_members(
                uid INTEGER PRIMARY KEY REFERENCES accounts(uid),
                room_id INTEGER NOT NULL REFERENCES party_rooms(id) ON DELETE CASCADE
            ) STRICT;
            CREATE INDEX party_member_room ON party_members(room_id);
            CREATE TABLE party_invites(
                room_id INTEGER NOT NULL REFERENCES party_rooms(id) ON DELETE CASCADE,
                uid INTEGER NOT NULL REFERENCES accounts(uid),
                PRIMARY KEY(room_id,uid)
            ) STRICT;
            CREATE INDEX party_inbox ON party_invites(uid,room_id);
        )");
    } else if (!internal::verify_rooms(db)) {
        throw std::runtime_error("Inconsistent room data");
    }
    tx.commit();
}

std::optional<Room> RoomStore::load(std::int64_t id, std::int64_t now) const {
    std::lock_guard lock(repo_.impl_->mutex);
    Statement query(repo_.impl_->handle.get(), "SELECT id,version,expires_at,state FROM party_rooms WHERE id=? AND expires_at>?");
    query.bind(1, id);
    query.bind(2, now);
    if (!query.row()) return {};
    return extract(query);
}

std::optional<Room> RoomStore::current(std::int32_t uid, std::int64_t now) const {
    std::lock_guard lock(repo_.impl_->mutex);
    Statement query(repo_.impl_->handle.get(), R"(
        SELECT r.id,r.version,r.expires_at,r.state FROM party_members m
        JOIN party_rooms r ON m.room_id=r.id WHERE m.uid=? AND r.expires_at>?
    )");
    query.bind(1, uid);
    query.bind(2, now);
    if (!query.row()) return {};
    return extract(query);
}

namespace {
// Apply visibility and capacity in the same read as the room revision. The
// automatic matcher sees public rooms only, even when the player has invites.
std::vector<Room> find_lobbies(sqlite3* db, std::int32_t uid, std::int64_t now, std::int64_t after,
                               std::int32_t dungeon = 0, std::int32_t capacity = 0) {
    std::string sql = R"(
        SELECT r.id,r.version,r.expires_at,r.state FROM party_rooms r
        WHERE r.id>?1 AND r.expires_at>?2 AND
            NOT EXISTS (SELECT 1 FROM party_members m JOIN accounts a ON m.uid=a.uid
                        WHERE m.room_id=r.id AND a.disabled=1)
    )";
    if (dungeon) {
        sql += R"( AND r.listed=1 AND r.dungeon=?4 AND
            (SELECT count(*) FROM party_members m WHERE m.room_id=r.id) < ?5)";
    } else {
        sql += " AND (r.listed=1 OR r.id IN (SELECT room_id FROM party_invites WHERE uid=?3))";
    }
    const bool social = has_blocks(db);
    if (social) sql += R"(
        AND NOT EXISTS (SELECT 1 FROM party_members m JOIN social_blocks b ON
            (b.owner=m.uid AND b.peer=?3) OR (b.owner=?3 AND b.peer=m.uid)
            WHERE m.room_id=r.id)
    )";
    sql += dungeon ? " ORDER BY r.id LIMIT 1" : " ORDER BY r.id LIMIT 51";
    Statement query(db, sql.c_str());
    query.bind(1, after);
    query.bind(2, now);
    if (social || !dungeon) query.bind(3, uid);
    if (dungeon) {
        query.bind(4, dungeon);
        query.bind(5, capacity);
    }
    std::vector<Room> result;
    while (query.row()) result.push_back(extract(query));
    return result;
}
} // namespace

std::vector<Room> RoomStore::available(std::int32_t uid, std::int64_t now, std::int64_t after) const {
    std::lock_guard lock(repo_.impl_->mutex);
    return find_lobbies(repo_.impl_->handle.get(), uid, now, after);
}

std::optional<Room> RoomStore::match(std::int32_t uid, std::int64_t now, std::int32_t dungeon,
                                      std::int32_t capacity) const {
    std::lock_guard lock(repo_.impl_->mutex);
    auto result = find_lobbies(repo_.impl_->handle.get(), uid, now, 0, dungeon, capacity);
    if (result.empty()) return {};
    return std::move(result.front());
}

bool RoomStore::can_share(std::int32_t uid, std::int32_t peer) const {
    std::lock_guard lock(repo_.impl_->mutex);
    auto* db = repo_.impl_->handle.get();
    Statement user(db, "SELECT 1 FROM accounts WHERE uid=? AND disabled=0");
    user.bind(1, peer);
    if (!user.row()) return false;
    return !has_blocks(db) || !blocked(db, uid, peer);
}

void RoomStore::expect_revision(const Room& room, std::int64_t now) const {
    std::lock_guard lock(repo_.impl_->mutex);
    Statement query(repo_.impl_->handle.get(),
        "SELECT 1 FROM party_rooms WHERE id=? AND version=? AND expires_at>?");
    query.bind(1, room.id);
    query.bind(2, room.version);
    query.bind(3, now);
    if (!query.row()) throw Conflict("Stale room version");
}

void RoomStore::purge(std::int64_t now) {
    std::lock_guard lock(repo_.impl_->mutex);
    expire(repo_.impl_->handle.get(), now);
}

void RoomStore::publish(Room& room, std::int32_t actor, std::int64_t now,
                        std::span<const Player> players, bool persist, std::int32_t match_capacity) {
    const bool create = room.id == 0;
    if (room.version < 0 || room.version >= max_js_integer || room.id < 0 || create != (room.version == 0) ||
        room.expires <= now || now < 0 || room.expires - now > 86400)
        throw std::invalid_argument("Invalid room revision or expiry");
    const auto indexed = seats(room.state);
    const bool close = indexed.present.empty();
    const auto dungeon = participant(room.state.at("dungeonId"));
    if (match_capacity && (match_capacity < 1 || match_capacity > 4 || !create || !indexed.listed))
        throw std::invalid_argument("Invalid automatic match");
    if ((close && (create || persist || !players.empty())) || (create && !indexed.present.contains(actor)))
        throw std::invalid_argument("Invalid room transition");
    const auto encoded = room.state.dump();
    if (encoded.size() > max_room_bytes) throw std::invalid_argument("Room too large");
    std::vector<std::string> documents;
    std::set<std::int32_t> touched;
    for (const auto& player : players) {
        if (!indexed.present.contains(player.uid) || !touched.insert(player.uid).second)
            throw std::invalid_argument("Unexpected player update");
        if (persist) documents.push_back(encode_player(player.state));
    }
    if (persist && touched != indexed.present) throw std::invalid_argument("Incomplete group settlement");

    std::lock_guard lock(repo_.impl_->mutex);
    auto* db = repo_.impl_->handle.get();
    Transaction tx(db);
    ensure_user(db, actor);
    expire(db, now);
    // Re-check after acquiring the SQLite writer lock so that a simultaneous
    // pair of first arrivals cannot both open an empty public lobby.
    if (match_capacity && !find_lobbies(db, actor, now, 0, dungeon, match_capacity).empty())
        throw Conflict("A matching lobby just became available");
    // Authorization and admission must still hold after BEGIN IMMEDIATE.
    // Avoid rebuilding all membership indexes on chat and combat updates.
    const auto previous = create ? Seats{} : indices(db, room.id);
    if (!previous.present.contains(actor) && !indexed.present.contains(actor))
        throw Conflict("Room membership changed");
    if (indexed.present != previous.present || indexed.invited != previous.invited) {
        const bool social = has_blocks(db);
        auto admit = [&](std::int32_t candidate) {
            ensure_user(db, candidate);
            for (const auto peer : indexed.present) {
                if (peer == candidate) continue;
                ensure_user(db, peer);
                if (social && blocked(db, candidate, peer)) throw Conflict("Unavailable participant");
            }
        };
        for (auto uid : indexed.present)
            if (!previous.present.contains(uid)) admit(uid);
        for (auto uid : indexed.invited)
            if (!previous.invited.contains(uid)) admit(uid);
    }
    execute(db, "UPDATE party_clock SET revision=revision+1 WHERE id=1 AND revision<9007199254740991");
    if (sqlite3_changes(db) != 1) throw CapacityReached("Room revision limit reached");
    const auto next = scalar(db, "SELECT revision FROM party_clock WHERE id=1");
    auto id = room.id;
    if (close) {
        Statement remove(db, "DELETE FROM party_rooms WHERE id=? AND version=?");
        remove.bind(1, id);
        remove.bind(2, room.version);
        remove.run();
    } else {
        Statement save(db, create ?
            "INSERT INTO party_rooms(expires_at,listed,state,version,dungeon) VALUES(?,?,?,?,?)" :
            "UPDATE party_rooms SET expires_at=?,listed=?,state=?,version=? WHERE dungeon=? AND id=? AND version=?");
        save.bind(1, room.expires);
        save.bind(2, indexed.listed);
        save.bind(3, encoded);
        save.bind(4, next);
        save.bind(5, dungeon);
        if (!create) {
            save.bind(6, id);
            save.bind(7, room.version);
        }
        save.run();
        if (create) id = sqlite3_last_insert_rowid(db);
    }
    if (sqlite3_changes(db) != 1) throw Conflict("Stale room version");
    if (!close && indexed.present != previous.present) {
        Statement clear(db, "DELETE FROM party_members WHERE room_id=?");
        clear.bind(1, id);
        clear.run();
        for (auto uid : indexed.present) {
            Statement join(db, "INSERT INTO party_members(room_id,uid) VALUES(?,?) ON CONFLICT(uid) DO NOTHING");
            join.bind(1, id);
            join.bind(2, uid);
            join.run();
            if (sqlite3_changes(db) != 1) throw Conflict("Member already in a room");
        }
    }
    if (!close && indexed.invited != previous.invited) {
        Statement clear(db, "DELETE FROM party_invites WHERE room_id=?");
        clear.bind(1, id);
        clear.run();
        for (auto uid : indexed.invited) {
            Statement invite(db, "INSERT INTO party_invites(room_id,uid) VALUES(?,?)");
            invite.bind(1, id);
            invite.bind(2, uid);
            invite.run();
        }
    }

    for (std::size_t i = 0; i < players.size(); ++i) {
        const auto& player = players[i];
        ensure_user(db, player.uid);
        if (persist) {
            write_player(db, player.uid, player.version, documents[i]);
        } else {
            Statement read(db, "SELECT version FROM players WHERE uid=?");
            read.bind(1, player.uid);
            if ((read.row() ? read.integer(0) : 0) != player.version) throw Conflict("Stale player version");
        }
    }
    tx.commit();
    room.id = id;
    room.version = next;
}
} // namespace io::xiaohua::storage
