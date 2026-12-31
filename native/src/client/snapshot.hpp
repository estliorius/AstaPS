#pragma once
#include "play.hpp"
#include <io/xiaohua/protocol/frame.hpp>

#include <charconv>

namespace io::xiaohua::client::detail {
// Both snapshot routes send a concatenation of fixed-header frames. Check
// each length before taking a slice, and require one header for the batch.
class SnapshotReader {
    const protocol::Registry& schema_;
    std::string_view bytes_;
    std::string header_, stamp_;
public:
    SnapshotReader(const protocol::Registry& schema, std::string_view wire) : schema_(schema), bytes_(wire) {
        require(bytes_.size() <= 4 * protocol::max_body_bytes, "SNAPSHOT_TOO_LARGE");
    }

    bool empty() const { return bytes_.empty(); }
    const std::string& stamp() const { return stamp_; }

    nlohmann::json read(std::string_view name) {
        require(bytes_.size() >= 12, "INCOMPLETE_SNAPSHOT");
        auto word = [&](std::size_t pos) -> std::uint64_t {
            return (static_cast<unsigned char>(bytes_[pos]) << 8) | static_cast<unsigned char>(bytes_[pos + 1]);
        };
        const auto length = 12 + word(4) + (word(6) << 16) + word(8);
        require(length <= bytes_.size(), "INCOMPLETE_SNAPSHOT");
        const auto size = static_cast<std::size_t>(length);
        const auto frame = protocol::Frame::parse(bytes_.substr(0, size));
        bytes_.remove_prefix(size);
        require(frame.opcode == schema_.id(name), "UNEXPECTED_NOTIFICATION");
        if (header_.empty()) {
            header_ = frame.header;
            const auto head = schema_.decode("PacketHead", header_);
            require(head.contains("sent_ms") && head.at("sent_ms").is_string(), "INVALID_SNAPSHOT_TIME");
            stamp_ = head.at("sent_ms").get<std::string>();
            std::uint64_t millis{};
            const auto end = stamp_.data() + stamp_.size();
            const auto [ptr, ec] = std::from_chars(stamp_.data(), end, millis);
            require(ec == std::errc{} && ptr == end && millis && stamp_.front() != '0', "INVALID_SNAPSHOT_TIME");
        } else {
            require(header_ == frame.header, "INCONSISTENT_SNAPSHOT");
        }
        return schema_.decode(name, frame.body);
    }
};
} // namespace io::xiaohua::client::detail
