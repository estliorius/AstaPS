#pragma once

#include <filesystem>
#include <optional>
#include <string>

#include <nlohmann/json.hpp>

namespace io::xiaohua::migration {

// Validate an operator mapping before selecting any optional Mongo collections.
// On failure, return a stable diagnostic code without exposing the input.
std::optional<std::string> progress_map_error(const nlohmann::json& mapping, const nlohmann::json& rules);

// Read an offline mongoexport directory. Omitting the destination validates the
// complete projection without opening a database. A destination must be new.
// Only a supplied equipment.types mapping enables equipment projection.
// A fifth, sensitive mail.jsonl file is accepted only by explicit opt-in.
// Goal migration additionally requires an explicit progress-map.json and world rules.
// Diagnostics contain fixed codes, collection names, line numbers and counts.
nlohmann::json import_records(const std::filesystem::path& directory,
                              std::optional<std::filesystem::path> destination = std::nullopt,
                              const nlohmann::json& rules = nlohmann::json::object(),
                              bool include_mail = false, bool include_progress = false);

} // namespace io::xiaohua::migration
