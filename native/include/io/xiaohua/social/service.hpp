#pragma once

#include <array>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <span>
#include <string_view>

#include <nlohmann/json.hpp>

namespace io::xiaohua::social {

// Ephemeral input only. Never project a connection fingerprint in an API response.
struct Presence {
    std::int32_t uid;
    std::array<unsigned char, 32> digest;
};
inline constexpr std::size_t page_size = 50;

// Thread-safe. Open after storage::Repository has initialized the same file.
// Both operations require the UID from a session authenticated by the caller.
// Request parameters identify only the other participant.
class Service {
public:
    explicit Service(const std::filesystem::path& existing_database);
    ~Service();

    Service(const Service&) = delete;
    Service& operator=(const Service&) = delete;

    nlohmann::json view(std::int32_t uid) const;
    nlohmann::json online(const Presence& viewer, std::span<const Presence> candidates) const;
    nlohmann::json execute(std::int32_t uid, std::string_view action, const nlohmann::json& args);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace io::xiaohua::social
