#pragma once
#include <io/xiaohua/configuration/configuration.hpp>
#include <io/xiaohua/transport/listener.hpp>

namespace io::xiaohua::server {
struct Settings {
    configuration::Mode mode;
    std::filesystem::path database;
    std::optional<std::filesystem::path> rules;
    transport::Endpoint dispatch;
    transport::Endpoint game;
    std::chrono::milliseconds tick;
    std::chrono::seconds check_interval;
    std::chrono::hours session_lifetime;
    std::chrono::hours restart_interval;
    int max_players;
    bool metrics;
    bool registration;
    bool local_kcp;
    bool player_console;
    nlohmann::json regions;
    nlohmann::json discovery;
    bool has_game() const { return mode != configuration::Mode::DISPATCH_ONLY; }
    bool has_dispatch() const { return mode != configuration::Mode::GAME_ONLY; }
};

Settings settings(const std::filesystem::path& root, const nlohmann::json& config);
nlohmann::json load_rules(const Settings& settings);
} // namespace io::xiaohua::server
