#pragma once

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

#include <nlohmann/json.hpp>

namespace io::xiaohua::configuration {

inline constexpr int current_version = 18;

enum class Mode { HYBRID, GAME_ONLY, DISPATCH_ONLY };

// CLI names are case-insensitive. The persisted runMode uses the canonical spelling.
[[nodiscard]] std::optional<Mode> parse_mode(std::string_view name);
[[nodiscard]] std::string_view mode_name(Mode mode);

// Atomically publish a new, private configuration. Never replace an existing entry,
// even a dangling symlink. Returns a redacted report suitable for --json.
[[nodiscard]] nlohmann::json initialize(const std::filesystem::path& target, Mode mode = Mode::HYBRID);

// Publish operator-editable rules and a loopback config within a fresh demo directory.
[[nodiscard]] nlohmann::json initialize_example(const std::filesystem::path& directory,
                                                 const nlohmann::json& rules);

// Convert a legacy deployment to a new loopback-only native configuration.
// Never migrate the source in place or replace an existing destination.
[[nodiscard]] nlohmann::json convert(const std::filesystem::path& source,
                                     const std::filesystem::path& target,
                                     std::optional<Mode> override_mode = std::nullopt);

// Read an existing file, filling missing defaults. Only old versions are migrated
// on disk. The mode override is applied in memory after migration. Throws on invalid
// input. The returned document includes credentials and must not be logged.
[[nodiscard]] nlohmann::json load(const std::filesystem::path& target,
                                  std::optional<Mode> override_mode = std::nullopt);

// For server and operator commands. Reject foreign configurations before
// migration, so startup can never write to the legacy deployment file.
[[nodiscard]] nlohmann::json load_native(const std::filesystem::path& target,
                                         std::optional<Mode> override_mode = std::nullopt);

// Same checks and defaults as load_native, without publishing a migration.
[[nodiscard]] nlohmann::json preview_native(const std::filesystem::path& target,
                                            std::optional<Mode> override_mode = std::nullopt);

// Inspection never migrates, creates files, opens sockets or connects to a database.
// Relative config and resource paths are resolved against root.
[[nodiscard]] nlohmann::json inspect(const std::filesystem::path& root,
                                     const std::filesystem::path& config,
                                     std::optional<Mode> override_mode, bool doctor);

// Takes a resolved directory or ZIP path. Returns {ok, findings}.
[[nodiscard]] nlohmann::json inspect_resources(const std::filesystem::path& path);

// Format any of the above *reports* for the terminal, including the final newline.
[[nodiscard]] std::string format_report(const nlohmann::json& report);

} // namespace io::xiaohua::configuration
