#include "private_directory.hpp"
#include <io/xiaohua/domain/values.hpp>
#include <io/xiaohua/social/service.hpp>
#include <io/xiaohua/storage/storage.hpp>

#include <sqlite3.h>

#include <barrier>
#include <future>
#include <random>
#include <source_location>

namespace {
namespace fs = std::filesystem;
using io::xiaohua::domain::Error;
using io::xiaohua::domain::Json;
using io::xiaohua::social::Service;
using io::xiaohua::storage::Repository;

void require(bool ok, std::source_location where = std::source_location::current()) {
    if (!ok) throw std::runtime_error("Social test failed at line " + std::to_string(where.line()));
}

template<typename F>
void rejects(std::string_view code, F&& action, std::source_location where = std::source_location::current()) {
    try {
        action();
    } catch (const Error& error) {
        require(code == error.what(), where);
        return;
    }
    require(false, where);
}

template<typename F>
void database_error(F&& action) {
    try {
        action();
    } catch (const Error&) {
        throw;
    } catch (const std::runtime_error& error) {
        require(std::string_view(error.what()) == "Social database unavailable or incompatible");
        return;
    }
    require(false);
}

struct Temporary {
    fs::path root = fs::temp_directory_path() / ("astaps-social-" + std::to_string(std::random_device{}()));
    Temporary() { require(io::xiaohua::test::create_private_directory(root)); }
    ~Temporary() {
        std::error_code ignored;
        fs::remove_all(root, ignored);
    }
};

void sql(const fs::path& file, const char* script) {
    sqlite3* raw = nullptr;
    auto name = file.u8string();
    const auto rc = sqlite3_open_v2(reinterpret_cast<const char*>(name.c_str()), &raw, SQLITE_OPEN_READWRITE, nullptr);
    std::unique_ptr<sqlite3, decltype(&sqlite3_close_v2)> db(raw, sqlite3_close_v2);
    require(rc == SQLITE_OK);
    require(sqlite3_exec(raw, script, nullptr, nullptr, nullptr) == SQLITE_OK);
}

Json target(int peer) { return {{"targetUid", peer}}; }

Json send(Service& service, int sender, int peer, const Json& text) {
    return service.execute(sender, "chat.send", {{"targetUid", peer}, {"text", text}});
}

Json read(Service& service, int uid, int peer, const Json& id) {
    return service.execute(uid, "chat.read", {{"targetUid", peer}, {"messageId", id}});
}

void connect(Service& service, int sender, int peer) {
    require(service.execute(sender, "friend.request", target(peer)).at("status") == "outgoing");
    require(service.execute(peer, "friend.accept", target(sender)).at("status") == "friends");
}

void database_guards(const fs::path& file) {
    database_error([&] { Service service(file); });
    require(!fs::exists(file));
    database_error([] { Service service(":memory:"); });
    database_error([] { Service service("file:memory?mode=memory"); });
    { Repository db(file); }
    sql(file, "PRAGMA application_id=1234;");
    database_error([&] { Service service(file); });
    sql(file, "PRAGMA application_id=0x41535441; PRAGMA user_version=2;");
    database_error([&] { Service service(file); });
    sql(file, "PRAGMA user_version=1; ALTER TABLE players RENAME TO other;");
    database_error([&] { Service service(file); });
    sql(file, R"(
        CREATE TEMP TABLE untouched(n INTEGER CHECK(n=0));
        INSERT INTO untouched SELECT count(*) FROM sqlite_schema WHERE name GLOB 'social_*';
        ALTER TABLE other RENAME TO players;
    )");
    { Service service(file); }
    sql(file, "UPDATE social_meta SET version=2;");
    database_error([&] { Service service(file); });
    sql(file, "UPDATE social_meta SET version=1; DROP TABLE social_messages;");
    database_error([&] { Service service(file); });
}

void permissions(Service& s, Repository& db) {
    const Json empty{{"friends", Json::array()}, {"incoming", Json::array()}, {"outgoing", Json::array()},
                     {"blocked", Json::array()}, {"unread", 0}};
    require(s.view(1) == empty);
    rejects("ACCOUNT_UNAVAILABLE", [&] { s.view(9); });
    rejects("ACCOUNT_UNAVAILABLE", [&] { s.execute(9, "friend.request", target(1)); });
    rejects("ACCOUNT_UNAVAILABLE", [&] { s.execute(1, "friend.request", target(9)); });
    rejects("SELF_TARGET", [&] { s.execute(1, "friend.request", target(1)); });
    rejects("SELF_TARGET", [&] { s.execute(1, "friend.block", target(1)); });
    rejects("INVALID_NUMBER", [&] { s.execute(1, "friend.request", {{"targetUid", 2.0}}); });
    rejects("OUT_OF_RANGE", [&] { s.execute(1, "friend.request", {{"targetUid", 2147483648ULL}}); });
    rejects("INVALID_PARAMETERS", [&] { s.execute(1, "friend.request", Json::array()); });
    rejects("INVALID_PARAMETERS", [&] { s.execute(1, "friend.request", {{"targetUid", 2}, {"uid", 3}}); });
    rejects("INVALID_PARAMETERS", [&] { s.execute(1, "chat.send", target(2)); });
    rejects("INVALID_PARAMETERS", [&] { s.execute(1, "chat.read", target(2)); });
    rejects("UNKNOWN_ACTION", [&] { s.execute(1, "friend.grant", target(2)); });
    rejects("NOT_FRIENDS", [&] { send(s, 1, 2, "private"); });
    rejects("NOT_FRIENDS", [&] { s.execute(1, "chat.history", target(2)); });
    rejects("NOT_FRIENDS", [&] { read(s, 1, 2, 1); });
    db.set_disabled(2, true);
    rejects("ACCOUNT_UNAVAILABLE", [&] { s.view(2); });
    rejects("ACCOUNT_UNAVAILABLE", [&] { s.execute(2, "friend.request", target(1)); });
    rejects("ACCOUNT_UNAVAILABLE", [&] { s.execute(1, "friend.request", target(2)); });
    db.set_disabled(2, false);

    for (int i = 0; i < 2; ++i)
        require(s.execute(1, "friend.request", target(2)).at("status") == "outgoing");
    require(s.execute(2, "friend.request", target(1)).at("status") == "incoming");
    require(s.view(1).at("outgoing") == Json::array({{{"uid", 2}}}));
    require(s.view(2).at("incoming") == Json::array({{{"uid", 1}}}));
    rejects("NO_INCOMING_REQUEST", [&] { s.execute(1, "friend.accept", target(2)); });
    rejects("NO_INCOMING_REQUEST", [&] { s.execute(1, "friend.decline", target(2)); });
    rejects("NO_OUTGOING_REQUEST", [&] { s.execute(2, "friend.cancel", target(1)); });
    rejects("NO_INCOMING_REQUEST", [&] { s.execute(3, "friend.accept", target(1)); });
    rejects("NOT_FRIENDS", [&] { send(s, 2, 1, "pending"); });
    s.execute(2, "friend.decline", target(1));
    require(s.view(1) == empty && s.view(2) == empty);
    s.execute(2, "friend.request", target(1));
    s.execute(2, "friend.cancel", target(1));
    require(s.view(1) == empty && s.view(2) == empty);
    s.execute(2, "friend.request", target(1));
    s.execute(1, "friend.block", target(2));
    require(s.view(2) == empty && s.view(1).at("incoming").empty());
    rejects("ACCOUNT_UNAVAILABLE", [&] { s.execute(2, "friend.request", target(1)); });
    rejects("NOT_BLOCKED", [&] { s.execute(2, "friend.unblock", target(1)); });
    s.execute(1, "friend.unblock", target(2));
    connect(s, 2, 1);
    require(s.execute(1, "friend.accept", target(2)).at("status") == "friends");
    rejects("ALREADY_FRIENDS", [&] { s.execute(2, "friend.request", target(1)); });
    db.set_disabled(1, true);
    rejects("ACCOUNT_UNAVAILABLE", [&] { send(s, 2, 1, "not delivered"); });
    s.execute(2, "friend.remove", target(1));
    db.set_disabled(1, false);
    require(s.view(1) == empty && s.view(2) == empty);
}

void conversations(Service& s, Repository& db, const fs::path& file, const fs::path& copy) {
    connect(s, 1, 2);
    connect(s, 1, 3);
    rejects("EMPTY_TEXT", [&] { send(s, 1, 2, "   "); });
    rejects("INVALID_TEXT", [&] { send(s, 1, 2, "\xff"); });
    rejects("INVALID_TEXT", [&] { send(s, 1, 2, "one\ntwo"); });
    rejects("TEXT_TOO_LONG", [&] { send(s, 1, 2, std::string(257, 'x')); });
    rejects("INVALID_PARAMETERS", [&] {
        s.execute(1, "chat.send", {{"targetUid", 2}, {"text", "x"}, {"senderUid", 3}});
    });
    rejects("OUT_OF_RANGE", [&] { s.execute(1, "chat.history", {{"targetUid", 2}, {"limit", 51}}); });
    rejects("INVALID_NUMBER", [&] { s.execute(1, "chat.history", {{"targetUid", 2}, {"beforeId", false}}); });

    const auto a = send(s, 1, 2, "你好 '🍀");
    require(a.size() == 5 && a.at("senderUid") == 1 && a.at("targetUid") == 2 && a.at("sentAt") > 0);
    require(a.at("text") == "你好 '🍀");
    const auto other = send(s, 3, 1, "unrelated");
    const auto b = send(s, 2, 1, "reply");
    const auto c = send(s, 1, 2, "second");
    const auto d = send(s, 1, 2, "third");
    require(s.view(1).at("unread") == 2 && s.view(2).at("unread") == 3);
    require(s.view(2).at("friends") == Json::array({{{"uid", 1}, {"readThrough", 0}, {"unread", 3}}}));
    const auto latest = s.execute(2, "chat.history", {{"targetUid", 1}, {"limit", 2}});
    require(latest.at("messages") == Json::array({c, d}) && latest.at("hasMore") == true);
    const auto older = s.execute(2, "chat.history", {{"targetUid", 1}, {"beforeId", c.at("id")}, {"limit", 2}});
    require(older.at("messages") == Json::array({a, b}) && older.at("hasMore") == false);
    require(older.at("unread") == 3 && older.at("readThrough") == 0);
    rejects("NOT_FRIENDS", [&] { s.execute(3, "chat.history", target(2)); });
    rejects("MESSAGE_NOT_FOUND", [&] { read(s, 1, 2, other.at("id")); });
    rejects("MESSAGE_NOT_FOUND", [&] { read(s, 2, 1, INT64_MAX); });
    require(read(s, 2, 1, c.at("id")).at("unread") == 1);
    require(read(s, 2, 1, a.at("id")).at("readThrough") == c.at("id"));
    require(s.view(1).at("unread") == 2 && s.view(2).at("unread") == 1);

    // A failed cascade must roll back the new block too.
    sql(file, R"(
        CREATE TRIGGER fail_delete BEFORE DELETE ON social_messages
        BEGIN SELECT RAISE(ABORT,'private database detail'); END;
    )");
    database_error([&] { s.execute(1, "friend.block", target(2)); });
    sql(file, "DROP TRIGGER fail_delete;");
    require(s.view(1).at("blocked").empty());
    require(s.execute(2, "chat.history", target(1)).at("messages").size() == 4);
    s.execute(2, "friend.block", target(3));
    db.backup(copy);
    s.execute(1, "friend.block", target(2));
    s.execute(2, "friend.block", target(1));
    s.execute(1, "friend.unblock", target(2));
    rejects("ACCOUNT_UNAVAILABLE", [&] { s.execute(1, "friend.request", target(2)); });
    rejects("ACCOUNT_UNAVAILABLE", [&] { s.execute(2, "chat.history", target(1)); });
    rejects("ACCOUNT_UNAVAILABLE", [&] { send(s, 1, 2, "blocked"); });
    s.execute(2, "friend.unblock", target(1));
    connect(s, 2, 1);
    require(s.execute(1, "chat.history", target(2)).at("messages").empty());
    send(s, 1, 2, "remove");
    s.execute(1, "friend.remove", target(2));
    connect(s, 1, 2);
    require(s.execute(2, "chat.history", target(1)).at("messages").empty());

    Repository restored(copy);
    Service snapshot(copy);
    require(restored.healthy() && db.healthy());
    require(snapshot.view(2).at("blocked") == Json::array({{{"uid", 3}}}));
    auto result = snapshot.execute(2, "chat.history", target(1));
    require(result.at("messages") == Json::array({a, b, c, d}));
    require(result.at("readThrough") == c.at("id") && result.at("unread") == 1);
}

void retention(Service& s) {
    auto first = send(s, 1, 2, "expired");
    for (int i = 0; i < 200; ++i) send(s, 1, 2, std::to_string(i));
    require(s.view(2).at("unread") == 200);
    rejects("MESSAGE_NOT_FOUND", [&] { read(s, 2, 1, first.at("id")); });
    require(s.execute(2, "chat.history", target(1)).at("messages").size() == 20);
    Json args{{"targetUid", 1}, {"limit", 50}};
    for (int i = 3; i >= 0; --i) {
        auto page = s.execute(2, "chat.history", args);
        require(page.at("hasMore") == (i > 0));
        auto& messages = page.at("messages");
        require(messages.size() == 50);
        for (int j = 0; j < 50; ++j) require(messages.at(j).at("text") == std::to_string(i * 50 + j));
        args["beforeId"] = messages.at(0).at("id");
    }
}

void concurrent(Service& s, const fs::path& file) {
    Service other(file);
    std::barrier start(2);
    auto sender = [&](Service& service, int uid, int peer) {
        start.arrive_and_wait();
        for (int i = 0; i < 10; ++i) send(service, uid, peer, "concurrent");
    };
    auto worker = std::async(std::launch::async, sender, std::ref(s), 2, 1);
    sender(other, 1, 2);
    worker.get();
    require(s.view(2).at("unread") == 190);
    require(other.execute(1, "chat.history", target(2)).at("unread") == 10);

    auto race = std::async(std::launch::async, [&] {
        start.arrive_and_wait();
        try {
            send(s, 2, 1, "race");
        } catch (const Error& error) {
            require(std::string_view(error.what()) == "ACCOUNT_UNAVAILABLE");
        }
    });
    start.arrive_and_wait();
    other.execute(1, "friend.block", target(2));
    race.get();
    rejects("ACCOUNT_UNAVAILABLE", [&] { send(s, 2, 1, "after block"); });
    other.execute(1, "friend.unblock", target(2));
    connect(s, 1, 2);
    require(other.execute(2, "chat.history", target(1)).at("messages").empty());
}

void quotas(const fs::path& file) {
    Repository db(file);
    // Insert synthetic accounts in the disposable database to avoid deriving
    // keys for a hundred users that never authenticate in this test.
    sql(file, R"(
        WITH RECURSIVE ids(uid) AS (VALUES(1) UNION ALL SELECT uid+1 FROM ids WHERE uid<102)
        INSERT INTO accounts(uid,username,salt,password_hash)
        SELECT uid,'user'||uid,randomblob(16),randomblob(32) FROM ids
    )");
    Service first(file), second(file);
    for (int uid = 2; uid <= 51; ++uid) first.execute(uid, "friend.request", target(1));
    for (int uid = 52; uid <= 101; ++uid) second.execute(1, "friend.request", target(uid));
    rejects("REQUEST_LIMIT", [&] { first.execute(1, "friend.request", target(102)); });
    rejects("REQUEST_LIMIT", [&] { second.execute(102, "friend.request", target(1)); });
    for (int uid = 2; uid <= 51; ++uid) first.execute(1, "friend.accept", target(uid));
    for (int uid = 52; uid <= 60; ++uid) second.execute(uid, "friend.accept", target(1));
    std::barrier gate(2);
    auto accept = [&](Service& s, int uid) {
        gate.arrive_and_wait();
        try {
            s.execute(uid, "friend.accept", target(1));
            return true;
        } catch (const Error& error) {
            require(std::string_view(error.what()) == "FRIEND_LIMIT");
            return false;
        }
    };
    auto one = std::async(std::launch::async, accept, std::ref(first), 61);
    auto two = accept(second, 62);
    require(one.get() != two);
    require(first.view(1).at("friends").size() == 60 && second.view(1).at("outgoing").size() == 40);
    rejects("FRIEND_LIMIT", [&] { second.execute(102, "friend.request", target(1)); });
    for (int uid = 2; uid <= 101; ++uid) first.execute(1, "friend.block", target(uid));
    second.execute(1, "friend.block", target(2));
    rejects("BLOCK_LIMIT", [&] { second.execute(1, "friend.block", target(102)); });
    auto view = first.view(1);
    require(view.at("blocked").size() == 100 && view.at("friends").empty() && view.at("outgoing").empty());
    require(db.healthy());
}
} // namespace

int main() {
    Temporary tmp;
    database_guards(tmp.root / "guards.db");
    quotas(tmp.root / "quota.db");
    const auto file = tmp.root / "social.db";
    Repository db(file);
    for (int uid = 1; uid <= 3; ++uid)
        db.create_account("private-name-" + std::to_string(uid), "test-only-password", uid);
    const Json state{{"profile", {{"nickname", "Public"}, {"signature", "private"}}}, {"mail", "private"}};
    db.save_player(1, 0, state);
    {
        Service s(file);
        permissions(s, db);
        conversations(s, db, file, tmp.root / "backup.db");
        retention(s);
    }
    Service reopened(file);
    require(reopened.view(2).at("unread") == 200);
    concurrent(reopened, file);
    require(db.healthy() && db.load_player(1)->state == state && !db.load_player(2));
}
