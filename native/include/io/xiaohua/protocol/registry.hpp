#pragma once

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <nlohmann/json.hpp>

namespace io::xiaohua::protocol {

inline constexpr std::size_t max_body_bytes = 1U << 20;

// Stateless and safe to share between request threads. Type names are short
// names within io.xiaohua.protocol. Fields use the protobuf JSON mapping.
class Registry {
public:
    Registry();
    ~Registry();
    Registry(const Registry&) = delete;
    Registry& operator=(const Registry&) = delete;

    std::size_t file_count() const noexcept;
    std::size_t command_count() const noexcept;
    std::optional<std::uint16_t> id(std::string_view type) const;
    std::optional<std::string_view> name(std::uint16_t opcode) const;
    nlohmann::json list() const;
    nlohmann::json describe(std::string_view type) const;
    std::string encode(std::string_view type, const nlohmann::json& document) const;
    nlohmann::json decode(std::string_view type, std::string_view wire) const;
    void verify_all() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
} // namespace io::xiaohua::protocol
