#pragma once

#include <cstdint>
#include <span>
#include <string_view>

namespace io::xiaohua::protocol::schema {
struct Command {
    std::uint16_t id;
    std::string_view name;
};

std::span<const Command> commands();
std::span<const unsigned char> compressed();
std::size_t original_size();
} // namespace io::xiaohua::protocol::schema
