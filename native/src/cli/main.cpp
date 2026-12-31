#include "operator.hpp"
#include <io/xiaohua/domain/players.hpp>
#include <io/xiaohua/migration/migration.hpp>
#include <io/xiaohua/server/application.hpp>
#include <io/xiaohua/storage/storage.hpp>
#include <io/xiaohua/tables/tables.hpp>

#include <algorithm>
#include <atomic>
#include <csignal>
#include <iostream>
#include <string>
#ifdef _WIN32
#include <windows.h>
#endif

namespace io::xiaohua::cli {
namespace {
namespace fs = std::filesystem;
using json = nlohmann::json;
using configuration::Mode;
std::atomic_flag interrupted{};
extern "C" void stop_handler(int) { interrupted.test_and_set(std::memory_order_relaxed); }

constexpr std::string_view help = R"(AstaPS native server   io.xiaohua.astaps
Usage: astaps [--root=DIR] [--config=FILE] [--mode=MODE] [command] [--json]

  --init-config                 Create a private config.json without replacing files
  --import-config=SOURCE        Convert a legacy config to a new --config path
  --plan | --doctor             Inspect startup stages or validate a deployment offline
  --version | --help            Show build information or this message
  serve [--metrics]             Start the node in the foreground (default)
  demo NAME                     Seed a new --root directory with sample rules and one account
  account create NAME [UID]     Create a local account, reading the password from stdin
  account list [AFTER [LIMIT]]  Page through account records in UID order
  account show UID              Show local account metadata
  account resetpassword UID     Read a new password from stdin and revoke sessions
  account enable|disable UID    Change login eligibility
  player show UID               Read a versioned player snapshot
  player apply UID ACTION       Apply one admin action with a JSON object from stdin
  give|take UID ITEM [COUNT]    Change an item stack
  check-db                      Check the SQLite schema, data and foreign keys
  journal status|wal|delete     Read or change the local database journal mode
  backup DESTINATION            Create a new, consistent SQLite backup
  verify-backup FILE            Check an offline backup without changing it
  restore FILE NEW_DATABASE     Restore to a fresh file and revoke saved sessions
  migrate EXPORT_DIR [DEST]     Check offline exports, or create a new database
                                Pass --config to use an equipment type mapping
                                Pass --include-mail to include mail.jsonl
                                Pass --include-progress with --config for mapped world goals
  join CN|OS USER [REGION]      Play on the running local --root instance, using its ports
                                Choose a local region if ambiguous. HTTPS accepts --ca-file PEM.
  probe CN|OS REGION HOST DISPATCH_PORT GAME_PORT USER [http|https|kcp]
                                Test login and scene loading, read password from stdin
  play CN|OS REGION HOST DISPATCH_PORT GAME_PORT USER [http|https|kcp]
                                Read a password, then story and battle commands (help, quit)
                                HTTP and KCP require 127.0.0.1. HTTPS verifies both hosts.
                                HTTPS options: --ca-file PEM and --game-host HOST
  kcp-ping [PORT]               Check local KCP with a session token from stdin
  kcp-stream PORT               Send 1 to 32 ordered packets on one local connection
  kcp-packet PORT               Read a JSON object with token, hex frame and optional version
  protocol verify|list          Verify schemas or list command numbers
  protocol handlers             List implemented request, reply and version requirements
  protocol show TYPE            Describe a message by name or command number
  protocol encode|decode TYPE   Read JSON or a hexadecimal payload from stdin
  table FILE [ENTRY]            Read JSON/TSV/TSJ from a local file or ZIP member

MODE is HYBRID, DISPATCH_ONLY or GAME_ONLY. Paths are relative to --root.
Exit codes: 0 success, 1 operation failed, 2 usage error, 75 scheduled restart.
)";
fs::path as_path(const std::string& word) {
    return fs::path(std::u8string(word.begin(), word.end()));
}

void print(const json& value, bool compact) {
    std::cout << value.dump(compact ? -1 : 2) << '\n';
}

int fail(bool as_json, std::string_view code, int status = 1) {
    if (as_json) print({{"ok", false}, {"error", code}}, true);
    else {
        std::cerr << code << '\n';
        if (code == "USAGE") std::cerr << "Run astaps --help for command syntax.\n";
        if (code == "NATIVE_CONFIG_REQUIRED") {
            std::cerr << "Use --init-config for a new deployment or --import-config=old.json --config=native-config.json.\n";
        }
    }
    return status;
}

int configuration_report(const Options& opts) {
    json report;
    const auto target = opts.root / opts.config;
    if (opts.action == Action::initialize) {
        report = configuration::initialize(target, opts.mode.value_or(Mode::HYBRID));
    } else if (opts.action == Action::convert) {
        report = configuration::convert(opts.root / opts.source, target, opts.mode);
    } else {
        const bool doctor = opts.action == Action::doctor;
        report = configuration::inspect(opts.root, opts.config, opts.mode, doctor);
        if (doctor && report.at("ok") && report.value("engine", "") == "io.xiaohua.astaps") {
            // Validate all operator-supplied rules without opening a database or network listener.
            try {
                auto config = server::settings(opts.root, configuration::preview_native(target, opts.mode));
                (void)domain::Rules(server::load_rules(config));
                if (!transport::valid_tls(config.dispatch)) {
                    report["ok"] = false;
                    report.at("findings").push_back({{"severity","ERROR"}, {"code","TLS_CONFIGURATION_INVALID"},
                        {"field","native.tlsCertificate"},
                        {"message","Check the PEM certificate dates, chain and matching unencrypted private key."}});
                }
            } catch (const std::exception&) {
                report["ok"] = false;
                report.at("findings").push_back({{"severity","ERROR"}, {"code","NATIVE_SETTINGS_INVALID"},
                    {"field","native"}, {"message","Check native settings, numeric ranges and game rules."}});
            }
        }
    }
    if (opts.json) print(report, true);
    else std::cout << configuration::format_report(report);
    return report.at("ok").get<bool>() ? 0 : 1;
}

int command(const Options& options) {
    const auto& w = options.words;
    if (w[0] == "demo") {
        print(create_demo(options), options.json);
    } else if (w[0] == "join") {
        const auto result = client_command(join_options(options));
        print(result, true);
        return result.at("ok").get<bool>() ? 0 : 1;
    } else if (w[0] == "probe" || w[0] == "play") {
        const auto result = client_command(options);
        print(result, options.json || w[0] == "play");
        return result.at("ok").get<bool>() ? 0 : 1;
    } else if (w[0] == "protocol" || w[0] == "kcp-ping" || w[0] == "kcp-packet" || w[0] == "kcp-stream") {
        const auto result = protocol_command(w);
        print(result, options.json);
        if (w[0] != "protocol" && !result.at("ok").get<bool>()) return 1;
    } else if (w[0] == "table") {
        print(tables::read(options.root / as_path(w[1]), w.size() > 2 ? w[2] : ""), options.json);
    } else if (w[0] == "verify-backup" || w[0] == "restore") {
        const auto source = options.root / as_path(w[1]);
        if (w[0] == "restore") storage::Repository::restore(source, options.root / as_path(w[2]));
        else storage::Repository::verify_backup(source);
        print({{"ok",true}, {"action",w[0] == "restore" ? "DATABASE_RESTORED" : "BACKUP_VERIFIED"}}, options.json);
    } else if (w[0] == "migrate") {
        // A file in the current directory must never silently opt an operator
        // into projecting additional save data during an offline migration.
        auto rules = json::object();
        if (options.explicit_config) {
            auto document = configuration::preview_native(options.root / options.config, options.mode);
            rules = server::load_rules(server::settings(options.root, document));
            (void)domain::Rules(rules);
        }
        auto result = migration::import_records(options.root / as_path(w[1]),
            w.size() > 2 ? std::optional(options.root / as_path(w[2])) : std::nullopt, rules,
            options.include_mail, options.include_progress);
        print(result, options.json);
        return result.at("ok").get<bool>() ? 0 : 1;
    } else {
        const auto doc = configuration::preview_native(options.root / options.config, options.mode);
        print(operate(options, server::settings(options.root, doc)), options.json);
    }
    return 0;
}
} // namespace

int execute(const Options& options) {
    switch (options.action) {
        case Action::help:
            std::cout << help;
            return 0;
        case Action::version:
            if (options.json) print({{"package","io.xiaohua.astaps"}, {"version",ASTAPS_VERSION},
                                     {"protocol","7.3.0"}, {"configuration",configuration::current_version}},true);
            else std::cout << "AstaPS native " << ASTAPS_VERSION << " (io.xiaohua.astaps, protocol 7.3.0)\n";
            return 0;
        case Action::initialize: case Action::convert: case Action::plan: case Action::doctor:
            return configuration_report(options);
        case Action::command:
            return command(options);
        case Action::serve:
            break;
    }
    if (!fs::is_regular_file(options.root / options.config)) {
        std::cerr << "Missing configuration. Run astaps --init-config in the server directory.\n";
        return 1;
    }
    const auto file = options.root / options.config;
    (void)configuration::preview_native(file, options.mode);
    auto check = configuration::inspect(options.root, options.config, options.mode, true);
    // A peer startup may be initializing a brand-new file. The repository
    // waits for the creator to commit, but never repairs a truncated database.
    if (!check.at("ok") && !std::all_of(check.at("findings").begin(), check.at("findings").end(),
        [](const json& finding) { return finding.at("severity") != "ERROR" || finding.at("code") == "DATABASE_EMPTY"; })) {
        std::cerr << configuration::format_report(check);
        return 1;
    }
    auto settings = server::settings(options.root, configuration::load_native(file, options.mode));
    settings.metrics |= options.metrics;
    std::signal(SIGINT, stop_handler);
    std::signal(SIGTERM, stop_handler);
#ifdef SIGPIPE
    std::signal(SIGPIPE, SIG_IGN);
#endif
    return server::run(std::move(settings), [] { return interrupted.test(std::memory_order_relaxed); });
}

int entry(const std::vector<std::string>& args) {
    const bool as_json = std::find(args.begin(), args.end(), "--json") != args.end();
    try {
        return execute(parse(args));
    } catch (const UsageError&) {
        return fail(as_json, "USAGE", 2);
    } catch (const domain::Error& rejected) {
        return fail(as_json, rejected.what());
    } catch (const storage::PasswordResetRequired&) {
        return fail(as_json, "PASSWORD_RESET_REQUIRED");
    } catch (const storage::Conflict&) {
        return fail(as_json, "CONFLICT");
    } catch (const json::exception&) {
        return fail(as_json, "INVALID_DOCUMENT");
    } catch (const std::invalid_argument&) {
        return fail(as_json, "INVALID_INPUT");
    } catch (const std::out_of_range&) {
        return fail(as_json, "NOT_FOUND");
    } catch (const std::exception& ex) {
        // Low-level errors can contain paths, SQL, usernames, client bodies or settings.
        if (std::string_view(ex.what()) == "NATIVE_CONFIG_REQUIRED") return fail(as_json, ex.what());
        return fail(as_json, "OPERATION_FAILED");
    }
}
} // namespace io::xiaohua::cli

#ifdef _WIN32
int wmain(int argc, wchar_t** argv) {
    SetConsoleOutputCP(CP_UTF8);
    SetConsoleCP(CP_UTF8);
    std::vector<std::string> args;
    for (int i = 1; i < argc; ++i) {
        auto value = std::filesystem::path(argv[i]).u8string();
        args.emplace_back(value.begin(), value.end());
    }
    return io::xiaohua::cli::entry(args);
}
#else
int main(int argc, char** argv) {
    return io::xiaohua::cli::entry({argv + 1, argv + argc});
}
#endif
