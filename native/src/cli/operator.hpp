#pragma once
#include <io/xiaohua/cli/command.hpp>
#include <io/xiaohua/server/settings.hpp>

namespace io::xiaohua::cli {
nlohmann::json client_command(const std::vector<std::string>& words);
nlohmann::json create_demo(const Options& options);
nlohmann::json operate(const Options& options, const server::Settings& settings);
nlohmann::json protocol_command(const std::vector<std::string>& words);
} // namespace io::xiaohua::cli
