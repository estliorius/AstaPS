#pragma once

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#include <nlohmann/json.hpp>

namespace io::xiaohua::storage {

struct Account {
    std::int64_t id;
    std::int32_t uid;
    std::string username;
    bool disabled;
};

struct Session {
    Account account;
    std::string token;
    std::int64_t expires_at; // Unix seconds, exclusive.
};

struct Player {
    std::int32_t uid;
    std::int64_t version;
    nlohmann::json state;
};

class Conflict : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

// Not a CAS failure. Retrying an edit would not release the occupied seat.
class RoomOccupied : public std::runtime_error {
public:
    RoomOccupied() : std::runtime_error("Active room battle") {}
};

class CapacityReached : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

class PasswordResetRequired : public std::runtime_error {
public:
    PasswordResetRequired() : std::runtime_error("Password reset required before activation") {}
};

// A thread-safe repository. Multiple processes may use the same local SQLite file.
// Bad inputs throw invalid_argument, mutations of unknown UIDs throw out_of_range,
// and database errors throw runtime_error. Callers must enforce access to admin methods.
class Repository {
public:
    enum class Open { create_if_missing, existing };
    explicit Repository(const std::filesystem::path& path);
    Repository(const std::filesystem::path& path, Open open);
    ~Repository();

    Repository(const Repository&) = delete;
    Repository& operator=(const Repository&) = delete;

    // A positive requested UID is preferred. If occupied, reserve the next free UID.
    // Usernames are case sensitive. Duplicate usernames throw Conflict.
    Account create_account(std::string_view username, std::string_view password, std::int32_t requested_uid = 0);
    // Offline import only. Reserve exactly this UID, disabled and with no usable
    // login credential. Calling reset_password does not by itself enable login.
    void import_account(std::string_view username, std::int32_t uid);
    bool password_reset_required(std::int32_t uid) const;
    std::optional<Account> find_account(std::string_view username) const;
    std::optional<Account> find_by_uid(std::int32_t uid) const;
    std::vector<Account> list_accounts(std::size_t limit = 100, std::int32_t after_uid = 0) const;
    void set_disabled(std::int32_t uid, bool disabled);
    void reset_password(std::int32_t uid, std::string_view password);

    // One current session per account. Login, password reset and disable revoke prior sessions.
    std::optional<Session> login(std::string_view username, std::string_view password,
                                 std::chrono::seconds ttl = std::chrono::hours(24), int max_sessions = -1);
    std::optional<Account> validate(std::string_view token) const;
    bool revoke(std::string_view token);
    std::size_t active_sessions() const;
    std::size_t purge_expired();

    // Journal changes persist on disk. Only the local operator invokes them.
    enum class Journal { rollback, wal };
    std::string journal_mode() const;
    void set_journal_mode(Journal requested);

    // Version 0 means insert only. A stale version throws Conflict.
    std::optional<Player> load_player(std::int32_t uid) const;
    // Optional exclusion checks run under the same writer lock as the CAS.
    // The timestamp is in Unix seconds. No party tables are created by this check.
    Player save_player(std::int32_t uid, std::int64_t expected_version, nlohmann::json state,
                       std::optional<std::int64_t> require_idle_room_at = {});

    // Starts with {} for a new player. A concurrent save may cause the edit to run again.
    // Avoid external side effects in edit. If it throws, no state is saved.
    Player update_player(std::int32_t uid, const std::function<void(nlohmann::json&)>& edit,
                         std::optional<std::int64_t> require_idle_room_at = {});
    // Read-only check for previews. Never use this instead of a guarded save.
    void require_idle_room(std::int32_t uid, std::int64_t now) const;

    // Destination must not exist. The backup includes credentials and session digests.
    void backup(const std::filesystem::path& destination) const;
    // Validate a snapshot without creating a database. Restore always writes
    // a separate, private file and revokes every session from the snapshot.
    static void verify_backup(const std::filesystem::path& source);
    static void restore(const std::filesystem::path& source, const std::filesystem::path& destination);

    // available() is the inexpensive periodic check. healthy() also scans all data.
    bool available() const noexcept;
    bool healthy() const noexcept;

private:
    friend class RoomStore;
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace io::xiaohua::storage
