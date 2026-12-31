#include "visits.hpp"
#include "sqlite.hpp"
#include <io/xiaohua/domain/rule_data.hpp>
#include <io/xiaohua/domain/gallery.hpp>
#include <io/xiaohua/support/json.hpp>
#include <chrono>

namespace io::xiaohua::social::detail {
using domain::Json;
using domain::Error;
using domain::positive;
using domain::number;
using domain::rule_data::fields;

void initialize_visits(sqlite3* db) {
    // An additive extension. Older backups without any home visit objects
    // remain valid. Refuse to silently "repair" partially missing objects.
    if (!Statement(db, "SELECT 1 FROM sqlite_schema WHERE name GLOB 'social_home_*'").row()) {
        script(db, R"(
            CREATE TABLE social_home_access(
                owner INTEGER PRIMARY KEY REFERENCES accounts(uid) ON DELETE CASCADE,
                policy TEXT NOT NULL CHECK(policy IN ('closed','approval','friends')),
                revision INTEGER NOT NULL CHECK(revision>0)
            ) STRICT;
            CREATE TABLE social_home_visits(
                id INTEGER PRIMARY KEY AUTOINCREMENT,
                guest INTEGER NOT NULL UNIQUE REFERENCES sessions(uid) ON DELETE CASCADE,
                host INTEGER NOT NULL REFERENCES sessions(uid) ON DELETE CASCADE,
                guest_stamp BLOB NOT NULL CHECK(length(guest_stamp)=32),
                host_stamp BLOB NOT NULL CHECK(length(host_stamp)=32),
                approved INTEGER NOT NULL CHECK(approved IN (0,1)),
                until_at INTEGER NOT NULL CHECK(until_at>0),
                lo INTEGER NOT NULL, hi INTEGER NOT NULL,
                FOREIGN KEY (lo,hi) REFERENCES social_links(lo,hi) ON DELETE CASCADE,
                CHECK(guest<>host AND guest IN (lo,hi) AND host IN (lo,hi))
            ) STRICT;
            CREATE INDEX social_home_by_host ON social_home_visits(host,approved);
            CREATE VIEW social_home_live AS
                SELECT v.id, v.guest, v.host, v.approved, v.until_at, s.expires_at AS guest_until,
                       t.expires_at AS host_until
                FROM social_home_visits v
                JOIN social_home_access p ON p.owner=v.host AND p.policy<>'closed'
                JOIN sessions s ON s.uid=v.guest AND s.digest=v.guest_stamp
                JOIN sessions t ON t.uid=v.host AND t.digest=v.host_stamp
                JOIN accounts a ON a.uid=v.guest AND a.disabled=0
                JOIN accounts b ON b.uid=v.host AND b.disabled=0
                JOIN social_links f ON f.lo=v.lo AND f.hi=v.hi AND f.requester IS NULL
                WHERE NOT EXISTS (SELECT 1 FROM social_blocks WHERE owner=v.host AND peer=v.guest)
                  AND NOT EXISTS (SELECT 1 FROM social_blocks WHERE owner=v.guest AND peer=v.host);
        )");
    }
    Statement(db, R"(
        SELECT l.id,l.guest,l.host,l.approved,l.until_at,l.guest_until,l.host_until,p.policy,p.revision
        FROM social_home_live l JOIN social_home_access p ON p.owner=l.host LIMIT 0
    )").run();
}

namespace {
using Uid = std::int32_t;
constexpr std::int64_t request_seconds = 90, visit_seconds = 900, max_visitors = 4, max_queue = 16;
constexpr std::int64_t max_safe = 9007199254740991LL;
constexpr auto live = R"(
    SELECT id,guest,host,approved,min(until_at,guest_until,host_until) FROM social_home_live
    WHERE (guest=? OR host=?) AND min(until_at,guest_until,host_until)>? ORDER BY id
)";

void online(sqlite3* db, Uid uid, std::int64_t now) {
    if (!Statement(db, "SELECT 1 FROM sessions JOIN accounts USING(uid) WHERE uid=? AND expires_at>? AND disabled=0",
                   uid, now).row()) throw Error("VISIT_OFFLINE");
}

void friend_pair(sqlite3* db, Uid a, Uid b) {
    if (a == b) throw Error("SELF_TARGET");
    if (!Statement(db, R"(
        SELECT 1 FROM social_links WHERE lo=? AND hi=? AND requester IS NULL
        AND NOT EXISTS (SELECT 1 FROM social_blocks WHERE owner=? AND peer=?)
        AND NOT EXISTS (SELECT 1 FROM social_blocks WHERE owner=? AND peer=?)
    )", std::min(a,b), std::max(a,b), a, b, b, a).row()) throw Error("NOT_FRIENDS");
}

void ready(sqlite3* db, Uid host) {
    Statement q(db, "SELECT coalesce(json_extract(state,'$.housing.mode'),'') FROM players WHERE uid=?", host);
    if (!q.row() || q.text(0).empty()) throw Error("HOME_REQUIRED");
    if (q.text(0) != "view") throw Error("HOME_EDIT_ACTIVE");
}

// House numbers, layout geometry and aggregate comfort are explicitly
// shared. Never copy a private player or housing object into the response.
Json layout(sqlite3* db, Uid guest, Uid host, std::int64_t id, std::int64_t now) {
    Statement q(db, R"(
        SELECT json_object('placements',json_extract(p.state,'$.housing.placements'),
                           'exhibit',json_extract(p.state,'$.gallery.exhibit')),
               json_extract(p.state,'$.housing.comfort'),
               coalesce(json_extract(p.state,'$.estates.moduleId'),0),min(l.until_at,l.host_until,l.guest_until)
        FROM social_home_live l JOIN players p ON p.uid=l.host
        WHERE l.guest=? AND l.host=? AND l.id=? AND l.approved=1 AND min(l.until_at,l.host_until,l.guest_until)>?
          AND json_extract(p.state,'$.housing.mode')='view'
    )", guest, host, id, now);
    if (!q.row()) throw Error("VISIT_UNAVAILABLE");
    const auto projected = support::document(q.text(0), 65536);
    const auto& objects = projected.at("placements");
    if (!objects.is_array() || objects.size() > 128) throw Error("INVALID_HOME_LAYOUT");
    auto placements = Json::array();
    for (const auto& item : objects) {
        const auto rot = number(item.at("rotation"), 0, 270);
        if (rot % 90) throw Error("INVALID_HOME_LAYOUT");
        placements.push_back({{"furnitureId", positive(item.at("furnitureId"))}, {"rotation", rot},
                              {"x", number(item.at("x"), 0, 127)}, {"z", number(item.at("z"), 0, 127)}});
    }
    Json result{{"ownerUid", host}, {"visitId", id}, {"comfort", number(q.integer(1), 0, 1280000)},
                {"moduleId", number(q.integer(2))}, {"placements", std::move(placements)}, {"expiresAt", q.integer(3)}};
    const auto& exhibit = projected.at("exhibit");
    if (!exhibit.is_null()) result["exhibit"] = domain::gallery::exhibit(exhibit);
    return result;
}

Json access(sqlite3* db, Uid host) {
    Statement q(db, "SELECT policy,revision FROM social_home_access WHERE owner=?", host);
    if (!q.row()) return {{"access", "closed"}, {"version", 0}};
    return {{"access", q.text(0)}, {"version", q.integer(1)}};
}

Json list(sqlite3* db, Uid viewer, std::int64_t now) {
    auto result = access(db, viewer);
    result["visitors"] = Json::array();
    result["incoming"] = Json::array();
    Statement q(db, live, viewer, viewer, now);
    while (q.row()) {
        const bool outgoing = q.integer(1) == viewer, accepted = q.integer(3) != 0;
        Json row{{"uid", q.integer(outgoing ? 2 : 1)}, {"visitId", q.integer(0)},
                 {"status", accepted ? "visiting" : "pending"}, {"expiresAt", q.integer(4)}};
        if (outgoing) result["outgoing"] = std::move(row);
        else result[accepted ? "visitors" : "incoming"].push_back(std::move(row));
    }
    return result;
}

Json options(sqlite3* db, Uid host, const Json& args) {
    fields(args, {"access"}, {"version"});
    const auto& policy = args.at("access");
    if (policy != "closed" && policy != "approval" && policy != "friends") throw Error("INVALID_HOME_ACCESS");
    auto previous = access(db, host);
    const auto version = number(previous.at("version"), 0, max_safe - 1);
    if (args.contains("version") && number(args.at("version"), 0, max_safe) != version) throw Error("VISIT_CHANGED");
    if (previous.at("access") == policy) return previous;
    if (policy != "closed") ready(db, host);
    Statement(db, R"(
        INSERT INTO social_home_access(owner,policy,revision) VALUES (?,?,?)
        ON CONFLICT(owner) DO UPDATE SET policy=excluded.policy,revision=excluded.revision
    )", host, policy.get_ref<const std::string&>(), version + 1).run();
    Statement(db, "DELETE FROM social_home_visits WHERE host=?", host).run();
    return {{"access", policy}, {"version", version + 1}};
}

void expire(sqlite3* db, Uid actor, Uid host, std::int64_t now) {
    // Limit cleanup to rows relevant to this request. Rotation invalidates
    // old stamps even if the UID's session row was replaced in place.
    Statement(db, R"(
       DELETE FROM social_home_visits AS v WHERE (guest=? OR host=?) AND NOT EXISTS (
         SELECT 1 FROM social_home_live l WHERE l.id=v.id AND min(l.until_at,l.guest_until,l.host_until)>?
       )
    )", actor, host, now).run();
}

void capacity(sqlite3* db, Uid host, bool accepted) {
    const auto used = Statement(db, "SELECT count(*) FROM social_home_visits WHERE host=? AND approved=?",
                                host, accepted ? 1 : 0).scalar();
    if (used >= (accepted ? max_visitors : max_queue)) throw Error("VISIT_CAPACITY");
}

Json request(sqlite3* db, Uid guest, Uid host, std::int64_t now) {
    friend_pair(db, guest, host);
    const auto policy = access(db, host).at("access");
    if (policy == "closed") throw Error("HOME_CLOSED");
    online(db, host, now);
    ready(db, host);
    expire(db, guest, host, now);
    const auto current = list(db, guest, now);
    if (current.contains("outgoing")) {
        const auto& existing = current.at("outgoing");
        if (existing.at("uid") != host) throw Error("VISIT_IN_PROGRESS");
        return existing;
    }
    const bool enter = policy == "friends";
    capacity(db, host, enter);
    Statement(db, R"(
        INSERT INTO social_home_visits(guest,host,guest_stamp,host_stamp,approved,until_at,lo,hi)
        SELECT s.uid,t.uid,s.digest,t.digest,?,?,?,? FROM sessions s,sessions t WHERE s.uid=? AND t.uid=?
    )", enter ? 1 : 0, now + (enter ? visit_seconds : request_seconds), std::min(guest,host), std::max(guest,host),
       guest, host).run();
    check(sqlite3_changes(db) == 1 && sqlite3_last_insert_rowid(db) <= max_safe);
    return list(db, guest, now).at("outgoing");
}

void match(const Json& args, std::int64_t id) {
    if (args.contains("visitId") && number(args.at("visitId"), 1, max_safe) != id) throw Error("VISIT_CHANGED");
}

Json respond(sqlite3* db, Uid host, Uid guest, const Json& args, std::int64_t now) {
    fields(args, {"targetUid", "accept"}, {"visitId"});
    if (!args.at("accept").is_boolean()) throw Error("INVALID_VISIT_DECISION");
    expire(db, guest, host, now);
    Statement q(db, "SELECT id FROM social_home_visits WHERE host=? AND guest=? AND approved=0", host, guest);
    if (!q.row()) throw Error("NO_VISIT_REQUEST");
    const auto id = q.integer(0);
    match(args, id);
    const bool yes = args.at("accept").get<bool>();
    if (yes) {
        ready(db, host);
        capacity(db, host, true);
        Statement(db, "UPDATE social_home_visits SET approved=1,until_at=? WHERE id=?", now + visit_seconds, id).run();
    } else {
        Statement(db, "DELETE FROM social_home_visits WHERE id=?", id).run();
    }
    return {{"visitId", id}, {"targetUid", guest}, {"status", yes ? "visiting" : "declined"}};
}
} // namespace

Json visit(sqlite3* db, std::int32_t viewer, std::string_view action, const Json& args) {
    const bool read = action == "visit.list" || action == "visit.layout";
    Transaction tx(db, !read);
    const auto now = std::chrono::duration_cast<std::chrono::seconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();
    online(db, viewer, now);
    Json result;
    if (action == "visit.list") {
        fields(args, {});
        result = list(db, viewer, now);
    } else if (action == "visit.options") {
        result = options(db, viewer, args);
    } else if (action == "visit.kick" && args.contains("all")) {
        fields(args, {"all"});
        if (args.at("all") != true) throw Error("INVALID_VISIT_DECISION");
        Statement(db, "DELETE FROM social_home_visits WHERE host=?", viewer).run();
        result = {{"status", "cleared"}};
    } else {
        if (!args.is_object() || !args.contains("targetUid")) throw Error("INVALID_PARAMETERS");
        const auto peer = positive(args.at("targetUid"));
        if (viewer == peer) throw Error("SELF_TARGET");
        if (action == "visit.request") {
            fields(args, {"targetUid"});
            result = request(db, viewer, peer, now);
        } else if (action == "visit.layout") {
            fields(args, {"targetUid", "visitId"});
            result = layout(db, viewer, peer, number(args.at("visitId"), 1, max_safe), now);
        } else if (action == "visit.respond") {
            result = respond(db, viewer, peer, args, now);
        } else if (action == "visit.leave" || action == "visit.kick") {
            fields(args, {"targetUid"}, {"visitId"});
            const auto host = action == "visit.leave" ? peer : viewer;
            const auto guest = action == "visit.leave" ? viewer : peer;
            expire(db, guest, host, now);
            Statement q(db, "SELECT id FROM social_home_visits WHERE host=? AND guest=?", host, guest);
            if (!q.row()) throw Error("VISIT_UNAVAILABLE");
            match(args, q.integer(0));
            Statement(db, "DELETE FROM social_home_visits WHERE id=?", q.integer(0)).run();
            result = {{"targetUid", peer}, {"status", "ended"}};
        } else throw Error("UNKNOWN_ACTION");
    }
    tx.commit();
    return result;
}
} // namespace io::xiaohua::social::detail
