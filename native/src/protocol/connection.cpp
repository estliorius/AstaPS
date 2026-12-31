#include <io/xiaohua/protocol/connection.hpp>
#include <io/xiaohua/domain/rule_data.hpp>
#include "handlers.hpp"

#include <openssl/evp.h>
#include <openssl/rand.h>

#include <algorithm>
#include <array>
#include <map>
#include <mutex>

namespace io::xiaohua::protocol {
namespace {
using namespace std::chrono_literals;
using domain::Error;
using domain::Json;
using domain::identifier;
using domain::positive;
using namespace std::string_view_literals;
using Clock = Connections::Clock;
using Fingerprint = std::array<unsigned char, 32>;

constexpr auto idle = 5min;
constexpr ConnectionRoute routes[] = {
    {"PlayerLoginReq", "PlayerLoginRsp"},
    {"EnterSceneReadyReq", "EnterSceneReadyRsp"},
    {"SceneInitFinishReq", "SceneInitFinishRsp"},
    {"EnterSceneDoneReq", "EnterSceneDoneRsp"},
    {"PostEnterSceneReq", "PostEnterSceneRsp"},
    {"PlayerSetPauseReq", "PlayerSetPauseRsp"},
};

constexpr std::array phases{"connected"sv, "loading"sv, "preparing"sv, "initialized"sv, "entered"sv, "ready"sv};
static_assert(phases.size() == std::size(routes));

Fingerprint fingerprint(Access session) {
    if (session.uid <= 0 || session.account <= 0 || session.token.size() != 64) throw Error("SESSION_REQUIRED");
    Fingerprint result{};
    unsigned length = 0;
    if (EVP_Digest(session.token.data(), session.token.size(), result.data(), &length, EVP_sha256(), nullptr) != 1
        || length != result.size()) throw std::runtime_error("Session binding unavailable");
    return result;
}

std::uint32_t transition_id(std::uint32_t previous) {
    std::uint32_t id{};
    do {
        if (RAND_bytes(reinterpret_cast<unsigned char*>(&id), static_cast<int>(sizeof id)) != 1)
            throw std::runtime_error("Scene identifier unavailable");
    } while (!id || id == previous);
    return id;
}

struct Link {
    Fingerprint owner;
    std::string edition, region;
    Clock::time_point seen;
    std::uint32_t scene_token;
    bool reconnect;
    std::size_t phase = 0;
    bool paused = false;

    Json info() const {
        Json result{{"edition", edition}, {"region", region}, {"version", "7.3.0"},
                    {"phase", phases.at(phase)}, {"paused", paused}, {"reconnect", reconnect},
                    {"enterSceneToken", scene_token}, {"idleSeconds", std::chrono::seconds(idle).count()}};
        if (phase + 1 < phases.size()) result["next"] = routes[phase].request;
        return result;
    }

    Json apply(Access session, std::string_view request, const Json& input) {
        if (request == "PlayerSetPauseReq") {
            if (phase + 1 != phases.size()) throw Error("SCENE_NOT_READY");
            paused = input.value("is_paused", false);
            return Json::object();
        }
        const auto route = std::ranges::find(routes, request, &ConnectionRoute::request);
        if (route == std::end(routes)) throw Error("UNSUPPORTED_PACKET");
        const auto index = static_cast<std::size_t>(route - routes);
        // Retrying only the latest successful step is idempotent. Do not skip
        // steps or rewind an established connection on a late request.
        if (phase != index && phase != index + 1) throw Error("CONNECTION_SEQUENCE");
        Json out = Json::object();
        if (index == 0) {
            // Raw passwords and SDK tokens do not belong to this interface.
            domain::rule_data::fields(input, {"client_version"},
                {"account_uid", "target_uid", "language_type", "platform_type", "platform"});
            if (input.at("client_version") != "7.3.0") throw Error("CLIENT_VERSION_MISMATCH");
            if ((input.contains("account_uid") && input.at("account_uid") != std::to_string(session.account)) ||
                (input.contains("target_uid") && input.at("target_uid") != session.uid)) throw Error("UID_MISMATCH");
            out = {{"game_biz", "io.xiaohua.astaps"}, {"target_uid", session.uid}, {"is_relogin", reconnect},
                   {"platform_type", input.value("platform_type", 0U)}};
        } else {
            if (input.value("enter_scene_token", 0U) != scene_token) throw Error("STALE_SCENE");
            out = {{"enter_scene_token", scene_token}};
        }
        phase = index + 1;
        return out;
    }
};
} // namespace

std::span<const ConnectionRoute> connection_routes() { return routes; }

struct Connections::Impl {
    const Json discovery;
    const std::size_t capacity;
    std::mutex lock;
    std::map<std::int32_t, Link> links;
    Impl(Json config, std::size_t limit) : discovery(std::move(config)), capacity(limit) {}

    void prune(Clock::time_point now) {
        std::erase_if(links, [&](const auto& entry) { return now - entry.second.seen >= idle; });
    }

    Link& lookup(Access session, Clock::time_point now) {
        auto it = links.find(session.uid);
        if (it == links.end() || it->second.owner != fingerprint(session)) throw Error("CONNECTION_REQUIRED");
        auto& link = it->second;
        if (now - link.seen >= idle) {
            links.erase(it);
            throw Error("CONNECTION_REQUIRED");
        }
        return link;
    }
};

Connections::Connections(Json discovery, std::size_t capacity)
    : impl_(std::make_unique<Impl>(std::move(discovery), capacity)) {}
Connections::~Connections() = default;

Connections::Json Connections::begin(Access session, const Json& options, Clock::time_point now) {
    domain::rule_data::fields(options, {"edition", "region", "version"}, {"restart"});
    const auto& editions = impl_->discovery.at("editions");
    const auto edition = domain::text(options.at("edition"), 8);
    const auto region = domain::text(options.at("region"), 128);
    const bool restart = options.value("restart", false);
    if (options.at("version") != impl_->discovery.at("version")) throw Error("CLIENT_VERSION_MISMATCH");
    if (!editions.contains(edition)) throw Error("UNKNOWN_EDITION");
    const auto& regions = editions.at(edition);
    if (std::ranges::none_of(regions, [&](const auto& r) { return r.at("name") == region; }))
        throw Error("REGION_UNAVAILABLE");
    const auto owner = fingerprint(session);
    std::lock_guard guard(impl_->lock);
    auto& links = impl_->links;
    auto it = links.find(session.uid);
    bool reconnect = false;
    std::uint32_t previous{};
    if (it != links.end()) {
        auto& old = it->second;
        previous = old.scene_token;
        // Expiry has the same meaning before and after the periodic purge.
        reconnect = old.owner == owner && now - old.seen < idle;
        if (reconnect && !restart) {
            if (old.edition != edition || old.region != region) throw Error("CONNECTION_IN_USE");
            old.seen = now;
            return old.info();
        }
    } else if (links.size() >= impl_->capacity) {
        impl_->prune(now);
        if (links.size() >= impl_->capacity) throw storage::CapacityReached("Connection limit reached");
    }
    Link link{owner, edition, region, now, transition_id(previous), reconnect};
    return links.insert_or_assign(session.uid, std::move(link)).first->second.info();
}

Connections::Json Connections::status(Access session, Clock::time_point now) {
    std::lock_guard guard(impl_->lock);
    auto& link = impl_->lookup(session, now);
    link.seen = now;
    return link.info();
}

void Connections::close(Access session) {
    const auto owner = fingerprint(session);
    std::lock_guard guard(impl_->lock);
    auto it = impl_->links.find(session.uid);
    if (it != impl_->links.end() && it->second.owner == owner) impl_->links.erase(it);
}

void Connections::purge(Clock::time_point now) {
    std::lock_guard guard(impl_->lock);
    impl_->prune(now);
}

Frame Connections::answer(const Registry& schema, Access session, const ConnectionRoute& route,
                          const Json& input, std::string header, Clock::time_point now) {
    std::lock_guard guard(impl_->lock);
    auto& link = impl_->lookup(session, now);
    auto next = link;
    const auto body = next.apply(session, route.request, input);
    const auto opcode = schema.id(route.response);
    if (!opcode) throw Error("UNSUPPORTED_PACKET");
    Frame reply{*opcode, std::move(header), schema.encode(route.response, body)};
    next.seen = now;
    link = std::move(next);
    return reply;
}
} // namespace io::xiaohua::protocol
