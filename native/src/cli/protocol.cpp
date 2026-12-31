#include "operator.hpp"
#include <io/xiaohua/domain/values.hpp>
#include <io/xiaohua/protocol/registry.hpp>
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
} // namespace

nlohmann::json protocol_command(const std::vector<std::string>& words) {
    protocol::Registry registry;
    if (words[1] == "list") return registry.list();
    if (words[1] == "verify") {
        registry.verify_all();
        return {{"ok",true}, {"package","io.xiaohua.protocol"}, {"commands",registry.command_count()},
                {"files",registry.file_count()}};
    }
    std::string_view name = words[2];
    if (name.front() >= '0' && name.front() <= '9') {
        auto id = domain::identifier(name);
        if (id > UINT16_MAX || !registry.name(id)) throw domain::Error("UNKNOWN_OPCODE");
        name = *registry.name(id);
    }
    if (words[1] == "show") return registry.describe(name);
    constexpr auto limit = 2 * protocol::max_body_bytes + 2;
    const auto input = support::read_bounded(std::cin, limit);
    if (words[1] == "decode") return registry.decode(name, unhex(input));
    if (words[1] == "encode") return {{"hex",hex(registry.encode(name,support::document(input,limit)))}};
    throw UsageError{};
}
} // namespace io::xiaohua::cli
