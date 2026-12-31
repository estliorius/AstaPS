#pragma once

#include <nlohmann/json.hpp>
#include <cstddef>
#include <filesystem>
#include <functional>
#include <string_view>

namespace io::xiaohua::tables {

// ZIP paths are relative to the archive or up to two enclosing directories.
// Invalid input, ambiguity or a breached limit throws std::invalid_argument.
nlohmann::json read(const std::filesystem::path& file, std::string_view entry = {},
                    std::size_t limit = 16U << 20);

// Stream TSV/TSJ rows in order. The callback gets the physical line number
// (starting at 1) and owns the row. Earlier callbacks cannot be rolled back
// if a later row or the archive fails validation.
using RowHandler = std::function<void(std::size_t, nlohmann::json)>;
void for_each_row(const std::filesystem::path& file, const RowHandler& consume,
                  std::string_view entry = {}, std::size_t limit = 16U << 20);

} // namespace io::xiaohua::tables
