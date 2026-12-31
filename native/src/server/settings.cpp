#include <io/xiaohua/server/settings.hpp>
#include <io/xiaohua/protocol/entry.hpp>
#include <io/xiaohua/support/json.hpp>
#include <io/xiaohua/tables/tables.hpp>
#include <io/xiaohua/domain/values.hpp>
#include <set>

namespace io::xiaohua::server {
using configuration::Mode;
using nlohmann::json;
namespace {
int field(const json& section, const char* name, int fallback, int min, int max) {
    if (!section.contains(name)) return fallback;
    return static_cast<int>(domain::number(section.at(name), min, max));
}

std::filesystem::path local_file(const std::filesystem::path& root, const std::string& name) {
    if (name.empty() || name.find('\0') != name.npos) throw std::invalid_argument("invalid file path");
    return root / std::filesystem::path(std::u8string(name.begin(), name.end()));
}
} // namespace

Settings settings(const std::filesystem::path& root, const json& config) {
    if (!config.contains("native") || !config.at("native").is_object()) {
        throw domain::Error("NATIVE_CONFIG_REQUIRED");
    }
    const auto& native = config.at("native");
    const auto& server = config.at("server");
    const auto& http = server.at("http");
    const auto& game = server.at("game");
    const auto& watchdog = game.at("watchdog");
    auto mode = configuration::parse_mode(server.at("runMode").get<std::string>());
    if (!mode) throw domain::Error("MODE_INVALID");
    const bool tls = http.at("encryption").at("useEncryption").get<bool>();
    auto endpoint = [&](const json& input, bool active) -> transport::Endpoint {
        const auto address = input.at("bindAddress").get<std::string>();
        if (active && !tls && !native.value("allowPlaintext", false) &&
            address != "127.0.0.1" && address != "::1" && address != "localhost") {
            throw domain::Error("TLS_REQUIRED");
        }
        return {address, field(input, "bindPort", 0, 1, 65535),
            static_cast<unsigned>(field(native, "workers", 4, 1, 64)),
            static_cast<unsigned>(field(native, "queueSize", 64, 1, 1024)),
            tls ? local_file(root, native.at("tlsCertificate").get<std::string>()) : std::filesystem::path{},
            tls ? local_file(root, native.at("tlsPrivateKey").get<std::string>()) : std::filesystem::path{}};
    };
    auto regions = json::array();
    for (const auto& item : server.at("dispatch").at("regions")) {
        // Whitelist public properties. Extensions may contain internal node credentials.
        regions.push_back({{"name", item.at("Name")}, {"title", item.value("Title", item.at("Name"))},
                           {"address", item.at("Ip")}, {"port", field(item, "Port", 22101, 1, 65535)}});
    }
    if (regions.empty()) {
        int port = field(game, "accessPort", 0, 0, 65535);
        if (port == 0) port = field(game, "bindPort", 22101, 1, 65535);
        regions.push_back({{"name", "local"}, {"title", "AstaPS"}, {"address", game.at("accessAddress")}, {"port", port}});
    }
    // Route each configured client profile only to named, public endpoints.
    // A profile selects an address. It is never an authorization decision.
    auto editions = json::object();
    if (native.contains("clientRegions")) {
        const auto& routing = native.at("clientRegions");
        if (!routing.is_object() || routing.empty()) throw domain::Error("INVALID_CLIENT_REGIONS");
        for (const auto& [edition, list] : routing.items()) {
            if ((edition != "CN" && edition != "OS") || !list.is_array() || list.empty())
                throw domain::Error("INVALID_CLIENT_REGIONS");
            std::set<std::string> seen;
            for (const auto& name : list) {
                if (!seen.insert(domain::text(name, 128)).second) throw domain::Error("INVALID_CLIENT_REGIONS");
                auto region = std::find_if(regions.begin(), regions.end(),
                                           [&](const auto& r) { return r.at("name") == name; });
                if (region == regions.end()) throw domain::Error("INVALID_CLIENT_REGIONS");
                editions[edition].push_back(*region);
            }
        }
    } else {
        editions = {{"CN", regions}, {"OS", regions}};
    }
    json discovery{{"application", protocol::entry::application}, {"version", "7.3.0"},
                   {"binaryEntry", {{"request", "GetPlayerTokenReq"},
                                    {"ticketSeconds", protocol::entry::lifetime.count()},
                                    {"channels", {{"OS", protocol::entry::channel("OS")},
                                                  {"CN", protocol::entry::channel("CN")}}}}},
                   {"editions", std::move(editions)}, {"authorization", "local-bearer"},
                   {"transport", tls ? "https" : "http"}, {"kcpLoopback", native.value("localKcp", false)}};
    return {
        *mode, local_file(root, native.value("database", "astaps.sqlite3")),
        native.contains("rules") ? std::optional(local_file(root, native.at("rules").get<std::string>())) : std::nullopt,
        endpoint(http, *mode != Mode::GAME_ONLY), endpoint(game, *mode != Mode::DISPATCH_ONLY),
        std::chrono::milliseconds(field(game, "tickRateMs", 200, 1, 60000)),
        std::chrono::seconds(watchdog.value("enableDatabaseMonitor", true) ?
            field(watchdog, "databaseCheckIntervalSeconds", 10, 1, 86400) : 0),
        std::chrono::hours(field(native, "sessionHours", 24, 1, 720)),
        std::chrono::hours(watchdog.value("enableAutoRestart", false) ?
            field(watchdog, "autoRestartIntervalHours", 24, 1, 8760) : 0),
        field(config.at("account"), "maxPlayer", -1, -1, INT32_MAX),
        native.value("metrics", false), native.value("allowRegistration", false),
        native.value("localKcp", false), native.value("playerConsole", false), std::move(regions), std::move(discovery)
    };
}

json load_rules(const Settings& settings) {
    if (!settings.rules) return json::object();
    auto extension = settings.rules->extension().string();
    for (char& c : extension) if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
    if (extension == ".zip") {
        return tables::read(*settings.rules, "rules.json", 4U << 20);
    }
    return support::read_file(*settings.rules);
}
} // namespace io::xiaohua::server
