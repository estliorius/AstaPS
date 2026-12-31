#pragma once
#include <io/xiaohua/social/service.hpp>
#include <sqlite3.h>
#include <stdexcept>
#include <string>

namespace io::xiaohua::social::detail {
inline void check(bool ok) {
    if (!ok) throw std::runtime_error("Social database unavailable or incompatible");
}

inline void script(sqlite3* db, const char* sql) {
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

} // namespace io::xiaohua::social::detail
