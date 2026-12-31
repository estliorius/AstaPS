#pragma once

#include <nlohmann/json.hpp>
#include <filesystem>
#include <istream>
#include <string_view>

namespace io::xiaohua::support {
// JSON entering from the network, terminal, rule directory or database has one meaning.
// Duplicate keys, excessive depth, oversize documents and invalid UTF-8 fail early.
nlohmann::json document(std::string_view bytes, std::size_t limit = 65536, int max_depth = 48);
std::string read_bounded(std::istream& stream, std::size_t limit);
nlohmann::json read_file(const std::filesystem::path& path, std::size_t limit = 4U << 20);
} // namespace io::xiaohua::support
