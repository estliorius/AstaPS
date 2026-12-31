#include "private_directory.hpp"
#include "io/xiaohua/storage/storage.hpp"

#include <sqlite3.h>

#include <barrier>
#include <fstream>
#include <future>
#include <iostream>
#include <limits>
#include <random>
#include <source_location>

namespace {
namespace fs = std::filesystem;
using namespace std::chrono_literals;
using namespace io::xiaohua::storage;
using Json = nlohmann::json;
constexpr auto password = "AstaPS test password";

void require(bool condition, std::source_location where = std::source_location::current()) {
    if (!condition) throw std::runtime_error("Storage test failed at line " + std::to_string(where.line()));
}

template<typename Error, typename F>
void expect(F&& action, std::source_location where = std::source_location::current()) {
    try {
        action();
    } catch (const Error&) {
        return;
    }
    throw std::runtime_error("Expected exception at line " + std::to_string(where.line()));
}

struct Temporary {
    fs::path root = fs::temp_directory_path() / ("astaps-storage-" + std::to_string(std::random_device{}()));
    Temporary() { require(io::xiaohua::test::create_private_directory(root)); }
    ~Temporary() {
        std::error_code ignored;
        fs::remove_all(root, ignored);
    }
};

// Simulate an external writer and inject failures in otherwise valid transactions.
void sql(const fs::path& path, const char* script) {
    sqlite3* db = nullptr;
    const auto name = path.u8string();
    const auto result = sqlite3_open_v2(reinterpret_cast<const char*>(name.c_str()), &db,
                                        SQLITE_OPEN_READWRITE, nullptr);
    std::unique_ptr<sqlite3, decltype(&sqlite3_close_v2)> close(db, sqlite3_close_v2);
    require(result == SQLITE_OK);
    if (sqlite3_exec(db, script, nullptr, nullptr, nullptr) != SQLITE_OK)
        throw std::runtime_error(sqlite3_errmsg(db));
}

void accounts(const fs::path& file) {
    {
        Repository db(file);
        require(db.healthy());
        require(!db.find_by_uid(1) && db.list_accounts().empty());
        for (auto name : {"", " ", "a.b", "a@b", "a\nb", "\xff"})
            expect<std::invalid_argument>([&] { db.create_account(name, password); });
        expect<std::invalid_argument>([&] { db.create_account(std::string(65, 'x'), password); });
        expect<std::invalid_argument>([&] { db.create_account("name", "short"); });
        expect<std::invalid_argument>([&] { db.create_account("name", "        "); });
        expect<std::invalid_argument>([&] { db.create_account("name", password, -1); });
        expect<std::invalid_argument>([&] { db.list_accounts(1001); });
        auto first = db.create_account("User", password);
        require(first.id == 10001 && first.uid == 1 && !first.disabled);
        expect<Conflict>([&] { db.create_account("User", password); });
        auto second = db.create_account("user", password);
        require(second.id == 10002 && second.uid == 2); // Duplicate insertion rolled back both counters.
        require(db.find_account("User").value().id == first.id && db.find_account("user").value().uid == second.uid);
        require(!db.find_account("USER"));
        require(db.create_account("名字", password, 4).uid == 4);
        require(db.create_account("O'Neil", password, 4).uid == 3);
        require(db.list_accounts(1, 2).at(0).username == "O'Neil");
        require(db.list_accounts(0).empty());
        require(db.list_accounts(2, 2).at(1).username == "名字");
        sql(file, R"(
            CREATE TEMP TABLE check_hashes(n INTEGER CHECK(n=4));
            INSERT INTO check_hashes SELECT count(DISTINCT salt) FROM accounts;
            INSERT INTO check_hashes SELECT count(DISTINCT password_hash) FROM accounts;
        )");
    }
    Repository db(file);
    require(db.create_account("skipped", password).uid == 5);
    db.create_account("reserved", password, 500);
    db.save_player(500, 0, Json::object());
    require(db.create_account("floor", password).uid == 501);
    expect<std::out_of_range>([&] { db.set_disabled(9999, true); });
}

void imported_uids(const fs::path& file) {
    Repository db(file);
    sql(file, R"(
        WITH RECURSIVE sequence(n) AS (VALUES(1) UNION ALL SELECT n+1 FROM sequence WHERE n<10055)
        INSERT INTO accounts(uid,username,salt,password_hash,disabled)
        SELECT n,'reserved-'||n,randomblob(16),randomblob(32),1 FROM sequence;
    )");
    require(db.create_account("after-reservations", password).uid == 10056);
    constexpr auto high = std::numeric_limits<std::int32_t>::max();
    require(db.create_account("end", password, high).uid == high);
    db.save_player(high, 0, Json::object());
    require(db.create_account("occupied", password, high).uid == 10057);
    sql(file, "UPDATE uid_counter SET value=2147483647 WHERE id=1");
    require(db.create_account("wrapped", password).uid == 10058);
    require(db.find_by_uid(10055)->disabled && db.find_by_uid(high)->username == "end");
    require(db.healthy());
}

void imported_credentials(const fs::path& root) {
    const auto file = root / "pending.db";
    const auto backup = root / "pending-copy.db";
    Repository db(file);
    expect<std::invalid_argument>([&] { db.import_account("bad.name", 7); });
    expect<std::invalid_argument>([&] { db.import_account("bad-uid", 0); });
    db.import_account("pending", 7);
    db.import_account("other", 8);
    expect<Conflict>([&] { db.import_account("pending", 9); });
    expect<Conflict>([&] { db.import_account("conflict", 8); });
    require(db.list_accounts().size() == 2 && !db.find_by_uid(9));
    require(db.find_by_uid(7)->disabled && db.password_reset_required(7));
    expect<PasswordResetRequired>([&] { db.set_disabled(7, false); });
    expect<std::runtime_error>([&] { sql(file, "UPDATE accounts SET disabled=0 WHERE uid=7"); });
    require(!db.login("pending", password));
    sql(file, R"(
        CREATE TEMP TABLE check_import(n INTEGER CHECK(n=2));
        INSERT INTO check_import SELECT count(DISTINCT salt) FROM accounts;
        INSERT INTO check_import SELECT count(DISTINCT password_hash) FROM accounts;
    )");
    db.backup(backup);
    Repository::restore(backup, root / "pending-restored.db");
    Repository restored(root / "pending-restored.db");
    require(restored.password_reset_required(7));
    expect<PasswordResetRequired>([&] { restored.set_disabled(7, false); });
    sql(file, "CREATE TRIGGER fail BEFORE UPDATE ON accounts BEGIN SELECT RAISE(ABORT,'test'); END");
    expect<std::runtime_error>([&] { db.reset_password(7, password); });
    sql(file, "DROP TRIGGER fail");
    require(db.password_reset_required(7));
    Repository peer(file);
    peer.reset_password(7, password);
    require(!db.password_reset_required(7) && db.find_by_uid(7)->disabled);
    db.set_disabled(7, false);
    require(peer.login("pending", password).has_value());
    require(db.password_reset_required(8) && restored.password_reset_required(7) && db.healthy());

    // Older v1 databases have no pending column. Opening and changing a
    // password must leave their layout intact.
    const auto old = root / "previous-schema.db";
    { Repository original(old); }
    sql(old, "ALTER TABLE accounts DROP COLUMN password_pending");
    Repository prior(old);
    prior.create_account("existing", password, 7);
    prior.set_disabled(7, true);
    require(!prior.password_reset_required(7));
    prior.reset_password(7, "new password");
    prior.set_disabled(7, false);
    require(prior.login("existing", "new password").has_value());
    expect<std::runtime_error>([&] { prior.import_account("unavailable", 8); });
    sql(old, R"(
        CREATE TEMP TABLE unchanged(n INTEGER CHECK(n=0));
        INSERT INTO unchanged SELECT count(*) FROM pragma_table_info('accounts') WHERE name='password_pending';
    )");
}

void capacity(const fs::path& file) {
    Repository first(file);
    Repository second(file);
    require(first.available() && second.available());
    first.create_account("a", password);
    first.create_account("b", password);
    std::barrier start(2);
    auto try_login = [&](Repository& store, const char* name) {
        start.arrive_and_wait();
        try {
            return store.login(name, password, 1h, 1);
        } catch (const CapacityReached&) {
            return std::optional<Session>{};
        }
    };
    auto a = std::async(std::launch::async, try_login, std::ref(first), "a");
    auto b = std::async(std::launch::async, try_login, std::ref(second), "b");
    auto user_a = a.get();
    auto user_b = b.get();
    require(user_a.has_value() != user_b.has_value());
    require(first.active_sessions() == 1);
    auto winner = user_a ? *user_a : *user_b;
    auto replacement = first.login(winner.account.username, password, 1h, 1);
    require(replacement && !second.validate(winner.token));
    require(second.revoke(replacement->token));
    require(first.login(user_a ? "b" : "a", password, 1h, 1).has_value());
    expect<CapacityReached>([&] { second.login("a", password, 1h, 0); });
}

void sessions(const fs::path& file) {
    Repository db(file);
    const auto user = db.create_account("login", password);
    require(!db.login("missing", password) && !db.login("login", "bad password"));
    require(!db.login("login", "") && !db.validate("") && !db.revoke(""));
    expect<std::invalid_argument>([&] { db.login("login", password, 0s); });
    expect<std::invalid_argument>([&] { db.login("login", password, 721h); });
    auto first = db.login("login", password);
    require(first && first->token.size() == 64 && first->account.uid == user.uid);
    require(db.active_sessions() == 1 && db.purge_expired() == 0);
    Repository second(file);
    require(second.validate(first->token).value().username == "login");
    require(!second.validate(first->token + "x") && !second.validate(std::string(64, '0')));
    auto current = second.login("login", password, 10min);
    require(current && current->token != first->token && !db.validate(first->token));
    {
        std::ifstream input(file, std::ios::binary);
        std::string data(std::istreambuf_iterator<char>{input}, {});
        require(!data.empty() && data.find(password) == std::string::npos);
        require(data.find(first->token) == std::string::npos && data.find(current->token) == std::string::npos);
    }
    sql(file, R"(
        CREATE TRIGGER fail BEFORE DELETE ON sessions BEGIN SELECT RAISE(ABORT,'injected failure'); END;
    )");
    expect<std::runtime_error>([&] { db.set_disabled(user.uid, true); });
    require(!second.find_by_uid(user.uid).value().disabled && second.validate(current->token));
    sql(file, "DROP TRIGGER fail");
    db.set_disabled(user.uid, true);
    require(second.find_by_uid(user.uid).value().disabled && !db.validate(current->token) && !db.login("login", password));
    db.set_disabled(user.uid, false);
    require(!db.validate(current->token));
    auto next = db.login("login", password).value();
    db.reset_password(user.uid, "replacement");
    require(!second.validate(next.token) && !db.login("login", password));
    next = db.login("login", "replacement").value();
    require(second.revoke(next.token) && !second.revoke(next.token) && !db.validate(next.token));
    next = second.login("login", "replacement").value();
    sql(file, "UPDATE sessions SET expires_at=strftime('%s','now')");
    require(db.active_sessions() == 0 && !db.validate(next.token));
    require(db.purge_expired() == 1 && db.purge_expired() == 0);
}

void players(const fs::path& file) {
    Repository db(file);
    Repository other(file);
    auto uid = db.create_account("player", password).uid;
    require(!db.load_player(uid));
    expect<std::out_of_range>([&] { db.save_player(999, 0, Json::object()); });
    expect<std::invalid_argument>([&] { db.save_player(uid, 0, nullptr); });
    expect<std::invalid_argument>([&] {
        db.save_player(uid, 0, {{"level", std::numeric_limits<double>::infinity()}});
    });
    expect<std::invalid_argument>([&] { db.save_player(uid, 0, {{"name", "\xff"}}); });
    expect<Conflict>([&] { db.save_player(uid, 1, Json::object()); });
    Json initial{{"nickname", "Traveler"}, {"level", 1}, {"items", {1, 2, 3}}};
    auto player = db.save_player(uid, 0, initial);
    require(player.version == 1 && other.load_player(uid).value().state == initial);
    expect<Conflict>([&] { db.save_player(uid, 0, Json::object()); });
    int calls = 0;
    player = db.update_player(uid, [&](Json& state) {
        if (++calls == 1) other.update_player(uid, [](Json& other_state) { other_state["level"] = 2; });
        state["level"] = state.at("level").get<int>() + 1;
    });
    require(calls == 2 && player.version == 3 && player.state.at("level") == 3);
    expect<Conflict>([&] { other.save_player(uid, 1, initial); });
    expect<std::logic_error>([&] {
        db.update_player(uid, [](Json& state) {
            state.clear();
            throw std::logic_error("abort");
        });
    });
    require(other.load_player(uid).value().state == player.state);
    auto another = db.create_account("new", password);
    auto created = db.update_player(another.uid, [](Json& state) {
        require(state == Json::object());
        state["nickname"] = "测试";
    });
    require(created.version == 1 && created.state.at("nickname") == "测试");
}

void concurrent(const fs::path& file) {
    Repository left(file);
    Repository right(file);
    std::barrier start(2);
    auto create = [&](Repository& db, const char* name) {
        start.arrive_and_wait();
        return db.create_account(name, password, 42);
    };
    auto pending = std::async(std::launch::async, create, std::ref(left), "one");
    auto b = create(right, "two");
    auto a = pending.get();
    require(a.uid != b.uid && (a.uid == 42 || b.uid == 42));

    auto increment = [&](Repository& db) {
        bool first = true;
        for (int i = 0; i < 12; ++i) {
            db.update_player(a.uid, [&](Json& state) {
                if (first) {
                    first = false;
                    start.arrive_and_wait();
                }
                state["count"] = state.value("count", 0) + 1;
            });
        }
    };
    auto worker = std::async(std::launch::async, increment, std::ref(left));
    increment(right);
    worker.get();
    auto saved = left.load_player(a.uid).value();
    require(saved.version == 24 && saved.state.at("count") == 24);
}

void ambiguous_record(const fs::path& root) {
    const auto live = root / "ambiguous.db";
    const auto snapshot = root / "ambiguous-backup.db";
    const auto destination = root / "must-not-exist.db";
    Repository db(live);
    auto uid = db.create_account("test-record", password).uid;
    Json deep = 5;
    for (int i = 0; i < 127; ++i) deep = Json::array({std::move(deep)});
    Json record = {{"details", std::move(deep)}};
    db.save_player(uid, 0, record);
    require(db.load_player(uid)->state == record && db.healthy());
    db.backup(snapshot);
    Repository::verify_backup(snapshot);
    // The escaped second key decodes to the first. Accepting either value would
    // hide damaged data on the next read-modify-write or restore.
    const auto duplicate = R"(UPDATE players SET state='{"inventory":{"5":1,"\u0035":3}}')";
    sql(live, duplicate);
    sql(snapshot, duplicate);
    require(!db.healthy());
    expect<std::runtime_error>([&] { db.load_player(uid); });
    expect<std::runtime_error>([&] { db.backup(destination); });
    expect<std::runtime_error>([&] { Repository::verify_backup(snapshot); });
    expect<std::runtime_error>([&] { Repository::restore(snapshot, destination); });
    require(!fs::exists(destination));
}

void wal_backup(const fs::path& root) {
    const auto file = root / "live.db";
    const auto snapshot = root / "single.db";
    const auto restored = root / "from-single.db";
    {
        Repository first(file);
        require(first.journal_mode() == "delete");
        first.set_journal_mode(Repository::Journal::wal);
        require(first.journal_mode() == "wal");
        const auto user = first.create_account("journal", "test-password");
        auto token = first.login("journal", "test-password")->token;
        Repository second(file, Repository::Open::existing);
        require(second.journal_mode() == "wal" && second.validate(token).has_value());
        second.save_player(user.uid, 0, {{"value", 7}});
        require(fs::file_size(root / "live.db-wal") > 0);
        first.backup(snapshot);
        second.save_player(user.uid, 1, {{"value", 8}});
        Repository::verify_backup(snapshot);
        require(!fs::exists(root / "single.db-wal") && !fs::exists(root / "single.db-shm"));
        Repository::restore(snapshot, restored);
        Repository recovered(restored);
        require(recovered.journal_mode() == "delete" && !recovered.validate(token));
        require(recovered.load_player(user.uid)->state.at("value") == 7);
        require(first.load_player(user.uid)->state.at("value") == 8);
    }
    Repository reopened(file);
    require(reopened.journal_mode() == "wal");
    reopened.set_journal_mode(Repository::Journal::rollback);
    require(reopened.journal_mode() == "delete" && reopened.healthy());
}

void maintenance(const fs::path& root) {
    const auto source = root / "data" / "server.db";
    const auto target = root / "backups" / "first.db";
    Repository db(source);
    auto account = db.create_account("backup", password);
    db.save_player(account.uid, 0, {{"level", 2}});
    const auto old_session = db.login("backup", password).value().token;
    db.backup(target);
    db.save_player(account.uid, 1, {{"level", 3}});
    expect<fs::filesystem_error>([&] { db.backup(target); });
    expect<fs::filesystem_error>([&] { db.backup(source); });
    Repository::verify_backup(target);
    const auto restored = root / "recovered.db";
    Repository::restore(target, restored);
    Repository recovered(restored);
    require(!recovered.validate(old_session) && recovered.active_sessions() == 0);
    require(recovered.load_player(account.uid)->state.at("level") == 2);
    require(recovered.login("backup", password).has_value());
    expect<std::runtime_error>([&]{ Repository::restore(target, source); });
    expect<std::runtime_error>([&]{ Repository::restore(root / "absent", root / "missing.db"); });
    require(!fs::exists(root / "missing.db") && !fs::exists(root / "absent"));
    std::ofstream(root / "pending.db-wal") << "sentinel";
    expect<std::runtime_error>([&]{ Repository::restore(target, root / "pending.db"); });
    require(!fs::exists(root / "pending.db"));
    Repository copy(target);
    require(copy.validate(old_session).has_value());
    require(copy.healthy() && copy.load_player(account.uid).value().state.at("level") == 2);
    require(db.healthy() && db.load_player(account.uid).value().state.at("level") == 3);
    require(std::distance(fs::directory_iterator(target.parent_path()), fs::directory_iterator{}) == 1);
#ifndef _WIN32
    require(fs::status(source).permissions() == (fs::perms::owner_read | fs::perms::owner_write));
    require(fs::status(target).permissions() == fs::status(source).permissions());
    fs::create_directory_symlink(source.parent_path(), root / "redirect");
    expect<std::runtime_error>([&] { Repository linked(root / "redirect" / "new.db"); });
    require(!fs::exists(source.parent_path() / "new.db"));
    fs::create_symlink(source, root / "link");
    expect<std::runtime_error>([&] { Repository linked(root / "link"); });
    fs::permissions(target, fs::perms::others_read, fs::perm_options::add);
    expect<std::runtime_error>([&] { Repository exposed(target); });
#endif
    sql(source, "PRAGMA user_version=99");
    require(!db.healthy());
    expect<std::runtime_error>([&] { Repository future(source); });
    sql(source, "PRAGMA user_version=0; PRAGMA application_id=0");
    expect<std::runtime_error>([&] { Repository unrelated(source); });
    expect<std::invalid_argument>([] { Repository empty(""); });
    expect<std::invalid_argument>([] { Repository uri("file:my.db?mode=memory"); });
    require(Repository(":memory:").healthy());
}
} // namespace

int main() {
    try {
        Temporary temp;
        accounts(temp.root / "accounts.db");
        imported_uids(temp.root / "imported.db");
        imported_credentials(Temporary{}.root);
        sessions(temp.root / "sessions.db");
        capacity(temp.root / "capacity.db");
        players(temp.root / "players.db");
        concurrent(temp.root / "concurrent.db");
        ambiguous_record(Temporary{}.root);
        wal_backup(Temporary{}.root);
        maintenance(Temporary{}.root);
        std::cout << "Storage tests passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
