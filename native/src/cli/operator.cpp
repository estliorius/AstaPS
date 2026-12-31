#include "operator.hpp"
#include <io/xiaohua/client/session.hpp>
#include <io/xiaohua/assets/embedded.hpp>
#include <io/xiaohua/domain/players.hpp>
#include <io/xiaohua/support/json.hpp>

#include <iostream>
#include <openssl/crypto.h>
#ifdef _WIN32
#include <windows.h>
#else
#include <sys/stat.h>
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
    void clear() { OPENSSL_cleanse(buffer.data(), buffer.size()); }
    ~Password() { clear(); }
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
    auto result = describe(*account);
    result["passwordResetRequired"] = db.password_reset_required(uid);
    return result;
}
} // namespace

nlohmann::json client_command(const Options& options) {
    const auto& words = options.words;
    client::Tls tls;
    tls.enabled = words.size() == 8 && words.at(7) == "https";
    tls.game_host = options.game_host;
    if (!options.ca_file.empty()) {
        const auto file = (options.root / options.ca_file).u8string();
        tls.ca_file.assign(file.begin(), file.end());
    }
    const auto dispatch = domain::identifier(words.at(4));
    const auto game = domain::identifier(words.at(5));
    Password password;
    if (words.at(0) == "play")
        return client::play(words.at(1), words.at(2), words.at(3), dispatch, game, words.at(6),
                            password.read(), words.size() == 8 && words.at(7) == "kcp", std::cin,
                            [&](const Json& event) {
                                password.clear();
                                std::cout << event.dump() << std::endl;
                                if (!std::cout) throw std::runtime_error("output unavailable");
                            }, tls);
    return client::probe(words.at(1), words.at(2), words.at(3), dispatch, game, words.at(6),
                         password.read(), words.size() == 8 && words.at(7) == "kcp", tls);
}

nlohmann::json create_demo(const Options& options) {
    namespace fs = std::filesystem;
    const auto& root = options.root;
    if (fs::exists(fs::symlink_status(root))) throw domain::Error("DEMO_TARGET_EXISTS");
    // Validate all credentials, rules and seed actions before touching the file system.
    const auto rules = Json::parse(assets::example_rules());
    storage::Repository staging(":memory:");
    domain::Players players(staging, rules);
    Password password;
    const auto account = staging.create_account(options.words.at(1), password.read(), 7001);
    const auto uid = account.uid;
    players.administer(uid, "profile.update", {{"nickname", "新成员 01"}, {"signature", "从这里开始。"}});
    for (int avatar : {7, 8, 9}) players.administer(uid, "avatar.grant", {{"avatarId", avatar}});
    players.administer(uid, "avatar.friendship", {{"avatarId", 7}, {"exp", 10}});
    for (int item : {501, 502, 503}) players.administer(uid, "equipment.grant", {{"itemId", item}});
    players.administer(uid, "equipment.equip", {{"id", 1}, {"avatarId", 8}});
    players.administer(uid, "equipment.equip", {{"id", 2}, {"avatarId", 7}});
    players.administer(uid, "team.set", {{"teamId", 1}, {"avatarIds", {7, 8}}});
    players.administer(uid, "team.rename", {{"teamId", 1}, {"name", "探索队"}});
    players.administer(uid, "inventory.give", {{"items", {{"101", 12}, {"102", 2}, {"103", 1}}}});
    players.administer(uid, "mail.send", {{"title", "欢迎来到 AstaPS"}, {"sender", "本地工作台"},
                                         {"content", "领取附件后，试试购买商品 11 或合成物品 103。"},
                                         {"items", {{"101", 3}}}});
    players.administer(uid, "quest.accept", {{"questId", 1}});
#ifdef _WIN32
    const bool created = fs::create_directory(root);
#else
    const bool created = ::mkdir(root.c_str(), 0700) == 0;
#endif
    if (!created) throw domain::Error("DEMO_DIRECTORY_UNAVAILABLE");
    staging.backup(root / "astaps.sqlite3");
    // Publish the startup file last. Never remove an existing directory or replace files.
    auto result = configuration::initialize_example(root, rules);
    if (!result.at("ok").get<bool>()) throw domain::Error("DEMO_CONFIG_FAILED");
    return {{"ok", true}, {"action", "DEMO_CREATED"}, {"uid", uid}, {"console", "http://127.0.0.1:8088/console/"}};
}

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
