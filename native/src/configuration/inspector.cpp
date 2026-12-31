#include "detail.hpp"
#include <io/xiaohua/storage/location.hpp>

#include <algorithm>
#include <cctype>
#include <set>
#include <sstream>

#ifdef _WIN32
#include <io.h>
#else
#include <unistd.h>
#endif

namespace io::xiaohua::configuration {
namespace {

namespace fs = std::filesystem;
using nlohmann::json;
using detail::blank;

json stages(Mode mode, bool immediate, bool native) {
    const bool http = mode != Mode::GAME_ONLY;
    const bool game = mode != Mode::DISPATCH_ONLY;
    if (native) {
        auto result = json::array({"DATABASE", "SERVICES"});
        if (game) result.push_back("GAME_DATA");
        result.push_back("SERVER_INSTANCES");
        if (http) result.push_back("HTTP_LISTENERS");
        if (game) result.push_back("GAME_LISTENER");
        result.push_back("MONITORS");
        return result;
    }

    auto result = json::array({"COMMANDS", "DATABASE", "SERVICES", "SERVER_INSTANCES", "PLUGINS"});
    if (http) result.push_back("HTTP_ROUTES");
    if (http && immediate) result.push_back("HTTP_LISTENERS");
    if (game) result.push_back("GAME_DATA");
    if (http && !immediate) result.push_back("HTTP_LISTENERS");
    if (game) {
        result.push_back("GAME_LISTENER");
        result.push_back("RUNTIME_SETUP");
    }
    result.push_back("MONITORS");
    result.push_back("ENABLE_PLUGINS");
    return result;
}

fs::path utf8_path(std::string_view name) {
    return fs::path(std::u8string(name.begin(), name.end()));
}

bool readable(const fs::path& file) {
    std::error_code ec;
    if (!fs::is_regular_file(file, ec)) return false;
#ifdef _WIN32
    return ::_waccess(file.c_str(), 4) == 0;
#else
    return ::access(file.c_str(), R_OK) == 0;
#endif
}

bool wildcard(std::string_view address) {
    return address.empty() || address == "0.0.0.0" || address == "::";
}

class Inspector {
    const fs::path& root;
    json result = {{"ok", true}, {"stages", json::array()}, {"findings", json::array()}};

    // Only hard-coded values and field paths may be reported. This includes
    // not embedding arbitrary thread pool names, endpoint values or paths.
    void add(const json& finding) {
        if (finding.at("severity") == "ERROR") result["ok"] = false;
        auto& findings = result.at("findings");
        if (std::find(findings.begin(), findings.end(), finding) == findings.end()) findings.push_back(finding);
    }

    void error(std::string_view code, std::string_view field, std::string_view message) {
        add({{"severity", "ERROR"}, {"code", code}, {"field", field}, {"message", message}});
    }

    void warn(std::string_view code, std::string_view field, std::string_view message) {
        add({{"severity", "WARNING"}, {"code", code}, {"field", field}, {"message", message}});
    }

    const json& section(const json& parent, std::string_view key, std::string_view field) {
        static const json empty = json::object();
        auto value = parent.find(key);
        if (value == parent.end()) return empty;
        if (value->is_object()) return *value;
        error("EXPECTED_OBJECT", field, "Expected a JSON object.");
        return empty;
    }

    std::string text(const json& parent, std::string_view key, std::string_view field, std::string fallback) {
        auto value = parent.find(key);
        if (value == parent.end()) return fallback;
        if (value->is_string()) return value->get<std::string>();
        error("EXPECTED_STRING", field, "Expected a string.");
        return fallback;
    }

    bool flag(const json& parent, std::string_view key, std::string_view field, bool fallback) {
        auto value = parent.find(key);
        if (value == parent.end()) return fallback;
        if (value->is_boolean()) return value->get<bool>();
        error("EXPECTED_BOOLEAN", field, "Expected true or false.");
        return fallback;
    }

    int number(const json& parent, std::string_view key, std::string_view field, int fallback) {
        auto value = parent.find(key);
        if (value == parent.end()) return fallback;
        if (auto integer = detail::integer(*value)) return *integer;
        error("EXPECTED_INTEGER", field, "Expected a 32-bit integer.");
        return fallback;
    }

    int port(const json& parent, std::string_view key, std::string_view field, int fallback) {
        auto value = number(parent, key, field, fallback);
        if (value < 1 || value > 65535) error("PORT_RANGE", field, "Use a port between 1 and 65535.");
        return value;
    }

    void check_databases(const json& options, Mode mode) {
        for (auto name : {"game", "server"}) {
            if (mode == Mode::HYBRID && std::string_view(name) == "server") continue;
            auto field = std::string("databaseInfo.") + name;
            const auto& db = section(options, name, field);
            auto uri = text(db, "connectionUri", field + ".connectionUri", "mongodb://localhost:27017");
            if (!detail::mongo_uri(uri)) {
                error("MONGO_URI", field + ".connectionUri",
                      "Check MongoDB hosts and port numbers. SRV requires one host without a port.");
            }
            if (blank(text(db, "collection", field + ".collection", "grasscutter"))) {
                error("MONGO_DATABASE", field + ".collection", "Provide a database name.");
            }
        }
    }

    void check_native(const json& options, Mode mode, const json& http, const json& game) {
        auto name = text(options, "database", "native.database", "astaps.sqlite3");
        if (options.contains("rules")) {
            auto rules = text(options, "rules", "native.rules", "");
            if (blank(rules) || rules.find('\0') != rules.npos || !readable(root / utf8_path(rules))) {
                error("RULES_FILE", "native.rules", "Provide a readable rules file.");
            }
        }
        auto range = [&](std::string_view key, int fallback, int max) {
            auto field = "native." + std::string(key);
            int value = number(options, key, field, fallback);
            if (value < 1 || value > max) {
                error("NATIVE_RANGE", field, "Use a value between 1 and " + std::to_string(max) + ".");
            }
        };
        range("workers", 4, 64);
        range("queueSize", 64, 1024);
        range("sessionHours", 24, 720);
        flag(options, "metrics", "native.metrics", false);
        flag(options, "playerConsole", "native.playerConsole", false);
        flag(options, "localKcp", "native.localKcp", false);
        flag(options, "allowRegistration", "native.allowRegistration", false);
        auto plaintext = flag(options, "allowPlaintext", "native.allowPlaintext", false);
        const auto& encryption = section(http, "encryption", "server.http.encryption");
        auto tls = flag(encryption, "useEncryption", "server.http.encryption.useEncryption", false);
        if (tls) {
            for (auto key : {"tlsCertificate", "tlsPrivateKey"}) {
                auto field = std::string("native.") + key;
                auto file = text(options, key, field, "");
                if (blank(file) || file.find('\0') != file.npos || !readable(root / utf8_path(file))) {
                    error("TLS_FILE", field, "TLS requires a readable PEM file.");
                }
            }
        }
        auto address = [&](const json& listener, std::string_view field) {
            auto bind = text(listener, "bindAddress", field, "127.0.0.1");
            if (!detail::bind_address(bind)) {
                error("BIND_ADDRESS", field, "Provide a valid listener address.");
            } else if (!tls && !plaintext && bind != "localhost" && bind != "127.0.0.1" && bind != "::1") {
                error("TLS_REQUIRED", field, "Enable TLS or use a loopback address.");
            }
            return bind;
        };
        auto web_port = port(http, "bindPort", "server.http.bindPort", 8088);
        auto game_port = port(game, "bindPort", "server.game.bindPort", 22101);
        auto access = number(game, "accessPort", "server.game.accessPort", 0);
        if (access < 0 || access > 65535) {
            error("PORT_RANGE", "server.game.accessPort", "Use zero or a port between 1 and 65535.");
        }
        auto tick = number(game, "tickRateMs", "server.game.tickRateMs", 200);
        if (tick < 1 || tick > 60000) {
            error("TICK_RANGE", "server.game.tickRateMs", "Use a tick interval between 1 and 60000 milliseconds.");
        }
        std::string web, binary;
        if (mode != Mode::GAME_ONLY) web = address(http, "server.http.bindAddress");
        if (mode != Mode::DISPATCH_ONLY) binary = address(game, "server.game.bindAddress");
        if (mode == Mode::HYBRID && web_port == game_port && (web == binary || wildcard(web) || wildcard(binary))) {
            error("PORT_CONFLICT", "server.game.bindPort", "HTTP and game listeners overlap. Use distinct ports.");
        }
        std::error_code ec;
        auto db = root / utf8_path(name);
        auto status = fs::symlink_status(db, ec);
        bool missing = status.type() == fs::file_type::not_found;
        bool valid = missing ? fs::is_directory(db.parent_path(), ec) : fs::is_regular_file(status);
        if (blank(name) || name.find('\0') != name.npos || !db.has_filename() || !valid) {
            error("DATABASE_PATH", "native.database", "Provide a database filename in an existing directory.");
        } else if (!storage::private_location(db)) {
            error("DATABASE_PERMISSIONS", "native.database",
                  "Use a private writable directory and a server-owned regular file without links (mode 0600).");
        } else if (!missing && fs::file_size(db, ec) == 0) {
            error("DATABASE_EMPTY", "native.database", "An existing database is empty. Restore a verified backup.");
        }
    }

    void check_http(const json& http, bool native) {
        if (!native) port(http, "bindPort", "server.http.bindPort", 8088);
        const auto& tls = section(http, "encryption", "server.http.encryption");
        if (!native && flag(tls, "useEncryption", "server.http.encryption.useEncryption", false)) {
            auto path = text(tls, "keystore", "server.http.encryption.keystore", "./keystore.p12");
            if (path.find('\0') != path.npos) {
                error("KEYSTORE_PATH", "server.http.encryption.keystore", "Invalid keystore path.");
            } else if (!readable(root / utf8_path(path))) {
                error("KEYSTORE_MISSING", "server.http.encryption.keystore", "TLS requires a readable keystore file.");
            }
        }
        const auto& console = section(http, "webConsole", "server.http.webConsole");
        if (flag(console, "enabled", "server.http.webConsole.enabled", false)
            && blank(text(console, "password", "server.http.webConsole.password", ""))) {
            error("CONSOLE_PASSWORD", "server.http.webConsole.password",
                  "The enabled console requires a nonempty password.");
        }
    }

    void check_dispatch(const json& dispatch, const json& http) {
        auto internal = port(dispatch, "bindPort", "server.dispatch.bindPort", 1111);
        auto web = port(http, "bindPort", "server.http.bindPort", 8088);
        auto bind = text(dispatch, "bindAddress", "server.dispatch.bindAddress", "0.0.0.0");
        auto address = text(http, "bindAddress", "server.http.bindAddress", "0.0.0.0");
        auto same = std::equal(bind.begin(), bind.end(), address.begin(), address.end(),
                               [](unsigned char a, unsigned char b) { return std::tolower(a) == std::tolower(b); });
        if (internal == web && (same || wildcard(bind) || wildcard(address))) {
            error("PORT_CONFLICT", "server.dispatch.bindPort",
                  "HTTP and dispatch listeners overlap. Use distinct ports.");
        }
    }

    void check_regions(const json& dispatch, bool required) {
        auto regions = dispatch.find("regions");
        if (regions != dispatch.end() && !regions->is_array()) {
            error("REGIONS_INVALID", "server.dispatch.regions", "Expected a list of regions.");
            return;
        }
        if (regions == dispatch.end() || regions->empty()) {
            if (required) {
                error("REGIONS_REQUIRED", "server.dispatch.regions",
                      "Dispatch-only mode requires at least one region.");
            }
            return;
        }
        std::set<std::string> names;
        for (const auto& region : *regions) {
            if (!region.is_object()) {
                error("REGION_INVALID", "server.dispatch.regions", "Each region must be an object.");
                continue;
            }
            auto name = text(region, "Name", "server.dispatch.regions[].Name", "");
            if (blank(name) || !names.insert(name).second) {
                error("REGION_NAME", "server.dispatch.regions[].Name", "Region names must be nonempty and unique.");
            }
            if (blank(text(region, "Ip", "server.dispatch.regions[].Ip", ""))) {
                error("REGION_HOST", "server.dispatch.regions[].Ip", "Provide the game host.");
            }
            port(region, "Port", "server.dispatch.regions[].Port", 0);
        }
    }

    void check_watchdog(const json& options) {
        if (flag(options, "enableDatabaseMonitor", "server.game.watchdog.enableDatabaseMonitor", true)
            && number(options, "databaseCheckIntervalSeconds", "server.game.watchdog.databaseCheckIntervalSeconds", 10)
                   <= 0) {
            warn("WATCHDOG_INTERVAL", "server.game.watchdog.databaseCheckIntervalSeconds",
                 "Use a positive number of seconds.");
        }
        if (flag(options, "enableAutoRestart", "server.game.watchdog.enableAutoRestart", false)) {
            if (number(options, "autoRestartIntervalHours", "server.game.watchdog.autoRestartIntervalHours", 24) <= 0) {
                warn("RESTART_INTERVAL", "server.game.watchdog.autoRestartIntervalHours",
                     "Use a positive number of hours.");
            }
            warn("RESTART_SUPERVISOR", "server.game.watchdog.enableAutoRestart",
                 "A process supervisor must restart the server after exit.");
        }
    }

    void check_pools(const json& pools) {
        if (!flag(pools, "enabled", "server.threadPools.enabled", true)) return;
        const auto& values = section(pools, "pools", "server.threadPools.pools");
        for (auto it = values.begin(); it != values.end(); ++it) {
            const auto& pool = section(values, it.key(), "server.threadPools.pools");
            int core = number(pool, "coreThreads", "server.threadPools.pools.*.coreThreads", -1);
            int max = number(pool, "maxThreads", "server.threadPools.pools.*.maxThreads", -1);
            number(pool, "queueCapacity", "server.threadPools.pools.*.queueCapacity", -1);
            if (core == 0 || max == 0 || (max > 0 && core > max)) {
                warn("POOL_SIZE", "server.threadPools.pools",
                     "Check core and maximum thread counts. Use -1 to inherit a default.");
            }
        }
    }

    void check_deployment(const json& settings, Mode mode, const json& server, const json& http) {
        const auto& game = section(server, "game", "server.game");
        const auto& dispatch = section(server, "dispatch", "server.dispatch");
        bool native = settings.contains("native");
        if (native) {
            check_native(section(settings, "native", "native"), mode, http, game);
        } else {
            check_databases(section(settings, "databaseInfo", "databaseInfo"), mode);
        }
        check_watchdog(section(game, "watchdog", "server.game.watchdog"));
        check_pools(section(server, "threadPools", "server.threadPools"));
        if (mode != Mode::GAME_ONLY) check_http(http, native);
        if (native || mode != Mode::GAME_ONLY) check_regions(dispatch, !native && mode == Mode::DISPATCH_ONLY);
        if (!native && mode != Mode::DISPATCH_ONLY) {
            port(game, "bindPort", "server.game.bindPort", 22101);
            const auto& folders = section(settings, "folderStructure", "folderStructure");
            auto path = text(folders, "resources", "folderStructure.resources", "./resources/");
            auto report = inspect_resources(root / utf8_path(path));
            for (const auto& finding : report.at("findings")) add(finding);
        }
        if (!native && mode == Mode::DISPATCH_ONLY) check_dispatch(dispatch, http);
        if (!native && mode == Mode::GAME_ONLY) {
            auto url = text(dispatch, "dispatchUrl", "server.dispatch.dispatchUrl", "ws://127.0.0.1:1111");
            if (!detail::websocket_uri(url)) {
                error("DISPATCH_URL", "server.dispatch.dispatchUrl",
                      "Provide a ws:// or wss:// URL with a host and a valid optional port.");
            }
        }
    }

public:
    explicit Inspector(const fs::path& directory) : root(directory) {}

    bool check_import(const json& settings) {
        const auto& server = settings.at("server");
        const auto& http = server.at("http");
        const auto& game = server.at("game");
        const auto& dispatch = server.at("dispatch");
        auto mode = parse_mode(server.at("runMode").get<std::string>()).value();
        check_native(settings.at("native"), mode, http, game);
        check_regions(dispatch, false);
        return result.at("ok").get<bool>();
    }

    json run(const fs::path& file, std::optional<Mode> override_mode, bool doctor) {
        auto settings = json::object();
        std::error_code ec;
        if (fs::symlink_status(file, ec).type() == fs::file_type::not_found) {
            if (doctor) {
                error("CONFIG_MISSING", "config.json", "Provide an existing configuration file.");
                return result;
            }
            warn("USING_DEFAULTS", "config.json", "No file found. Previewing built-in defaults.");
        } else {
            if (!readable(file)) {
                error("CONFIG_UNREADABLE", "config.json", "Expected a readable regular file.");
                return result;
            }
            try {
                settings = detail::read_document(file);
            } catch (const std::exception&) {
                error("CONFIG_INVALID", "config.json", "Check JSON syntax, duplicate fields and the integer version.");
                return result;
            }
            int version = settings.at("version").get<int>();
            if (version < current_version) {
                warn("CONFIG_MIGRATION", "version", "Server startup will attempt a configuration upgrade.");
            } else if (version > current_version) {
                error("CONFIG_NEWER", "version", "This configuration targets a newer server.");
            }
        }
        const auto& server = section(settings, "server", "server");
        auto name = text(server, "runMode", "server.runMode", "HYBRID");
        auto configured = parse_mode(name);
        if (!configured || mode_name(*configured) != name) {
            error("MODE_INVALID", "server.runMode", "Use HYBRID, DISPATCH_ONLY or GAME_ONLY.");
            return result;
        }
        auto mode = override_mode.value_or(*configured);
        result["mode"] = mode_name(mode);
        const auto& http = section(server, "http", "server.http");
        if (settings.contains("native")) result["engine"] = "io.xiaohua.astaps";
        bool immediate = flag(http, "startImmediately", "server.http.startImmediately", false);
        result["stages"] = stages(mode, immediate, settings.contains("native") || settings.empty());
        if (doctor) check_deployment(settings, mode, server, http);
        return result;
    }
};

} // namespace

bool detail::valid_import(const fs::path& root, const json& settings) {
    return Inspector(root).check_import(settings);
}

nlohmann::json inspect(const std::filesystem::path& root, const std::filesystem::path& config,
                       std::optional<Mode> override_mode, bool doctor) {
    return Inspector(root).run(root / config, override_mode, doctor);
}

std::string format_report(const nlohmann::json& report) {
    if (report.contains("action")) return "Created configuration.\n";
    if (report.contains("error")) {
        if (report.at("error") == "CONFIG_INVALID") return "Cannot import configuration. Check the source file.\n";
        if (report.at("error") == "CONFIG_EXISTS") return "Destination exists. No file was changed.\n";
        return "Cannot create configuration. Check the destination directory and permissions.\n";
    }
    std::ostringstream out;
    if (report.contains("mode")) {
        out << "Mode " << report.at("mode").get<std::string>() << '\n';
        for (const auto& stage : report.at("stages")) out << "  " << stage.get<std::string>() << '\n';
    }
    for (const auto& finding : report.at("findings")) {
        out << finding.at("severity").get<std::string>() << ' ' << finding.at("code").get<std::string>()
            << " [" << finding.at("field").get<std::string>() << "] " << finding.at("message").get<std::string>()
            << '\n';
    }
    out << (report.at("ok").get<bool>() ? "OK\n" : "FAILED\n");
    return out.str();
}

} // namespace io::xiaohua::configuration
