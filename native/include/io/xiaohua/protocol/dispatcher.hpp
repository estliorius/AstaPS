#pragma once
#include <io/xiaohua/domain/players.hpp>
#include <io/xiaohua/protocol/frame.hpp>
#include <io/xiaohua/protocol/registry.hpp>

namespace io::xiaohua::domain { class Rooms; }

namespace io::xiaohua::social {
class Service;
}

namespace io::xiaohua::protocol {
class Connections;
struct Access;

struct Reply {
    Frame frame;
    std::optional<std::int64_t> revision;
};

// The caller authenticates the account before handing us any bytes. Never trust
// a target UID, sender or price asserted by a client.
class Dispatcher {
public:
    // All dependencies are borrowed. Omit the service to disable social packets.
    Dispatcher(const Registry& registry, domain::Players& players, social::Service* social = nullptr,
               Connections* connections = nullptr, domain::Rooms* rooms = nullptr)
        : registry_(registry), players_(players), social_(social), connections_(connections), rooms_(rooms) {}
    // A read-only manifest is available even before a database is created.
    static nlohmann::json catalog(const Registry& registry, bool include_social = true,
                                  bool include_connections = true, bool include_rooms = true);
    nlohmann::json supported() const;
    Reply dispatch(std::int32_t uid, const Frame& request, std::optional<std::int64_t> revision,
                   const Access* access = nullptr) const;

private:
    const Registry& registry_;
    domain::Players& players_;
    social::Service* social_;
    Connections* connections_;
    domain::Rooms* rooms_;
};
} // namespace io::xiaohua::protocol
