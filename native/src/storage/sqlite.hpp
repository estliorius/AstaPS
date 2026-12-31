#pragma once

#include <io/xiaohua/storage/storage.hpp>
#include <sqlite3.h>

#include <algorithm>
#include <array>
#include <mutex>

namespace io::xiaohua::storage {
namespace internal {
using Database = std::unique_ptr<sqlite3, decltype(&sqlite3_close_v2)>;

inline void check(sqlite3* db, int result) {
    if (result != SQLITE_OK) {
        throw std::runtime_error(std::string("SQLite: ") + (db ? sqlite3_errmsg(db) : sqlite3_errstr(result)));
    }
}

inline void execute(sqlite3* db, const char* sql) {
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

inline std::int64_t scalar(sqlite3* db, const char* sql) {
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

std::string encode_player(const nlohmann::json& state);
// The caller must hold the repository mutex and an immediate transaction.
void write_player(sqlite3* db, std::int32_t uid, std::int64_t expected_version, std::string_view serialized);
bool verify_rooms(sqlite3* db);
void require_idle_room(sqlite3* db, std::int32_t uid, std::int64_t now, bool writing);

} // namespace internal

struct Repository::Impl {
    internal::Database handle{nullptr, sqlite3_close_v2};
    std::mutex mutex;
    bool has_pending_flag = false;

    Impl(const std::filesystem::path& path, Open mode);
};

} // namespace io::xiaohua::storage
