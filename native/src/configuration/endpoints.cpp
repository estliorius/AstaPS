#include "detail.hpp"

#include <algorithm>
#include <cctype>
#include <charconv>

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#endif

namespace io::xiaohua::configuration::detail {
namespace {

bool invalid_character(unsigned char c) {
    return std::isspace(c) || std::iscntrl(c) || c == '\\';
}

bool port_number(std::string_view text) {
    unsigned value{};
    auto [end, ec] = std::from_chars(text.data(), text.data() + text.size(), value);
    return ec == std::errc{} && end == text.data() + text.size() && value > 0 && value <= 65535;
}

bool ip_literal(std::string_view text, int family) {
    in6_addr buffer{};
    return text.find('\0') == text.npos && ::inet_pton(family, std::string(text).c_str(), &buffer) == 1;
}

bool hostname(std::string_view name) {
    if (name.empty()) return false;
    if (name.find_first_not_of("0123456789.") == name.npos) return ip_literal(name, AF_INET);
    if (name.ends_with('.')) name.remove_suffix(1);
    if (name.size() > 253 || name.ends_with('.')) return false;
    while (!name.empty()) {
        auto dot = name.find('.');
        auto part = name.substr(0, dot);
        if (part.empty() || part.size() > 63 || part.starts_with('-') || part.ends_with('-')) return false;
        if (!std::all_of(part.begin(), part.end(), [](unsigned char c) { return std::isalnum(c) || c == '-'; })) {
            return false;
        }
        if (dot == name.npos) break;
        name.remove_prefix(dot + 1);
    }
    return true;
}

bool endpoint(std::string_view host, bool mongo, bool srv) {
    if (host.empty() || std::any_of(host.begin(), host.end(), invalid_character)) return false;
    if (host.starts_with('[')) {
        auto end = host.find(']');
        if (srv || end == host.npos || !ip_literal(host.substr(1, end - 1), AF_INET6)) return false;
        auto suffix = host.substr(end + 1);
        return suffix.empty() || (suffix.starts_with(':') && port_number(suffix.substr(1)));
    }
    if (host.find_first_of("[]") != host.npos) return false;
    auto colon = host.find(':');
    if (colon != host.npos) {
        if (srv || colon == 0 || !port_number(host.substr(colon + 1))) return false;
        host = host.substr(0, colon);
    }
    // MongoDB accepts local service names and percent-encoded Unix sockets.
    return mongo || hostname(host);
}

} // namespace

bool blank(std::string_view text) {
    return std::all_of(text.begin(), text.end(), [](unsigned char c) { return std::isspace(c); });
}

bool bind_address(std::string_view address) {
    return ip_literal(address, AF_INET6) || hostname(address);
}

bool mongo_uri(std::string_view uri) {
    bool srv = uri.starts_with("mongodb+srv://");
    if (!srv && !uri.starts_with("mongodb://")) return false;
    uri.remove_prefix(uri.find("://") + 3);
    auto hosts = uri.substr(0, uri.find_first_of("/?#"));
    // Userinfo can contain commas, so remove it before splitting a seed list.
    auto at = hosts.find('@');
    if (at != hosts.rfind('@')) return false;
    if (at != hosts.npos) hosts.remove_prefix(at + 1);
    while (true) {
        auto comma = hosts.find(',');
        if (!endpoint(hosts.substr(0, comma), true, srv)) return false;
        if (comma == hosts.npos) return true;
        if (srv) return false;
        hosts.remove_prefix(comma + 1);
    }
}

bool websocket_uri(std::string_view uri) {
    auto separator = uri.find("://");
    if (separator == uri.npos || uri.find('#') != uri.npos
        || std::any_of(uri.begin(), uri.end(), invalid_character)) return false;
    auto scheme = std::string(uri.substr(0, separator));
    for (auto& c : scheme) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    if (scheme != "ws" && scheme != "wss") return false;
    uri.remove_prefix(separator + 3);
    auto host = uri.substr(0, uri.find_first_of("/?"));
    auto at = host.find('@');
    if (at != host.rfind('@')) return false;
    if (at != host.npos) host.remove_prefix(at + 1);
    return endpoint(host, false, false);
}

} // namespace io::xiaohua::configuration::detail
