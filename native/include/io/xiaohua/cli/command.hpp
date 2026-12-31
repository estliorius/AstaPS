#pragma once
#include <io/xiaohua/configuration/configuration.hpp>
#include <vector>

namespace io::xiaohua::cli {

enum class Action { serve, help, version, initialize, convert, doctor, plan, command };

struct Options {
    Action action = Action::serve;
    std::filesystem::path root = ".";
    std::filesystem::path config = "config.json";
    std::filesystem::path source;
    std::filesystem::path ca_file;
    std::string game_host;
    std::optional<configuration::Mode> mode;
    bool explicit_config = false;
    bool json = false;
    bool metrics = false;
    bool include_mail = false;
    bool include_progress = false;
    std::vector<std::string> words;
};

struct UsageError {};
Options parse(const std::vector<std::string>& args);
int execute(const Options& options);
int entry(const std::vector<std::string>& args);
} // namespace io::xiaohua::cli
