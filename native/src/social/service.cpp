#include <io/xiaohua/social/service.hpp>
#include <io/xiaohua/domain/values.hpp>
#include <io/xiaohua/domain/profile.hpp>
#include <io/xiaohua/support/json.hpp>

#include <sqlite3.h>

#include <algorithm>
#include <chrono>
#include <mutex>
#include <string>

namespace io::xiaohua::social {
namespace {
using domain::Error;
using domain::Json;
using Uid = std::int32_t;
using Database = std::unique_ptr<sqlite3, decltype(&sqlite3_close_v2)>;

constexpr int max_friends = 60;
constexpr int max_requests = 50; // Each direction has its own allowance.
constexpr int max_blocks = 100;
constexpr int max_messages = 200;
constexpr int max_text = 256;

void check(bool ok) {
    if (!ok) throw std::runtime_error("Social database unavailable or incompatible");
}

void script(sqlite3* db, const char* sql) {
    check(sqlite3_exec(db, sql, nullptr, nullptr, nullptr) == SQLITE_OK);
}

class Statement {
    std::unique_ptr<sqlite3_stmt, decltype(&sqlite3_finalize)> stmt_{nullptr, sqlite3_finalize};

    void bind(int index, std::int64_t value) {
        check(sqlite3_bind_int64(stmt_.get(), index, value) == SQLITE_OK);
    }
    void bind(int index, std::string_view value) {
        check(sqlite3_bind_text64(stmt_.get(), index, value.data(), value.size(),
                                  SQLITE_TRANSIENT, SQLITE_UTF8) == SQLITE_OK);
    }
    void bind(int index, const std::array<unsigned char, 32>& digest) {
        check(sqlite3_bind_blob(stmt_.get(), index, digest.data(), static_cast<int>(digest.size()),
                                SQLITE_TRANSIENT) == SQLITE_OK);
    }

public:
    template<typename... Args>
    Statement(sqlite3* db, const char* sql, const Args&... args) {
        sqlite3_stmt* stmt = nullptr;
        check(sqlite3_prepare_v2(db, sql, -1, &stmt, nullptr) == SQLITE_OK);
        stmt_.reset(stmt);
        if constexpr (sizeof...(Args) > 0) {
            int i = 0;
            (bind(++i, args), ...);
        }
    }

    bool row() {
        const int rc = sqlite3_step(stmt_.get());
        check(rc == SQLITE_ROW || rc == SQLITE_DONE);
        return rc == SQLITE_ROW;
    }
    bool peer(const Presence& candidate) {
        check(sqlite3_reset(stmt_.get()) == SQLITE_OK);
        bind(2, candidate.uid);
        bind(3, candidate.digest);
        return row();
    }
    void run() { check(!row()); }
    std::int64_t integer(int index) const { return sqlite3_column_int64(stmt_.get(), index); }
    std::int64_t scalar() {
        check(row());
        return integer(0);
    }
    std::string text(int index) const {
        const auto* data = reinterpret_cast<const char*>(sqlite3_column_text(stmt_.get(), index));
        check(data != nullptr);
        return {data, static_cast<std::size_t>(sqlite3_column_bytes(stmt_.get(), index))};
    }
};

class Transaction {
    sqlite3* db_;

public:
    Transaction(sqlite3* db, bool write) : db_(db) {
        script(db, write ? "BEGIN IMMEDIATE" : "BEGIN");
    }
    Transaction(const Transaction&) = delete;
    Transaction& operator=(const Transaction&) = delete;
    ~Transaction() {
        if (db_) sqlite3_exec(db_, "ROLLBACK", nullptr, nullptr, nullptr);
    }
    void commit() {
        script(db_, "COMMIT");
        db_ = nullptr;
    }
};

void initialize(sqlite3* db) {
    Transaction tx(db, true);
    // Match Repository's v1 checks before creating any extension objects. The
    // storage layer retains exclusive ownership of application_id/user_version.
    check(Statement(db, "PRAGMA application_id").scalar() == 0x41535441);
    check(Statement(db, "PRAGMA user_version").scalar() == 1);
    Statement(db, R"(
        SELECT a.id,a.username,a.uid,a.disabled,a.salt,a.password_hash,s.digest,s.expires_at,p.version,p.state
        FROM accounts a LEFT JOIN sessions s USING(uid) LEFT JOIN players p USING(uid) LIMIT 0
    )").run();
    check(Statement(db, "SELECT count(*) FROM uid_counter WHERE id=1 AND value>=0").scalar() == 1);

    if (!Statement(db, "SELECT 1 FROM sqlite_schema WHERE name GLOB 'social_*'").row()) {
        script(db, R"(
            CREATE TABLE social_meta(
                id INTEGER PRIMARY KEY CHECK(id=1), version INTEGER NOT NULL
            ) STRICT;
            INSERT INTO social_meta VALUES(1,1);

            CREATE TABLE social_links(
                lo INTEGER NOT NULL REFERENCES accounts(uid) ON DELETE CASCADE,
                hi INTEGER NOT NULL REFERENCES accounts(uid) ON DELETE CASCADE,
                requester INTEGER CHECK(requester IN (lo,hi)),
                read_lo INTEGER NOT NULL DEFAULT 0 CHECK(read_lo>=0),
                read_hi INTEGER NOT NULL DEFAULT 0 CHECK(read_hi>=0),
                CHECK(lo<hi), PRIMARY KEY(lo,hi)
            ) STRICT, WITHOUT ROWID;
            CREATE INDEX social_by_hi ON social_links(hi,lo);

            CREATE TABLE social_blocks(
                owner INTEGER NOT NULL REFERENCES accounts(uid) ON DELETE CASCADE,
                peer INTEGER NOT NULL REFERENCES accounts(uid) ON DELETE CASCADE,
                CHECK(owner<>peer), PRIMARY KEY(owner,peer)
            ) STRICT, WITHOUT ROWID;
            CREATE INDEX social_by_peer ON social_blocks(peer);

            CREATE TABLE social_messages(
                id INTEGER PRIMARY KEY AUTOINCREMENT,
                lo INTEGER NOT NULL, hi INTEGER NOT NULL,
                sender INTEGER NOT NULL CHECK(sender IN (lo,hi)),
                body TEXT NOT NULL, sent_at INTEGER NOT NULL,
                FOREIGN KEY(lo,hi) REFERENCES social_links(lo,hi) ON DELETE CASCADE
            ) STRICT;
            CREATE INDEX social_history ON social_messages(lo,hi,id);

            CREATE VIEW social_contacts AS
                SELECT lo AS uid,hi AS peer,requester,read_lo AS cursor,lo,hi FROM social_links
                UNION ALL
                SELECT hi,lo,requester,read_hi,lo,hi FROM social_links;
        )");
    }

    check(Statement(db, "SELECT version FROM social_meta WHERE id=1").scalar() == 1);
    Statement(db, R"(
        SELECT c.uid,c.peer,c.requester,c.cursor,b.owner,b.peer,m.id,m.sender,m.body,m.sent_at
        FROM social_contacts c LEFT JOIN social_blocks b ON b.owner=c.uid
        LEFT JOIN social_messages m USING(lo,hi) LIMIT 0
    )").run();
    tx.commit();
}

Database open_database(const std::filesystem::path& path) {
    const auto name = path.u8string();
    check(!name.empty() && name != u8":memory:" && !name.starts_with(u8"file:") &&
          name.find(char8_t{}) == std::u8string::npos);
    sqlite3* raw = nullptr;
    const int flags = SQLITE_OPEN_READWRITE | SQLITE_OPEN_NOFOLLOW;
    const int rc = sqlite3_open_v2(reinterpret_cast<const char*>(name.c_str()), &raw, flags, nullptr);
    Database db(raw, sqlite3_close_v2);
    check(rc == SQLITE_OK && sqlite3_db_readonly(raw, "main") == 0);
    check(sqlite3_busy_timeout(raw, 5000) == SQLITE_OK);
    check(sqlite3_db_config(raw, SQLITE_DBCONFIG_DEFENSIVE, 1, nullptr) == SQLITE_OK);
    script(raw, "PRAGMA trusted_schema=OFF; PRAGMA foreign_keys=ON; PRAGMA synchronous=FULL;");
    check(Statement(raw, "PRAGMA foreign_keys").scalar() == 1);
    initialize(raw);
    return db;
}

void require_account(sqlite3* db, Uid uid, bool allow_disabled = false) {
    Statement query(db, "SELECT disabled FROM accounts WHERE uid=?", uid);
    if (!query.row() || (!allow_disabled && query.integer(0))) throw Error("ACCOUNT_UNAVAILABLE");
}

// The canonical key is independent of the authenticated endpoint. A NULL
// requester denotes acceptance. A missing row denotes no relationship.
struct Pair {
    Uid uid;
    Uid peer;
    Uid lo = std::min(uid, peer);
    Uid hi = std::max(uid, peer);
};

void require_capacity(sqlite3* db, const Pair& p, bool requesting) {
    for (auto uid : {p.uid, p.peer}) {
        Statement counts(db, R"(
            SELECT count(*) FILTER (WHERE requester IS NULL),
                   count(*) FILTER (WHERE requester=?1),
                   count(*) FILTER (WHERE requester<>?1)
            FROM social_contacts WHERE uid=?1
        )", uid);
        check(counts.row());
        if (counts.integer(0) >= max_friends) throw Error("FRIEND_LIMIT");
        if (requesting && counts.integer(uid == p.uid ? 1 : 2) >= max_requests) throw Error("REQUEST_LIMIT");
    }
}

bool blocked(sqlite3* db, Uid owner, Uid peer) {
    return Statement(db, "SELECT 1 FROM social_blocks WHERE owner=? AND peer=?", owner, peer).row();
}

void unlink_pair(sqlite3* db, const Pair& p) {
    Statement(db, "DELETE FROM social_links WHERE lo=? AND hi=?", p.lo, p.hi).run();
}

Json change_block(sqlite3* db, const Pair& p, bool add) {
    if (!add) {
        Statement(db, "DELETE FROM social_blocks WHERE owner=? AND peer=?", p.uid, p.peer).run();
        if (!sqlite3_changes(db)) throw Error("NOT_BLOCKED");
        return {{"targetUid", p.peer}, {"status", "none"}};
    }
    if (!blocked(db, p.uid, p.peer)) {
        if (Statement(db, "SELECT count(*) FROM social_blocks WHERE owner=?", p.uid).scalar() >= max_blocks)
            throw Error("BLOCK_LIMIT");
        Statement(db, "INSERT INTO social_blocks(owner,peer) VALUES(?,?)", p.uid, p.peer).run();
    }
    unlink_pair(db, p);
    return {{"targetUid", p.peer}, {"status", "blocked"}};
}

Json friendship(sqlite3* db, const Pair& p, std::string_view action) {
    auto result = [&](const char* status) -> Json { return {{"targetUid", p.peer}, {"status", status}}; };
    Statement link(db, "SELECT coalesce(requester,0) FROM social_links WHERE lo=? AND hi=?", p.lo, p.hi);
    const auto requester = link.row() ? link.integer(0) : -1;
    if (action == "friend.request") {
        if (requester == 0) throw Error("ALREADY_FRIENDS");
        if (requester > 0) return result(requester == p.uid ? "outgoing" : "incoming");
        require_capacity(db, p, true);
        Statement(db, "INSERT INTO social_links(lo,hi,requester) VALUES(?,?,?)", p.lo, p.hi, p.uid).run();
        return result("outgoing");
    }
    if (action == "friend.accept") {
        if (requester == 0) return result("friends");
        if (requester != p.peer) throw Error("NO_INCOMING_REQUEST");
        require_capacity(db, p, false);
        Statement(db, "UPDATE social_links SET requester=NULL WHERE lo=? AND hi=?", p.lo, p.hi).run();
        return result("friends");
    }
    if (action == "friend.decline") {
        if (requester != p.peer) throw Error("NO_INCOMING_REQUEST");
    } else if (action == "friend.cancel") {
        if (requester != p.uid) throw Error("NO_OUTGOING_REQUEST");
    } else if (action == "friend.remove") {
        if (requester != 0) throw Error("NOT_FRIENDS");
    } else {
        throw Error("UNKNOWN_ACTION");
    }
    unlink_pair(db, p);
    return result("none");
}

constexpr auto contact_query = R"(
    SELECT peer,requester,cursor,(
        SELECT count(*) FROM social_messages m
        WHERE m.lo=c.lo AND m.hi=c.hi AND m.sender=c.peer AND m.id>c.cursor
    ) FROM social_contacts c WHERE uid=?1 AND (?2=0 OR peer=?2) ORDER BY peer
)";

Json contacts(sqlite3* db, Uid uid) {
    Json result{{"friends", Json::array()}, {"incoming", Json::array()}, {"outgoing", Json::array()},
                {"blocked", Json::array()}};
    std::int64_t unread = 0;
    Statement query(db, contact_query, uid, 0);
    while (query.row()) {
        Json item{{"uid", query.integer(0)}};
        if (auto requester = query.integer(1)) {
            result[requester == uid ? "outgoing" : "incoming"].push_back(std::move(item));
        } else {
            item["readThrough"] = query.integer(2);
            item["unread"] = query.integer(3);
            unread += query.integer(3);
            result["friends"].push_back(std::move(item));
        }
    }
    result["unread"] = unread;
    Statement blocks(db, "SELECT peer FROM social_blocks WHERE owner=? ORDER BY peer", uid);
    while (blocks.row()) result["blocked"].push_back({{"uid", blocks.integer(0)}});
    return result;
}

Json chat_state(sqlite3* db, const Pair& p) {
    Statement query(db, contact_query, p.uid, p.peer);
    check(query.row() && !query.integer(1));
    return {{"readThrough", query.integer(2)}, {"unread", query.integer(3)}};
}

Json message(const Pair& p, std::int64_t id, std::int64_t sender, std::string text, std::int64_t time) {
    return {{"id", id}, {"senderUid", sender}, {"targetUid", sender == p.uid ? p.peer : p.uid},
            {"text", std::move(text)}, {"sentAt", time}};
}

Json send(sqlite3* db, const Pair& p, const Json& value) {
    auto text = domain::text(value, max_text);
    // Native callers can construct JSON strings directly, bypassing the parser.
    try {
        (void)value.dump();
    } catch (const Json::type_error&) {
        throw Error("INVALID_TEXT");
    }
    const auto time = std::chrono::duration_cast<std::chrono::seconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();
    Statement(db, "INSERT INTO social_messages(lo,hi,sender,body,sent_at) VALUES(?,?,?,?,?)",
              p.lo, p.hi, p.uid, text, time).run();
    const auto id = sqlite3_last_insert_rowid(db);
    Statement(db, R"(
        DELETE FROM social_messages WHERE id IN (
            SELECT id FROM social_messages WHERE lo=? AND hi=? ORDER BY id DESC LIMIT -1 OFFSET ?
        )
    )", p.lo, p.hi, max_messages).run();
    return message(p, id, p.uid, std::move(text), time);
}

Json history(sqlite3* db, const Pair& p, const Json& args) {
    const auto limit = args.contains("limit") ? domain::number(args.at("limit"), 1, 50) : 20;
    const auto before = args.contains("beforeId") ? domain::number(args.at("beforeId"), 1, INT64_MAX) : 0;
    Statement query(db, R"(
        SELECT id,sender,body,sent_at FROM social_messages
        WHERE lo=?1 AND hi=?2 AND (?3=0 OR id<?3) ORDER BY id DESC LIMIT ?4
    )", p.lo, p.hi, before, limit + 1);
    auto messages = Json::array();
    bool more = false;
    while (query.row()) {
        if (messages.size() == static_cast<std::size_t>(limit)) {
            more = true;
            break;
        }
        messages.push_back(message(p, query.integer(0), query.integer(1), query.text(2), query.integer(3)));
    }
    std::reverse(messages.begin(), messages.end());
    auto result = chat_state(db, p);
    result["messages"] = std::move(messages);
    result["hasMore"] = more;
    return result;
}

Json mark_read(sqlite3* db, const Pair& p, const Json& value) {
    const auto id = domain::number(value, 1, INT64_MAX);
    if (!Statement(db, "SELECT 1 FROM social_messages WHERE lo=? AND hi=? AND id=?", p.lo, p.hi, id).row())
        throw Error("MESSAGE_NOT_FOUND");
    Statement(db, R"(
        UPDATE social_links SET
            read_lo=CASE WHEN lo=?1 THEN max(read_lo,?2) ELSE read_lo END,
            read_hi=CASE WHEN hi=?1 THEN max(read_hi,?2) ELSE read_hi END
        WHERE lo=?3 AND hi=?4
    )", p.uid, id, p.lo, p.hi).run();
    return chat_state(db, p);
}

void validate_arguments(std::string_view action, const Json& args) {
    if (!args.is_object() || !args.contains("targetUid")) throw Error("INVALID_PARAMETERS");
    for (const auto& [key, value] : args.items()) {
        if (key == "targetUid") continue;
        if (action == "chat.send" && key == "text") continue;
        if (action == "chat.history" && (key == "beforeId" || key == "limit")) continue;
        if (action == "chat.read" && key == "messageId") continue;
        throw Error("INVALID_PARAMETERS");
    }
    if ((action == "chat.send" && !args.contains("text")) ||
        (action == "chat.read" && !args.contains("messageId"))) throw Error("INVALID_PARAMETERS");
}

Json apply(sqlite3* db, const Pair& p, std::string_view action, const Json& args) {
    require_account(db, p.uid);
    // Disabled peers cannot receive new requests or chat. Existing contacts
    // must still be removable so they cannot permanently consume capacity.
    bool cleanup = action == "friend.remove" || action == "friend.cancel" ||
                   action == "friend.decline" || action == "friend.unblock";
    require_account(db, p.peer, cleanup);
    if (action == "friend.block" || action == "friend.unblock")
        return change_block(db, p, action == "friend.block");
    if (blocked(db, p.uid, p.peer) || blocked(db, p.peer, p.uid)) throw Error("ACCOUNT_UNAVAILABLE");
    const bool showcase = action == "friend.showcase";
    if (!showcase && action.starts_with("friend.")) return friendship(db, p, action);
    if (!showcase && action != "chat.send" && action != "chat.history" && action != "chat.read")
        throw Error("UNKNOWN_ACTION");
    if (!Statement(db, "SELECT 1 FROM social_links WHERE lo=? AND hi=? AND requester IS NULL", p.lo, p.hi).row())
        throw Error("NOT_FRIENDS");
    if (showcase) {
        // Both participants and the relationship were checked in this read
        // transaction. Do not fetch a friend's profile, inventory or messages.
        Statement display(db, "SELECT coalesce(json_extract(state,'$.profile.showcase'),'{}')"
                              " FROM players WHERE uid=?", p.peer);
        const Json selection = display.row() ? support::document(display.text(0)) : Json::object();
        return domain::profile::showcase(selection);
    }
    if (action == "chat.send") return send(db, p, args.at("text"));
    if (action == "chat.read") return mark_read(db, p, args.at("messageId"));
    return history(db, p, args);
}
} // namespace

struct Service::Impl {
    Database db;
    std::mutex mutex;

    explicit Impl(const std::filesystem::path& path) : db(open_database(path)) {}
};

Service::Service(const std::filesystem::path& existing_database) : impl_(std::make_unique<Impl>(existing_database)) {}
Service::~Service() = default;

Json Service::view(std::int32_t uid) const {
    std::lock_guard lock(impl_->mutex);
    auto* db = impl_->db.get();
    Transaction tx(db, false);
    require_account(db, uid);
    auto result = contacts(db, uid);
    tx.commit();
    return result;
}

Json Service::online(const Presence& viewer, std::span<const Presence> candidates) const {
    auto result = Json::array();
    std::lock_guard lock(impl_->mutex);
    auto* db = impl_->db.get();
    Transaction tx(db, false);
    const auto now = std::chrono::duration_cast<std::chrono::seconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();
    // Both links must still own their login. This also sees revocations on a
    // separate dispatch process that cannot close game-node links directly.
    if (!Statement(db, R"(
        SELECT 1 FROM sessions JOIN accounts USING(uid)
        WHERE uid=? AND digest=? AND expires_at>? AND disabled=0
    )", viewer.uid, viewer.digest, now).row()) throw Error("SESSION_REQUIRED");
    Statement profile(db, R"(
        SELECT coalesce(json_extract(p.state,'$.profile.nickname'),'Player'||s.uid),
               coalesce(json_extract(p.state,'$.profile.level'),1),
               coalesce(json_extract(p.state,'$.profile.avatarId'),0)
        FROM sessions s JOIN accounts a USING(uid) LEFT JOIN players p USING(uid)
        WHERE s.uid=?2 AND s.digest=?3 AND s.expires_at>?4 AND a.disabled=0
          AND NOT EXISTS (SELECT 1 FROM social_blocks WHERE owner=?1 AND peer=?2)
          AND NOT EXISTS (SELECT 1 FROM social_blocks WHERE owner=?2 AND peer=?1)
    )", viewer.uid, 0, viewer.digest, now);
    for (const auto& peer : candidates) {
        if (viewer.uid == peer.uid || !profile.peer(peer)) continue;
        result.push_back({{"uid", peer.uid}, {"nickname", domain::text(profile.text(0), 16)},
                          {"level", domain::number(profile.integer(1), 1, 255)},
                          {"avatarId", domain::number(profile.integer(2))}});
        if (result.size() > page_size) break;
    }
    tx.commit();
    return result;
}

Json Service::execute(std::int32_t uid, std::string_view action, const Json& args) {
    validate_arguments(action, args);
    const auto peer = domain::positive(args.at("targetUid"));
    if (peer == uid) throw Error("SELF_TARGET");
    std::lock_guard lock(impl_->mutex);
    auto* db = impl_->db.get();
    // Writers acquire the database lock before checking blocks, permissions,
    // and quotas. Multiple server processes therefore observe the same rules.
    Transaction tx(db, action != "chat.history" && action != "friend.showcase");
    auto result = apply(db, {uid, peer}, action, args);
    tx.commit();
    return result;
}

} // namespace io::xiaohua::social
