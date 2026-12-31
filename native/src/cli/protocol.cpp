#include "operator.hpp"
#include <io/xiaohua/domain/rule_data.hpp>
#include <io/xiaohua/protocol/registry.hpp>
#include <io/xiaohua/protocol/dispatcher.hpp>
#include <io/xiaohua/protocol/frame.hpp>
#include <io/xiaohua/kcp/local.hpp>
#include <io/xiaohua/support/json.hpp>
#include <iostream>

namespace io::xiaohua::cli {
namespace {
std::string hex(std::string_view data) {
    constexpr std::string_view digits = "0123456789abcdef";
    std::string bytes;
    bytes.reserve(data.size() * 2);
    for (unsigned char c : data) {
        bytes.push_back(digits[c >> 4]);
        bytes.push_back(digits[c & 15]);
    }
    return bytes;
}

std::string unhex(std::string_view data) {
    auto digit = [](char c) -> int {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        if (c >= 'A' && c <= 'F') return c - 'A' + 10;
        throw std::invalid_argument("invalid hexadecimal input");
    };
    while (data.ends_with('\n') || data.ends_with('\r')) data.remove_suffix(1);
    if (data.size() % 2 != 0) throw std::invalid_argument("odd hexadecimal length");
    std::string decoded;
    decoded.reserve(data.size() / 2);
    for (std::size_t i = 0; i < data.size(); i += 2) decoded.push_back(static_cast<char>(digit(data[i])*16+digit(data[i+1])));
    return decoded;
}
nlohmann::json packet_result(const kcp::Response& response) {
    nlohmann::json result{{"status",response.status},{"ok",response.status == 200}};
    if (response.status != 200) result["error"] = response.body;
    else {
        (void)protocol::Frame::parse(response.body);
        result["hex"] = hex(response.body);
        if (response.revision) result["version"] = *response.revision;
    }
    return result;
}

nlohmann::json stream(int port) {
    constexpr auto limit = (8U << 20) + 16384;
    auto data = support::document(support::read_bounded(std::cin, limit), limit);
    domain::rule_data::fields(data, {"token","packets"});
    const auto& list = data.at("packets");
    if (!list.is_array() || list.empty() || list.size() > 32) throw UsageError{};
    const auto& token = data.at("token").get_ref<const std::string&>();
    std::vector<kcp::Request> batch;
    for (const auto& entry : list) {
        domain::rule_data::fields(entry, {"hex"}, {"version"});
        kcp::Request request{token, {}, unhex(entry.at("hex").get_ref<const std::string&>())};
        (void)protocol::Frame::parse(request.frame);
        if (entry.contains("version")) request.revision = domain::number(entry.at("version"), 0, INT64_MAX - 1);
        batch.push_back(std::move(request));
    }
    const auto replies = kcp::exchange_many(port, batch);
    nlohmann::json results = nlohmann::json::array();
    for (const auto& reply : replies) results.push_back(packet_result(reply));
    return {{"ok", replies.size() == batch.size() && replies.back().status == 200}, {"responses", std::move(results)}};
}
} // namespace

nlohmann::json protocol_command(const std::vector<std::string>& words) {
    protocol::Registry registry;
    if (words.front() == "kcp-stream") return stream(domain::identifier(words.at(1)));
    if (words.front() == "kcp-ping" || words.front() == "kcp-packet") {
        int port = words.size() == 2 ? domain::identifier(words[1]) : 22101;
        if (port > 65535) throw UsageError{};
        kcp::Request request;
        const bool ping = words.front() == "kcp-ping";
        if (ping) {
            std::array<char, 68> token{};
            if (!std::cin.getline(token.data(), token.size())) throw UsageError{};
            request.token = token.data();
            if (request.token.ends_with('\r')) request.token.pop_back();
            request.frame = protocol::Frame{registry.id("PingReq").value(), {},
                registry.encode("PingReq", {{"seq", 1}})}.serialize();
        } else {
            constexpr auto limit = (2U << 20) + 16384;
            const auto data = support::document(support::read_bounded(std::cin, limit), limit);
            request.token = data.at("token").get<std::string>();
            request.frame = unhex(data.at("hex").get<std::string>());
            if (data.contains("version")) request.revision = domain::number(data.at("version"),0,INT64_MAX - 1);
        }
        auto response = kcp::exchange(port, request);
        if (ping && response.status == 200) {
            const auto reply = protocol::Frame::parse(response.body);
            if (registry.id("PingRsp") != reply.opcode || registry.decode("PingRsp", reply.body).at("seq") != 1)
                throw domain::Error("INVALID_PING_RESPONSE");
        }
        return packet_result(response);
    }
    if (words[1] == "list") return registry.list();
    if (words[1] == "handlers") return protocol::Dispatcher::catalog(registry);
    if (words[1] == "verify") {
        registry.verify_all();
        return {{"ok",true}, {"package","io.xiaohua.protocol"}, {"commands",registry.command_count()},
                {"files",registry.file_count()}, {"handlers",protocol::Dispatcher::catalog(registry).size()}};
    }
    std::string_view name = words[2];
    if (name.front() >= '0' && name.front() <= '9') {
        auto id = domain::identifier(name);
        if (id > UINT16_MAX) throw domain::Error("UNKNOWN_OPCODE");
        const auto resolved = registry.name(static_cast<std::uint16_t>(id));
        if (!resolved) throw domain::Error("UNKNOWN_OPCODE");
        name = *resolved;
    }
    if (words[1] == "show") return registry.describe(name);
    constexpr auto limit = 2 * protocol::max_body_bytes + 2;
    const auto input = support::read_bounded(std::cin, limit);
    if (words[1] == "decode") return registry.decode(name, unhex(input));
    if (words[1] == "encode") return {{"hex",hex(registry.encode(name,support::document(input,limit)))}};
    throw UsageError{};
}
} // namespace io::xiaohua::cli
