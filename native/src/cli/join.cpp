#include "operator.hpp"
#include <io/xiaohua/domain/values.hpp>

#include <set>

namespace io::xiaohua::cli {
namespace {
using Json = nlohmann::json;
using domain::Error;
constexpr auto loopback = "127.0.0.1";

bool local_address(const std::string& name, bool tls) {
    // The HTTPS client explicitly maps localhost to the IPv4 loopback
    // socket while retaining DNS name verification for the certificate.
    return name == loopback || (tls && name == "localhost");
}

bool local_listener(const transport::Endpoint& listener) {
    return listener.address == loopback || listener.address == "localhost" || listener.address == "0.0.0.0";
}

const Json& region(const Json& editions, const Options& options, int game_port, bool tls) {
    const auto& words = options.words;
    if (!editions.contains(words[1])) throw Error("REGION_UNAVAILABLE");
    const auto& rows = editions.at(words[1]);
    const auto explicit_name = words.size() == 4;
    const Json* first = nullptr;
    const Json* local = nullptr;
    bool ambiguous = false;
    std::set<std::string> seen;
    for (const auto& row : rows) {
        const auto name = domain::text(row.at("name"), 128);
        if (!seen.insert(name).second) throw Error("INVALID_CLIENT_REGIONS");
        if (explicit_name && name != words[3]) continue;
        const auto address = row.at("address").get<std::string>();
        if (!local_address(address, tls) || row.at("port") != game_port) {
            if (explicit_name) throw Error("JOIN_REGION_NOT_LOCAL");
            continue;
        }
        if (name == "local") local = &row;
        if (first) ambiguous = true;
        else first = &row;
    }
    if (local) return *local;
    if (!first) throw Error(explicit_name ? "REGION_UNAVAILABLE" : "JOIN_REGION_NOT_LOCAL");
    if (ambiguous) throw Error("JOIN_REGION_REQUIRED");
    return *first;
}
} // namespace

Options join_options(const Options& options) {
    // This path is strictly read-only. Resolve endpoints before asking for
    // the password. Do not initialize a server, open storage or read keys.
    const auto path = options.root / options.config;
    if (!std::filesystem::is_regular_file(path)) throw Error("JOIN_CONFIG_REQUIRED");
    const auto document = configuration::preview_native(path, std::nullopt);
    const auto settings = server::settings(options.root, document);
    if (!local_listener(settings.dispatch) || !local_listener(settings.game))
        throw Error("JOIN_BIND_NOT_LOCAL");
    const auto& http = document.at("server").at("http");
    const auto tls = settings.discovery.at("transport") == "https";
    const auto host = http.value("accessAddress", std::string(loopback));
    const auto port = domain::number(http.value("accessPort", Json(0)), 0, 65535);
    if (!local_address(host, tls) || (port && port != settings.dispatch.port))
        throw Error("JOIN_DISPATCH_NOT_LOCAL");
    if (!options.ca_file.empty()) {
        if (!tls) throw Error("JOIN_TLS_REQUIRED");
        if (!std::filesystem::is_regular_file(options.root / options.ca_file)) throw Error("JOIN_CA_REQUIRED");
    }
    const auto& chosen = region(settings.discovery.at("editions"), options, settings.game.port, tls);
    const auto address = chosen.at("address").get<std::string>();
    auto play = options;
    play.game_host = host == address ? std::string{} : address;
    play.words = {"play", options.words.at(1), chosen.at("name").get<std::string>(), host,
                  std::to_string(settings.dispatch.port), std::to_string(settings.game.port),
                  options.words.at(2), tls ? "https" : "http"};
    return play;
}
} // namespace io::xiaohua::cli
