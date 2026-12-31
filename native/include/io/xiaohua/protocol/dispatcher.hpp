#pragma once
#include <io/xiaohua/domain/players.hpp>
#include <io/xiaohua/protocol/frame.hpp>
#include <io/xiaohua/protocol/registry.hpp>

namespace io::xiaohua::protocol {
struct Reply {
    Frame frame;
    std::optional<std::int64_t> revision;
};

// The caller authenticates the account before handing us any bytes. Never trust
// a target UID, sender or price asserted by a client.
class Dispatcher {
public:
    Dispatcher(const Registry& registry, domain::Players& players)
        : registry_(registry), players_(players) {}
    nlohmann::json supported() const;
    Reply dispatch(std::int32_t uid, const Frame& request, std::optional<std::int64_t> revision) const;

private:
    const Registry& registry_;
    domain::Players& players_;
};
} // namespace io::xiaohua::protocol
