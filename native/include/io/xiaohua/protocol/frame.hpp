#pragma once

#include <cstdint>
#include <string>
#include <string_view>

namespace io::xiaohua::protocol {

// The fixed header contains big-endian magic, opcode, header size and body size.
// Header and body are independent protobuf messages. A frame carries no identity.
struct Frame {
    std::uint16_t opcode;
    std::string header;
    std::string body;

    [[nodiscard]] std::string serialize() const;
    [[nodiscard]] static Frame parse(std::string_view bytes);
};
} // namespace io::xiaohua::protocol
