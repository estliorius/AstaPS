#include "io/xiaohua/storage/storage.hpp"
#include <io/xiaohua/storage/location.hpp>
#include <io/xiaohua/support/json.hpp>
#include <thread>

#include <openssl/crypto.h>
#include <openssl/evp.h>
#include <openssl/rand.h>
#include <sqlite3.h>

#include <algorithm>
#include <array>
#include <cerrno>
#include <cmath>
#include <limits>
#include <mutex>
#include <system_error>

#include <fcntl.h>
#include <sys/stat.h>
#ifdef _WIN32
#include <io.h>
#include <share.h>
#else
#include <unistd.h>
#endif

namespace io::xiaohua::storage {
namespace {
namespace fs = std::filesystem;
using Json = nlohmann::json;
using Database = std::unique_ptr<sqlite3, decltype(&sqlite3_close_v2)>;

constexpr int application_id = 0x41535441; // ASTA
constexpr int schema_version = 1;
constexpr std::size_t max_player_bytes = 16 * 1024 * 1024;
constexpr int max_player_depth = 128;

void check(sqlite3* db, int result) {
    if (result != SQLITE_OK) {
        throw std::runtime_error(std::string("SQLite: ") + (db ? sqlite3_errmsg(db) : sqlite3_errstr(result)));
    }
}

void execute(sqlite3* db, const char* sql) {
    check(db, sqlite3_exec(db, sql, nullptr, nullptr, nullptr));
}

class Statement {
    sqlite3* db_;
    sqlite3_stmt* stmt_ = nullptr;

public:
    Statement(sqlite3* db, const char* sql) : db_(db) {
        check(db, sqlite3_prepare_v2(db_, sql, -1, &stmt_, nullptr));
    }
    ~Statement() { sqlite3_finalize(stmt_); }
    Statement(const Statement&) = delete;
    Statement& operator=(const Statement&) = delete;

    void bind(int index, std::int64_t value) { check(db_, sqlite3_bind_int64(stmt_, index, value)); }

    void bind(int index, std::string_view value) {
        check(db_, sqlite3_bind_text64(stmt_, index, value.data(), value.size(), SQLITE_TRANSIENT, SQLITE_UTF8));
    }

    template<std::size_t N>
    void bind(int index, const std::array<unsigned char, N>& bytes) {
        check(db_, sqlite3_bind_blob(stmt_, index, bytes.data(), static_cast<int>(N), SQLITE_TRANSIENT));
    }

    bool row() {
        int rc = sqlite3_step(stmt_);
        if (rc == SQLITE_ROW) return true;
        if (rc == SQLITE_DONE) return false;
        check(db_, rc);
        return false;
    }

    void run() {
        if (row()) throw std::runtime_error("Unexpected SQLite result row");
    }

    std::int64_t integer(int index) const { return sqlite3_column_int64(stmt_, index); }

    std::string text(int index, std::size_t limit = std::string::npos) const {
        const auto* data = reinterpret_cast<const char*>(sqlite3_column_text(stmt_, index));
        if (!data) throw std::runtime_error("Missing SQLite text value");
        const auto size = static_cast<std::size_t>(sqlite3_column_bytes(stmt_, index));
        if (size > limit) throw std::runtime_error("Oversized SQLite text value");
        return {data, size};
    }

    template<std::size_t N>
    void read(int index, std::array<unsigned char, N>& bytes) const {
        const auto* data = static_cast<const unsigned char*>(sqlite3_column_blob(stmt_, index));
        if (!data || sqlite3_column_bytes(stmt_, index) != static_cast<int>(N)) {
            throw std::runtime_error("Invalid credential record");
        }
        std::copy_n(data, N, bytes.data());
    }

    Account account() const {
        return {integer(0), static_cast<std::int32_t>(integer(1)), text(2), integer(3) != 0};
    }
};

std::int64_t scalar(sqlite3* db, const char* sql) {
    Statement query(db, sql);
    if (!query.row()) throw std::runtime_error("Missing SQLite result row");
    return query.integer(0);
}

class Transaction {
    sqlite3* db_;

public:
    explicit Transaction(sqlite3* db) : db_(db) { execute(db_, "BEGIN IMMEDIATE"); }
    Transaction(const Transaction&) = delete;
    Transaction& operator=(const Transaction&) = delete;
    ~Transaction() {
        if (db_) sqlite3_exec(db_, "ROLLBACK", nullptr, nullptr, nullptr);
    }
    void commit() {
        execute(db_, "COMMIT");
        db_ = nullptr;
    }
};

void validate_path(const fs::path& file) {
    if (file.empty() || file.native().find(fs::path::value_type{}) != fs::path::string_type::npos ||
        file.u8string().starts_with(u8"file:") || file == ":memory:" || file.filename().empty()) {
        throw std::invalid_argument("Invalid database file path");
    }
    // SQLite's NOFOLLOW flag protects open. Also guard the earlier mkdir and exclusive create.
    fs::path prefix;
    for (const auto& component : file.parent_path()) {
        prefix /= component;
        if (fs::is_symlink(prefix)) throw std::runtime_error("Database directory cannot be a symlink");
    }
}

// Create before sqlite3_open so even a permissive process umask cannot expose credentials.
// Never open and close a second file descriptor to an existing database on POSIX:
// closing it can release SQLite's process-wide advisory locks.
bool prepare_file(const fs::path& file, bool exclusive, bool create = true) {
    validate_path(file);
    const auto parent = file.has_parent_path() ? file.parent_path() : fs::path(".");
    if (create && fs::create_directories(parent)) {
#ifndef _WIN32
        fs::permissions(parent, fs::perms::owner_all, fs::perm_options::replace | fs::perm_options::nofollow);
#endif
    }
    if (!private_location(file)) throw std::runtime_error("Unsafe database location");
#ifdef _WIN32
    // New files inherit the containing directory's ACL.
    if (create) {
        int fd = -1;
        const auto result = _wsopen_s(&fd, file.c_str(), _O_RDWR | _O_CREAT | _O_EXCL | _O_BINARY | _O_NOINHERIT,
                                      _SH_DENYNO, _S_IREAD | _S_IWRITE);
        if (result == 0) {
            _close(fd);
            return true;
        }
        if (result != EEXIST || exclusive) throw std::system_error(result, std::generic_category(), "Create database");
    }
#else
    struct stat directory {};
    if (::stat(parent.c_str(), &directory) != 0)
        throw std::system_error(errno, std::generic_category(), "Inspect database directory");
    if ((directory.st_mode & 0022) && !(directory.st_mode & S_ISVTX))
        throw std::runtime_error("Database directory must not be writable by other users");
    if (create) {
        int fd = ::open(file.c_str(), O_RDWR | O_CREAT | O_EXCL | O_CLOEXEC | O_NOFOLLOW, 0600);
        if (fd >= 0) {
            ::close(fd);
            return true;
        }
    }
    if (create && (errno != EEXIST || exclusive)) {
        throw std::system_error(errno, std::generic_category(), "Create database");
    }
#endif
#ifdef _WIN32
    if (!fs::is_regular_file(fs::symlink_status(file))) throw std::runtime_error("Expected a regular database file");
#else
    struct stat info {};
    if (::lstat(file.c_str(), &info) != 0) throw std::system_error(errno, std::generic_category(), "Inspect database");
    if (!S_ISREG(info.st_mode) || info.st_uid != ::geteuid() || info.st_nlink != 1 || (info.st_mode & 0077)) {
        throw std::runtime_error("Database must be a private regular file owned by the server (mode 0600)");
    }
#endif
    return false;
}

Database open_database(const fs::path& path) {
    int flags = SQLITE_OPEN_READWRITE | SQLITE_OPEN_NOFOLLOW;
    if (path == ":memory:") flags |= SQLITE_OPEN_CREATE;
    const auto name = path.u8string();
    sqlite3* raw = nullptr;
    int rc = sqlite3_open_v2(reinterpret_cast<const char*>(name.c_str()), &raw, flags, nullptr);
    Database db(raw, sqlite3_close_v2);
    check(raw, rc);
    if (sqlite3_db_readonly(raw, "main") != 0) throw std::runtime_error("Server database is read-only");
    check(raw, sqlite3_busy_timeout(raw, 5000));
    check(raw, sqlite3_db_config(raw, SQLITE_DBCONFIG_DEFENSIVE, 1, nullptr));
    execute(raw, "PRAGMA trusted_schema=OFF; PRAGMA foreign_keys=ON; PRAGMA synchronous=FULL;");
    if (scalar(raw, "PRAGMA foreign_keys") != 1) throw std::runtime_error("SQLite foreign keys unavailable");
    return db;
}

bool valid_schema(sqlite3* db) {
    if (scalar(db, "PRAGMA application_id") != application_id || scalar(db, "PRAGMA user_version") != schema_version)
        return false;
    // Preparing the query also verifies required tables and columns, even in an empty database.
    Statement columns(db, R"(
        SELECT a.id, a.username, a.uid, a.disabled, a.salt, a.password_hash, s.digest,
               s.expires_at, p.version, p.state
          FROM accounts a LEFT JOIN sessions s USING(uid) LEFT JOIN players p USING(uid) LIMIT 0
    )");
    return scalar(db, "SELECT count(*) FROM uid_counter WHERE id=1 AND value>=0") == 1;
}

void migrate(sqlite3* db, bool fresh) {
    // An existing empty file may be a truncated database. Only a file created
    // exclusively by this open may receive a new schema.
    if (!fresh) {
        if (!valid_schema(db)) throw std::runtime_error("Not an initialized AstaPS database");
        return;
    }
    Transaction tx(db);
    if (scalar(db, "PRAGMA user_version") == 0 && scalar(db, "PRAGMA application_id") == 0 &&
        scalar(db, "SELECT count(*) FROM sqlite_schema") == 0) {
        execute(db, R"(
            CREATE TABLE accounts(
                id INTEGER PRIMARY KEY AUTOINCREMENT,
                uid INTEGER NOT NULL UNIQUE CHECK(uid BETWEEN 1 AND 2147483647),
                username TEXT NOT NULL UNIQUE COLLATE BINARY,
                disabled INTEGER NOT NULL DEFAULT 0 CHECK(disabled IN (0,1)),
                salt BLOB NOT NULL CHECK(length(salt)=16),
                password_hash BLOB NOT NULL CHECK(length(password_hash)=32),
                password_pending INTEGER NOT NULL DEFAULT 0
                    CHECK(password_pending IN (0,1) AND (password_pending=0 OR disabled=1))
            ) STRICT;
            INSERT INTO sqlite_sequence(name,seq) VALUES ('accounts',10000);
            CREATE TABLE uid_counter(
                id INTEGER PRIMARY KEY CHECK(id=1),
                value INTEGER NOT NULL CHECK(value BETWEEN 0 AND 2147483647)
            ) STRICT;
            INSERT INTO uid_counter VALUES(1,0);
            CREATE TABLE sessions(
                uid INTEGER PRIMARY KEY REFERENCES accounts(uid) ON DELETE CASCADE,
                digest BLOB NOT NULL UNIQUE CHECK(length(digest)=32),
                expires_at INTEGER NOT NULL
            ) STRICT;
            CREATE INDEX session_expiry ON sessions(expires_at);
            CREATE TABLE players(
                uid INTEGER PRIMARY KEY REFERENCES accounts(uid) ON DELETE RESTRICT,
                version INTEGER NOT NULL CHECK(version>0),
                state TEXT NOT NULL
            ) STRICT;
            PRAGMA application_id=0x41535441;
            PRAGMA user_version=1;
        )");
    }
    if (!valid_schema(db)) throw std::runtime_error("Unrecognized or unsupported AstaPS database schema");
    tx.commit();
}

Json parse_player(std::string_view data) {
    try {
        return support::document(data, max_player_bytes, max_player_depth);
    } catch (const Json::exception&) {
        throw std::runtime_error("Invalid player record");
    } catch (const std::invalid_argument&) {
        throw std::runtime_error("Invalid player record");
    }
}

bool check_integrity(sqlite3* db) {
    if (!valid_schema(db)) return false;
    if (scalar(db, "SELECT count(*) FROM sqlite_schema WHERE type='trigger'") != 0) return false;
    if (scalar(db, "SELECT count(*) FROM sqlite_schema WHERE name GLOB 'social_*'") != 0) {
        if (scalar(db, "SELECT version FROM social_meta WHERE id=1") != 1) return false;
        Statement extensions(db, R"(
            SELECT c.uid,c.peer,c.requester,c.cursor,b.owner,b.peer,m.id,m.sender,m.body,m.sent_at
            FROM social_contacts c LEFT JOIN social_blocks b ON b.owner=c.uid
            LEFT JOIN social_messages m USING(lo,hi) LIMIT 0
        )");
    }
    Statement records(db, "SELECT state FROM players");
    while (records.row()) (void)parse_player(records.text(0, max_player_bytes));
    Statement check_rows(db, "PRAGMA quick_check(1)");
    Statement foreign_keys(db, "PRAGMA foreign_key_check");
    return check_rows.row() && check_rows.text(0) == "ok" && !foreign_keys.row();
}

std::optional<Account> by_uid(sqlite3* db, std::int32_t uid) {
    Statement query(db, "SELECT id,uid,username,disabled FROM accounts WHERE uid=?");
    query.bind(1, uid);
    if (query.row()) return query.account();
    return std::nullopt;
}

// Walk the unique UID index only until the first free number. A migrated
// installation can have a long run of reservations with no player rows yet.
std::int64_t free_uid(sqlite3* db, std::int64_t first, std::int64_t last) {
    if (first > last) return 0;
    Statement occupied(db, "SELECT uid FROM accounts WHERE uid BETWEEN ? AND ? ORDER BY uid");
    occupied.bind(1, first);
    occupied.bind(2, last);
    while (occupied.row() && occupied.integer(0) == first) ++first;
    return first <= last ? first : 0;
}

// Caller holds a write transaction. As in PlayerUidReservation, a requested UID
// does not advance the counter until there is a saved player at that UID.
std::int32_t reserve_uid(sqlite3* db, std::int32_t requested) {
    if (requested > 0 && !by_uid(db, requested)) return requested;
    constexpr auto limit = std::numeric_limits<std::int32_t>::max();
    const auto counter = scalar(db, "SELECT value FROM uid_counter WHERE id=1");
    const auto saved = scalar(db, "SELECT coalesce(max(uid),0) FROM players");
    if (counter < 0 || saved < 0 || counter > limit || saved > limit)
        throw std::runtime_error("Invalid player UID range");
    const auto floor = std::max(counter, saved);
    auto candidate = free_uid(db, floor + 1, limit);
    // At the signed 32-bit limit reuse holes, continuing from the last allocated
    // UID. An imported high UID must not prevent registration for everyone.
    if (!candidate) candidate = free_uid(db, counter + 1, floor);
    if (!candidate) candidate = free_uid(db, 1, counter);
    if (!candidate) throw std::runtime_error("No free player UID");
    Statement advance(db, "UPDATE uid_counter SET value=? WHERE id=1");
    advance.bind(1, candidate);
    advance.run();
    return static_cast<std::int32_t>(candidate);
}

std::int64_t now() {
    using namespace std::chrono;
    return duration_cast<seconds>(system_clock::now().time_since_epoch()).count();
}

using Salt = std::array<unsigned char, 16>;
using Digest = std::array<unsigned char, 32>;

template<typename Bytes>
Bytes random_bytes() {
    Bytes result;
    if (RAND_bytes(result.data(), static_cast<int>(result.size())) != 1)
        throw std::runtime_error("Secure random generator failed");
    return result;
}

std::string new_token() {
    constexpr std::string_view digits = "0123456789abcdef";
    std::string result;
    result.reserve(64);
    for (auto byte : random_bytes<Digest>()) {
        result += digits[byte >> 4];
        result += digits[byte & 15];
    }
    return result;
}

Digest token_digest(std::string_view token) {
    Digest digest;
    if (EVP_Digest(token.data(), token.size(), digest.data(), nullptr, EVP_sha256(), nullptr) != 1)
        throw std::runtime_error("Token hashing failed");
    return digest;
}

// Schema v1 uses PBKDF2-HMAC-SHA256 with an independent random salt per password.
Digest derive_key(std::string_view password, const Salt& salt) {
    Digest key;
    if (PKCS5_PBKDF2_HMAC(password.data(), static_cast<int>(password.size()), salt.data(),
                          static_cast<int>(salt.size()), 600000, EVP_sha256(),
                          static_cast<int>(key.size()), key.data()) != 1)
        throw std::runtime_error("Password hashing failed");
    return key;
}

bool valid_password(std::string_view value) {
    return value.size() >= 8 && value.size() <= 1024 && value.find('\0') == std::string_view::npos &&
           value.find_first_not_of(" \t\n\r\f\v") != std::string_view::npos;
}

bool valid_username(std::string_view value) {
    if (value.empty() || value.size() > 64 || value.find_first_of("@.") != std::string_view::npos ||
        std::any_of(value.begin(), value.end(), [](unsigned char c) { return c < 32 || c == 127; })) return false;
    try {
        // Validate UTF-8 before persisting account names that will be returned over JSON.
        (void)Json(value).dump();
    } catch (const Json::type_error&) {
        return false;
    }
    return value.find_first_not_of(' ') != std::string_view::npos;
}

void invalidate(sqlite3* db, std::int32_t uid) {
    Statement remove(db, "DELETE FROM sessions WHERE uid=?");
    remove.bind(1, uid);
    remove.run();
}

bool password_pending(sqlite3* db, std::int32_t uid) {
    Statement query(db, "SELECT password_pending FROM accounts WHERE uid=?");
    query.bind(1, uid);
    if (!query.row()) throw std::out_of_range("Unknown account UID");
    return query.integer(0) != 0;
}
} // namespace

struct Repository::Impl {
    Database handle{nullptr, sqlite3_close_v2};
    std::mutex mutex;
    bool has_pending_flag = false;

    Impl(const fs::path& path, Open mode) {
        if (path == ":memory:" && mode == Open::existing) throw std::invalid_argument("Missing database");
        const bool fresh = path == ":memory:" || prepare_file(path, false, mode == Open::create_if_missing);
        handle = open_database(path);
        // Peer nodes can open the exclusively created file just before its first
        // transaction commits. Wait only on the uninitialized header; never write it.
        if (!fresh && mode == Open::create_if_missing) {
            for (int attempt = 0; attempt < 40 && scalar(handle.get(), "PRAGMA application_id") == 0; ++attempt) {
                std::this_thread::sleep_for(std::chrono::milliseconds(10));
            }
        }
        migrate(handle.get(), fresh);
        // Earlier v1 files have normal password verifiers on every account.
        // Keep opening them read/write without altering the operator's schema.
        has_pending_flag = scalar(handle.get(),
            "SELECT count(*) FROM pragma_table_info('accounts') WHERE name='password_pending'") == 1;
    }
};

Repository::Repository(const fs::path& path) : Repository(path, Open::create_if_missing) {}
Repository::Repository(const fs::path& path, Open mode) : impl_(std::make_unique<Impl>(path, mode)) {}
Repository::~Repository() = default;

Account Repository::create_account(std::string_view username, std::string_view password, std::int32_t requested_uid) {
    if (!valid_username(username))
        throw std::invalid_argument("Expected a nonblank UTF-8 name without '@' or '.' (1-64 bytes)");
    if (!valid_password(password)) throw std::invalid_argument("Expected a nonblank password (8-1024 bytes)");
    if (requested_uid < 0) throw std::invalid_argument("Requested UID cannot be negative");
    const auto salt = random_bytes<Salt>();
    const auto key = derive_key(password, salt);

    std::lock_guard lock(impl_->mutex);
    auto* db = impl_->handle.get();
    Transaction tx(db);
    Account result{0, reserve_uid(db, requested_uid), std::string(username), false};
    Statement insert(db, R"(
        INSERT INTO accounts(uid,username,salt,password_hash) VALUES(?,?,?,?)
        ON CONFLICT(username) DO NOTHING
    )");
    insert.bind(1, result.uid);
    insert.bind(2, username);
    insert.bind(3, salt);
    insert.bind(4, key);
    insert.run();
    if (!sqlite3_changes(db)) throw Conflict("Username already exists");
    result.id = sqlite3_last_insert_rowid(db);
    tx.commit();
    return result;
}

void Repository::import_account(std::string_view username, std::int32_t uid) {
    if (uid <= 0 || !valid_username(username)) throw std::invalid_argument("Invalid imported account");
    if (!impl_->has_pending_flag) throw std::runtime_error("Import requires a fresh database");
    std::lock_guard lock(impl_->mutex);
    auto* db = impl_->handle.get();
    // No secret is created during import. Each fixed-width legacy slot gets
    // independent random filler. The SQL constraint prevents activation until
    // a real salted verifier replaces both slots in the reset transaction.
    Statement insert(db, R"(
        INSERT INTO accounts(uid,username,disabled,salt,password_hash,password_pending)
        VALUES(?,?,1,?,?,1) ON CONFLICT DO NOTHING
    )");
    insert.bind(1, uid);
    insert.bind(2, username);
    insert.bind(3, random_bytes<Salt>());
    insert.bind(4, random_bytes<Digest>());
    insert.run();
    if (!sqlite3_changes(db)) throw Conflict("Username or UID already exists");
}

bool Repository::password_reset_required(std::int32_t uid) const {
    std::lock_guard lock(impl_->mutex);
    return impl_->has_pending_flag && password_pending(impl_->handle.get(), uid);
}

std::optional<Account> Repository::find_account(std::string_view username) const {
    if (!valid_username(username)) return std::nullopt;
    std::lock_guard lock(impl_->mutex);
    Statement query(impl_->handle.get(), "SELECT id,uid,username,disabled FROM accounts WHERE username=?");
    query.bind(1, username);
    if (query.row()) return query.account();
    return std::nullopt;
}

std::optional<Account> Repository::find_by_uid(std::int32_t uid) const {
    std::lock_guard lock(impl_->mutex);
    return by_uid(impl_->handle.get(), uid);
}

std::vector<Account> Repository::list_accounts(std::size_t limit, std::int32_t after_uid) const {
    if (limit > 1000 || after_uid < 0) throw std::invalid_argument("Invalid account page (limit 1000)");
    std::lock_guard lock(impl_->mutex);
    Statement query(impl_->handle.get(),
                    "SELECT id,uid,username,disabled FROM accounts WHERE uid>? ORDER BY uid LIMIT ?");
    query.bind(1, after_uid);
    query.bind(2, static_cast<std::int64_t>(limit));
    std::vector<Account> result;
    while (query.row()) result.push_back(query.account());
    return result;
}

void Repository::set_disabled(std::int32_t uid, bool disabled) {
    std::lock_guard lock(impl_->mutex);
    auto* db = impl_->handle.get();
    Transaction tx(db);
    if (!disabled && impl_->has_pending_flag && password_pending(db, uid)) throw PasswordResetRequired{};
    Statement change(db, "UPDATE accounts SET disabled=? WHERE uid=?");
    change.bind(1, disabled);
    change.bind(2, uid);
    change.run();
    if (!sqlite3_changes(db)) throw std::out_of_range("Unknown account UID");
    if (disabled) invalidate(db, uid);
    tx.commit();
}

void Repository::reset_password(std::int32_t uid, std::string_view password) {
    if (!valid_password(password)) throw std::invalid_argument("Expected a nonblank password (8-1024 bytes)");
    const auto salt = random_bytes<Salt>();
    const auto key = derive_key(password, salt);
    std::lock_guard lock(impl_->mutex);
    auto* db = impl_->handle.get();
    Transaction tx(db);
    Statement change(db, impl_->has_pending_flag
        ? "UPDATE accounts SET salt=?,password_hash=?,password_pending=0 WHERE uid=?"
        : "UPDATE accounts SET salt=?,password_hash=? WHERE uid=?");
    change.bind(1, salt);
    change.bind(2, key);
    change.bind(3, uid);
    change.run();
    if (!sqlite3_changes(db)) throw std::out_of_range("Unknown account UID");
    invalidate(db, uid);
    tx.commit();
}

std::optional<Session> Repository::login(std::string_view username, std::string_view password,
                                         std::chrono::seconds ttl, int max_sessions) {
    if (ttl.count() <= 0 || ttl > std::chrono::hours(24 * 30)) throw std::invalid_argument("Invalid session lifetime");
    if (!valid_username(username) || !valid_password(password)) return std::nullopt;
    auto* db = impl_->handle.get();
    std::optional<Account> account;
    Salt salt{};
    Digest expected{};
    {
        std::lock_guard lock(impl_->mutex);
        Statement query(db, "SELECT id,uid,username,disabled,salt,password_hash FROM accounts WHERE username=?");
        query.bind(1, username);
        if (query.row()) {
            account = query.account();
            query.read(4, salt);
            query.read(5, expected);
        }
    }
    // Do the same KDF work for unknown accounts, outside both the mutex and the write transaction.
    const auto key = derive_key(password, salt);
    if (CRYPTO_memcmp(expected.data(), key.data(), key.size()) || !account || account->disabled) return std::nullopt;

    std::lock_guard lock(impl_->mutex);
    Transaction tx(db);
    const auto issued_at = now();
    if (max_sessions >= 0) {
        // Count and issue inside one write transaction, including across processes.
        // An existing user's re-login replaces their slot instead of consuming two.
        Statement used(db, "SELECT count(*) FROM sessions WHERE expires_at>? AND uid<>?");
        used.bind(1, issued_at);
        used.bind(2, account->uid);
        if (!used.row() || used.integer(0) >= max_sessions) throw CapacityReached("Session capacity reached");
    }
    Session session{*account, new_token(), issued_at + ttl.count()};
    // A password reset or disable may have committed while deriving the key.
    Statement issue(db, R"(
        INSERT INTO sessions(uid,digest,expires_at)
        SELECT uid,?,? FROM accounts WHERE uid=? AND disabled=0 AND salt=? AND password_hash=?
        ON CONFLICT(uid) DO UPDATE SET digest=excluded.digest, expires_at=excluded.expires_at
    )");
    issue.bind(1, token_digest(session.token));
    issue.bind(2, session.expires_at);
    issue.bind(3, account->uid);
    issue.bind(4, salt);
    issue.bind(5, key);
    issue.run();
    if (!sqlite3_changes(db)) return std::nullopt;
    tx.commit();
    return session;
}

std::optional<Account> Repository::validate(std::string_view token) const {
    if (token.size() != 64) return std::nullopt;
    const auto digest = token_digest(token);
    std::lock_guard lock(impl_->mutex);
    Statement query(impl_->handle.get(), R"(
        SELECT id,uid,username,disabled,expires_at FROM accounts JOIN sessions USING(uid)
        WHERE digest=? AND disabled=0
    )");
    query.bind(1, digest);
    if (query.row() && query.integer(4) > now()) return query.account();
    return std::nullopt;
}

bool Repository::revoke(std::string_view token) {
    if (token.size() != 64) return false;
    std::lock_guard lock(impl_->mutex);
    auto* db = impl_->handle.get();
    Statement remove(db, "DELETE FROM sessions WHERE digest=?");
    remove.bind(1, token_digest(token));
    remove.run();
    return sqlite3_changes(db) != 0;
}

std::size_t Repository::active_sessions() const {
    std::lock_guard lock(impl_->mutex);
    Statement query(impl_->handle.get(), R"(
        SELECT count(*) FROM sessions JOIN accounts USING(uid) WHERE expires_at>? AND disabled=0
    )");
    query.bind(1, now());
    if (!query.row()) throw std::runtime_error("Missing session count");
    return static_cast<std::size_t>(query.integer(0));
}

std::size_t Repository::purge_expired() {
    std::lock_guard lock(impl_->mutex);
    auto* db = impl_->handle.get();
    Statement remove(db, "DELETE FROM sessions WHERE expires_at<=?");
    remove.bind(1, now());
    remove.run();
    return static_cast<std::size_t>(sqlite3_changes(db));
}

namespace {
void validate_state(const Json& value, int depth = 0) {
    if (depth > max_player_depth || value.is_discarded() || value.is_binary() ||
        (value.is_number_float() && !std::isfinite(value.get<double>()))) {
        throw std::invalid_argument("Unsupported player JSON value or nesting depth");
    }
    if (value.is_structured()) {
        for (const auto& child : value) validate_state(child, depth + 1);
    }
}
} // namespace

namespace {
std::string journal(sqlite3* db, const char* pragma) {
    Statement result(db, pragma);
    if (!result.row()) throw std::runtime_error("Journal mode unavailable");
    return result.text(0);
}

void select_journal(sqlite3* db, Repository::Journal mode) {
    const bool wal = mode == Repository::Journal::wal;
    const auto actual = journal(db, wal ? "PRAGMA journal_mode=WAL" : "PRAGMA journal_mode=DELETE");
    if (actual != (wal ? "wal" : "delete")) throw std::runtime_error("Journal mode not changed");
}
} // namespace

std::string Repository::journal_mode() const {
    std::lock_guard lock(impl_->mutex);
    return journal(impl_->handle.get(), "PRAGMA journal_mode");
}

void Repository::set_journal_mode(Journal requested) {
    std::lock_guard lock(impl_->mutex);
    select_journal(impl_->handle.get(), requested);
}

std::optional<Player> Repository::load_player(std::int32_t uid) const {
    std::string serialized;
    std::int64_t version;
    {
        std::lock_guard lock(impl_->mutex);
        Statement query(impl_->handle.get(), "SELECT version,state FROM players WHERE uid=?");
        query.bind(1, uid);
        if (!query.row()) return std::nullopt;
        version = query.integer(0);
        serialized = query.text(1, max_player_bytes);
    }
    return Player{uid, version, parse_player(serialized)};
}

Player Repository::save_player(std::int32_t uid, std::int64_t expected_version, Json state) {
    if (expected_version < 0 || expected_version == std::numeric_limits<std::int64_t>::max())
        throw std::invalid_argument("Invalid player version");
    if (!state.is_object()) throw std::invalid_argument("Player state must be a JSON object");
    validate_state(state);
    std::string serialized;
    try {
        serialized = state.dump();
    } catch (const Json::type_error&) {
        throw std::invalid_argument("Invalid UTF-8 in player state");
    }
    if (serialized.size() > max_player_bytes) throw std::invalid_argument("Player record exceeds 16 MiB");

    Player result{uid, expected_version + 1, std::move(state)};
    std::lock_guard lock(impl_->mutex);
    auto* db = impl_->handle.get();
    Transaction tx(db);
    if (!by_uid(db, uid)) throw std::out_of_range("Unknown account UID");
    if (expected_version == 0) {
        Statement insert(db, "INSERT INTO players(uid,version,state) VALUES(?,1,?) ON CONFLICT(uid) DO NOTHING");
        insert.bind(1, uid);
        insert.bind(2, serialized);
        insert.run();
    } else {
        Statement update(db, "UPDATE players SET state=?,version=version+1 WHERE uid=? AND version=?");
        update.bind(1, serialized);
        update.bind(2, uid);
        update.bind(3, expected_version);
        update.run();
    }
    if (!sqlite3_changes(db)) throw Conflict("Stale player version");
    tx.commit();
    return result;
}

Player Repository::update_player(std::int32_t uid, const std::function<void(Json&)>& edit) {
    if (!find_by_uid(uid)) throw std::out_of_range("Unknown account UID");
    for (unsigned attempt = 0; attempt < 32; ++attempt) {
        auto player = load_player(uid).value_or(Player{uid, 0, Json::object()});
        edit(player.state);
        try {
            return save_player(uid, player.version, std::move(player.state));
        } catch (const Conflict&) {
            // Another connection committed a new version. Reapply to that snapshot.
        }
    }
    throw Conflict("Player state changed too often during update");
}

namespace {
void require_no_journals(const fs::path& path) {
    for (const auto* suffix : {"-journal", "-wal", "-shm"}) {
        auto sidecar = path;
        sidecar += suffix;
        if (fs::exists(fs::symlink_status(sidecar))) throw std::runtime_error("SQLite journal files exist");
    }
}

Database open_snapshot(const fs::path& path) {
    validate_path(path);
    require_no_journals(path);
    if (!fs::is_regular_file(fs::symlink_status(path))) throw std::runtime_error("Missing snapshot file");
    const auto name = path.u8string();
    sqlite3* raw = nullptr;
    int result = sqlite3_open_v2(reinterpret_cast<const char*>(name.c_str()), &raw,
                                 SQLITE_OPEN_READONLY | SQLITE_OPEN_NOFOLLOW, nullptr);
    Database db(raw, sqlite3_close_v2);
    check(raw, result);
    check(raw, sqlite3_db_config(raw, SQLITE_DBCONFIG_DEFENSIVE, 1, nullptr));
    execute(raw, "PRAGMA trusted_schema=OFF; PRAGMA query_only=ON");
    if (!check_integrity(raw)) throw std::runtime_error("Invalid snapshot");
    return db;
}

void publish_copy(sqlite3* source, const fs::path& destination, bool restore) {
    validate_path(destination);
    require_no_journals(destination);
    const auto temporary = destination.parent_path() / (".astaps-" + new_token() + ".tmp");
    prepare_file(temporary, true);
    try {
        auto copy = open_database(temporary);
        auto* operation = sqlite3_backup_init(copy.get(), "main", source, "main");
        if (!operation) throw std::runtime_error(sqlite3_errmsg(copy.get()));
        const int result = sqlite3_backup_step(operation, -1);
        check(copy.get(), sqlite3_backup_finish(operation));
        if (result != SQLITE_DONE || !check_integrity(copy.get())) throw std::runtime_error("Invalid backup");
        // sqlite3_backup can copy the WAL flag in page one. Snapshots must be
        // portable single files, including when the source still has live WAL frames.
        select_journal(copy.get(), Repository::Journal::rollback);
        if (restore) {
            // check_integrity rejected custom triggers before modifying this copy.
            // Restoring a revoked token must never make it usable again.
            execute(copy.get(), "PRAGMA secure_delete=ON; DELETE FROM sessions");
            if (scalar(copy.get(), "SELECT count(*) FROM sessions") || !check_integrity(copy.get())) {
                throw std::runtime_error("Cannot reset restored sessions");
            }
        }
        copy.reset();
        require_no_journals(temporary);
        require_no_journals(destination);
        fs::create_hard_link(temporary, destination);
    } catch (...) {
        std::error_code ignored;
        fs::remove(temporary, ignored);
        throw;
    }
    fs::remove(temporary);
}
} // namespace

void Repository::backup(const fs::path& destination) const {
    std::lock_guard lock(impl_->mutex);
    publish_copy(impl_->handle.get(), destination, false);
}
void Repository::verify_backup(const fs::path& source) { (void)open_snapshot(source); }

void Repository::restore(const fs::path& source, const fs::path& destination) {
    auto db = open_snapshot(source);
    publish_copy(db.get(), destination, true);
}

bool Repository::available() const noexcept {
    try {
        std::lock_guard lock(impl_->mutex);
        return valid_schema(impl_->handle.get()) &&
               scalar(impl_->handle.get(), "SELECT value FROM uid_counter WHERE id=1") >= 0;
    } catch (...) {
        return false;
    }
}

bool Repository::healthy() const noexcept {
    try {
        std::lock_guard lock(impl_->mutex);
        return check_integrity(impl_->handle.get());
    } catch (...) {
        return false;
    }
}

} // namespace io::xiaohua::storage
