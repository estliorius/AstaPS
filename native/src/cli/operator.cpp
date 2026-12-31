#include "operator.hpp"
#include <io/xiaohua/domain/players.hpp>
#include <io/xiaohua/support/json.hpp>

#include <iostream>
#include <openssl/crypto.h>
#ifdef _WIN32
#include <windows.h>
#else
#include <termios.h>
#include <unistd.h>
#endif

namespace io::xiaohua::cli {
namespace {
using Json = nlohmann::json;
using domain::identifier;

class EchoGuard {
#ifdef _WIN32
    HANDLE handle_ = GetStdHandle(STD_INPUT_HANDLE);
    DWORD saved_{};
#else
    termios saved_{};
#endif
    bool active_ = false;

public:
    EchoGuard() {
#ifdef _WIN32
        if (!GetConsoleMode(handle_, &saved_)) return;
        if (!SetConsoleMode(handle_, saved_ & ~ENABLE_ECHO_INPUT)) throw std::runtime_error("cannot disable echo");
#else
        if (!isatty(STDIN_FILENO)) return;
        if (tcgetattr(STDIN_FILENO, &saved_)) throw std::runtime_error("terminal settings unavailable");
        auto quiet = saved_;
        quiet.c_lflag &= ~ECHO;
        if (tcsetattr(STDIN_FILENO, TCSAFLUSH, &quiet)) throw std::runtime_error("cannot disable echo");
#endif
        active_ = true;
        std::cerr << "Password (8-1024 bytes): " << std::flush;
    }
    ~EchoGuard() {
        if (!active_) return;
#ifdef _WIN32
        SetConsoleMode(handle_, saved_);
#else
        tcsetattr(STDIN_FILENO, TCSANOW, &saved_);
#endif
        std::cerr << '\n';
    }
};

struct Password {
    std::array<char, 1027> buffer{};
    ~Password() { OPENSSL_cleanse(buffer.data(), buffer.size()); }
    std::string_view read() {
        EchoGuard guard;
        if (!std::cin.getline(buffer.data(), buffer.size())) throw domain::Error("PASSWORD_INPUT_FAILED");
        auto n = static_cast<std::size_t>(std::cin.gcount());
        if (n && !std::cin.eof()) --n;
        if (n && buffer[n - 1] == '\r') --n;
        const std::string_view password(buffer.data(), n);
        if (n < 8 || n > 1024 || password.find('\0') != password.npos) throw domain::Error("INVALID_PASSWORD");
        return password;
    }
};

Json describe(const storage::Account& account) {
    return {{"uid", account.uid}, {"accountId", std::to_string(account.id)}, {"username", account.username},
            {"disabled", account.disabled}};
}

Json accounts(storage::Repository& db, const std::vector<std::string>& words) {
    const auto& action = words[1];
    if (action == "list") {
        auto result = Json::array();
        const auto after = words.size() > 2 && words[2] != "0" ? identifier(words[2]) : 0;
        const auto limit = words.size() > 3 ? identifier(words[3]) : 100;
        for (const auto& account : db.list_accounts(limit, after)) result.push_back(describe(account));
        return result;
    }
    if (action == "create") {
        const auto requested = words.size() == 4 ? identifier(words[3]) : 0;
        Password password;
        return describe(db.create_account(words[2], password.read(), requested));
    }
    const auto uid = identifier(words[2]);
    auto account = db.find_by_uid(uid);
    if (!account) throw domain::Error("ACCOUNT_NOT_FOUND");
    if (action == "resetpassword") {
        Password password;
        db.reset_password(uid, password.read());
    } else if (action == "disable" || action == "enable") {
        account->disabled = action == "disable";
        db.set_disabled(uid, account->disabled);
    } else if (action != "show") throw UsageError{};
    return describe(*account);
}
} // namespace

nlohmann::json operate(const Options& options, const server::Settings& settings) {
    const auto& w = options.words;
    // Typos in a path or a read-only command must not initialize an empty server.
    bool create = w.front() == "account" && w[1] == "create";
    if (!create && !std::filesystem::is_regular_file(settings.database)) throw domain::Error("DATABASE_MISSING");
    storage::Repository db(settings.database, create ? storage::Repository::Open::create_if_missing
                                                       : storage::Repository::Open::existing);
    if (w.front() == "account") return accounts(db, w);
    if (w.front() == "backup") {
        db.backup(options.root / std::filesystem::path(std::u8string(w[1].begin(), w[1].end())));
        return {{"ok", true}, {"action", "BACKUP_CREATED"}};
    }
    if (w.front() == "journal") {
        using Mode = storage::Repository::Journal;
        if (w[1] == "wal") db.set_journal_mode(Mode::wal);
        if (w[1] == "delete") db.set_journal_mode(Mode::rollback);
        return {{"ok", true}, {"journal", db.journal_mode()}};
    }
    if (w.front() == "check-db") {
        if (!db.healthy()) throw domain::Error("DATABASE_CHECK_FAILED");
        return {{"ok", true}, {"action", "DATABASE_CHECKED"}};
    }
    domain::Players players(db, server::load_rules(settings));
    if (w.front() == "give" || w.front() == "take") {
        auto uid = identifier(w[1]);
        auto item = std::to_string(identifier(w[2]));
        const auto amount = w.size() == 4 ? identifier(w[3]) : 1;
        auto record = players.administer(uid, "inventory." + w[0], {{"items", {{item, amount}}}});
        return {{"uid", uid}, {"version", record.version}, {"itemId", identifier(item)},
                {"count", record.state.at("inventory").value(item, 0)}};
    }
    if (w.front() == "player") {
        auto uid = identifier(w[2]);
        auto record = w[1] == "show" ? players.get(uid) :
            players.administer(uid, w[3], support::document(support::read_bounded(std::cin, 65536)));
        return {{"uid", uid}, {"version", record.version}, {"state", std::move(record.state)}};
    }
    throw UsageError{};
}
} // namespace io::xiaohua::cli
