#include <io/xiaohua/protocol/frame.hpp>
#include <io/xiaohua/protocol/registry.hpp>
#include <stdexcept>

namespace io::xiaohua::protocol {
namespace {
constexpr std::uint16_t start_magic = 0x4567;
constexpr std::uint16_t end_magic = 0x89ab;
constexpr std::size_t overhead = 12;
constexpr std::size_t max_header_bytes = 4096;

void put(std::string& output, std::uint16_t value) {
    output.push_back(static_cast<char>(value >> 8));
    output.push_back(static_cast<char>(value & 0xff));
}

std::uint16_t get(std::string_view data, std::size_t position) {
    return static_cast<std::uint16_t>((static_cast<unsigned char>(data[position]) << 8) |
                                      static_cast<unsigned char>(data[position + 1]));
}

void check(std::uint16_t opcode, std::size_t header, std::size_t body) {
    if (!opcode || header > max_header_bytes || body > max_body_bytes) {
        throw std::invalid_argument("invalid packet limits");
    }
}
} // namespace

std::string Frame::serialize() const {
    check(opcode, header.size(), body.size());
    std::string result;
    result.reserve(overhead + header.size() + body.size());
    put(result, start_magic);
    put(result, opcode);
    put(result, static_cast<std::uint16_t>(header.size()));
    put(result, static_cast<std::uint16_t>(body.size() >> 16));
    put(result, static_cast<std::uint16_t>(body.size()));
    result += header;
    result += body;
    put(result, end_magic);
    return result;
}

Frame Frame::parse(std::string_view bytes) {
    if (bytes.size() < overhead || get(bytes, 0) != start_magic || get(bytes, bytes.size() - 2) != end_magic) {
        throw std::invalid_argument("invalid packet boundary");
    }
    const auto opcode = get(bytes, 2);
    const auto header = get(bytes, 4);
    const auto body = (static_cast<std::uint32_t>(get(bytes, 6)) << 16) | get(bytes, 8);
    check(opcode, header, body);
    if (bytes.size() != overhead + header + body) throw std::invalid_argument("invalid packet length");
    return {opcode, std::string(bytes.substr(10, header)), std::string(bytes.substr(10 + header, body))};
}
} // namespace io::xiaohua::protocol
