#pragma once

#include <filesystem>
#include <optional>

#include <nlohmann/json.hpp>

namespace io::xiaohua::migration {

// Read an offline mongoexport directory. Omitting the destination validates the
// complete projection without opening a database. A destination must be new.
// Diagnostics contain fixed codes, collection names, line numbers and counts.
nlohmann::json import_records(const std::filesystem::path& directory,
                              std::optional<std::filesystem::path> destination = std::nullopt);

} // namespace io::xiaohua::migration
