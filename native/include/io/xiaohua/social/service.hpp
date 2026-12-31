#pragma once

#include <cstdint>
#include <filesystem>
#include <memory>
#include <string_view>

#include <nlohmann/json.hpp>

namespace io::xiaohua::social {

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
    nlohmann::json execute(std::int32_t uid, std::string_view action, const nlohmann::json& args);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace io::xiaohua::social
