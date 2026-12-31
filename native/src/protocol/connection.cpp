#include <io/xiaohua/protocol/connection.hpp>
#include <io/xiaohua/domain/rule_data.hpp>
#include <io/xiaohua/social/service.hpp>
#include "handlers.hpp"

#include "local_entry.hpp"
#include <openssl/rand.h>

#include <algorithm>
#include <array>
#include <map>
#include <mutex>
#include <vector>

namespace io::xiaohua::protocol {
namespace {
using namespace std::chrono_literals;
using domain::Error;
using domain::Json;
using domain::identifier;
using domain::positive;
using namespace std::string_view_literals;
using Clock = Connections::Clock;
using entry::Fingerprint;

constexpr auto idle = 5min;
constexpr ConnectionRoute routes[] = {
    {"PlayerLoginReq", "PlayerLoginRsp"},
    {"EnterSceneReadyReq", "EnterSceneReadyRsp"},
    {"SceneInitFinishReq", "SceneInitFinishRsp"},
    {"EnterSceneDoneReq", "EnterSceneDoneRsp"},
    {"PostEnterSceneReq", "PostEnterSceneRsp"},
    {"PlayerSetPauseReq", "PlayerSetPauseRsp"},
    {"GetOnlinePlayerListReq", "GetOnlinePlayerListRsp"},
    {"GetPlayerTokenReq", "GetPlayerTokenRsp"},
};

constexpr std::array phases{"connected"sv, "loading"sv, "preparing"sv, "initialized"sv, "entered"sv, "ready"sv};
static_assert(phases.size() + 2 == std::size(routes));

Fingerprint fingerprint(Access session) {
    if (session.uid <= 0 || session.account <= 0 || session.token.size() != 64) throw Error("SESSION_REQUIRED");
    return entry::digest(session.token);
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
    bool visible = false;
    std::optional<entry::Ticket> ticket{};

    bool ready() const { return phase + 1 == phases.size(); }

    void prepare_web(Access session, Clock::time_point now) {
        // A web session runs the same ordered transitions. No client-supplied
        // UID, session token or phase is accepted in the JSON entry request.
        while (!ready()) {
            const Json body = phase == 0 ? Json{{"client_version", "7.3.0"}, {"target_uid", session.uid}}
                                         : Json{{"enter_scene_token", scene_token}};
            apply(session, routes[phase].request, body, now);
        }
    }

    Json info() const {
        Json result{{"edition", edition}, {"region", region}, {"version", "7.3.0"},
                    {"phase", phases.at(phase)}, {"paused", paused}, {"reconnect", reconnect}, {"visible", visible},
                    {"enterSceneToken", scene_token}, {"idleSeconds", std::chrono::seconds(idle).count()}};
        if (phase == 0 && ticket) result["ticketRequired"] = true;
        if (phase + 1 < phases.size()) result["next"] = routes[phase].request;
        return result;
    }

    Json apply(Access session, std::string_view request, const Json& input, Clock::time_point now) {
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
                {"account_uid", "target_uid", "language_type", "platform_type", "platform", "token"});
            if (ticket) ticket->verify(input, now);
            else if (input.contains("token")) throw Error("INVALID_FIELDS");
            if (input.at("client_version") != "7.3.0") throw Error("CLIENT_VERSION_MISMATCH");
            if ((input.contains("account_uid") && input.at("account_uid") != std::to_string(session.account)) ||
                (input.contains("target_uid") && input.at("target_uid") != session.uid)) throw Error("UID_MISMATCH");
            out = {{"game_biz", "io.xiaohua.astaps"}, {"target_uid", session.uid}, {"is_relogin", reconnect},
                   {"platform_type", input.value("platform_type", 0U)}};
        } else {
            if (input.value("enter_scene_token", 0U) != scene_token) throw Error("STALE_SCENE");
            // The immediately preceding login is retryable until the first
            // scene step. Then forget its proof and reject all old logins.
            ticket.reset();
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
    const CurrentSession current;
    // Serialize opening and closing the same UID, without holding the shared
    // links mutex while waiting on another node's database transaction.
    std::array<std::mutex, 64> opening;
    std::mutex lock;
    std::map<std::int32_t, Link> links;
    Impl(Json config, std::size_t limit, CurrentSession verify)
        : discovery(std::move(config)), capacity(limit), current(std::move(verify)) {}

    std::mutex& gate(Access session) {
        return opening[static_cast<std::uint32_t>(session.uid) % opening.size()];
    }

    // A successful transport check can predate a newer login. Recheck only
    // for entry operations, and retain this gate until publication. Readers,
    // heartbeats and scene transitions take only lock, never the gate.
    std::unique_lock<std::mutex> admit(Access session) {
        std::unique_lock admission(gate(session));
        if (current && !current(session)) throw Error("SESSION_REQUIRED");
        return admission;
    }

    void prune(Clock::time_point now) {
        std::erase_if(links, [&](const auto& entry) { return now - entry.second.seen >= idle; });
    }

    // Under the caller's lock, construct a proposed connection without publishing
    // it. Failed validation, web steps and response encoding cannot replace it.
    Link prepare(Access session, const Json& options, Clock::time_point now) {
        domain::rule_data::fields(options, {"edition", "region", "version"}, {"restart"});
        const auto& editions = discovery.at("editions");
        const auto edition = domain::text(options.at("edition"), 8);
        const auto region = domain::text(options.at("region"), 128);
        if (options.contains("restart") && !options.at("restart").is_boolean()) throw Error("INVALID_FIELDS");
        const bool restart = options.value("restart", false);
        if (options.at("version") != discovery.at("version")) throw Error("CLIENT_VERSION_MISMATCH");
        if (!editions.contains(edition)) throw Error("UNKNOWN_EDITION");
        const auto& regions = editions.at(edition);
        if (std::ranges::none_of(regions, [&](const auto& r) { return r.at("name") == region; }))
            throw Error("REGION_UNAVAILABLE");
        const auto owner = fingerprint(session);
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
                auto resumed = old;
                resumed.seen = std::max(now, old.seen);
                return resumed;
            }
        } else if (links.size() >= capacity) {
            prune(now);
            if (links.size() >= capacity) throw storage::CapacityReached("Connection limit reached");
        }
        return Link{owner, edition, region, now, transition_id(previous), reconnect};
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
    : Connections(std::move(discovery), CurrentSession{}, capacity) {}
Connections::Connections(Json discovery, CurrentSession current, std::size_t capacity)
    : impl_(std::make_unique<Impl>(std::move(discovery), capacity, std::move(current))) {}
Connections::~Connections() = default;

Connections::Json Connections::begin(Access session, const Json& options, Clock::time_point now) {
    return open(session, options, now, false);
}

Connections::Json Connections::web(Access session, const Json& options, Clock::time_point now) {
    return open(session, options, now, true);
}

Connections::Json Connections::open(Access session, const Json& options, Clock::time_point now, bool web) {
    auto admission = impl_->admit(session);
    std::lock_guard guard(impl_->lock);
    auto link = impl_->prepare(session, options, now);
    if (web) link.prepare_web(session, now);
    return impl_->links.insert_or_assign(session.uid, std::move(link)).first->second.info();
}

void Connections::touch(Access session, Clock::time_point now) {
    const auto owner = fingerprint(session);
    std::lock_guard guard(impl_->lock);
    auto it = impl_->links.find(session.uid);
    if (it == impl_->links.end() || it->second.owner != owner) return;
    auto& link = it->second;
    if (now - link.seen >= idle) impl_->links.erase(it);
    else if (link.ready()) link.seen = std::max(now, link.seen);
}

Connections::Json Connections::visibility(Access session, const Json& options, Clock::time_point now) {
    domain::rule_data::fields(options, {"visible"});
    if (!options.at("visible").is_boolean()) throw Error("INVALID_FIELDS");
    std::lock_guard guard(impl_->lock);
    auto& link = impl_->lookup(session, now);
    if (!link.ready()) throw Error("SCENE_NOT_READY");
    link.visible = options.at("visible").get<bool>();
    link.seen = std::max(now, link.seen);
    return link.info();
}

Connections::Json Connections::online(Access session, const social::Service& service, std::int32_t after,
                                      Clock::time_point now) {
    if (after < 0) throw Error("INVALID_CURSOR");
    std::vector<social::Presence> candidates;
    const auto eligible = [&](const Link& viewer, const Link& peer) {
        return peer.visible && peer.ready() && now - peer.seen < idle &&
               peer.edition == viewer.edition && peer.region == viewer.region;
    };
    std::uint32_t scene;
    {
        std::lock_guard guard(impl_->lock);
        auto& viewer = impl_->lookup(session, now);
        if (!viewer.ready()) throw Error("SCENE_NOT_READY");
        viewer.seen = std::max(now, viewer.seen);
        scene = viewer.scene_token;
        candidates.reserve(impl_->links.size());
        for (auto it = impl_->links.upper_bound(after); it != impl_->links.end(); ++it) {
            if (it->first != session.uid && eligible(viewer, it->second))
                candidates.push_back({it->first, it->second.owner});
        }
    }
    // Never hold the connection lock over SQLite, including when another
    // process is writing. A link may have opted out while the query ran.
    auto rows = service.online({session.uid, fingerprint(session)}, candidates);
    Json result;
    {
        std::lock_guard guard(impl_->lock);
        const auto& viewer = impl_->lookup(session, now);
        if (!viewer.ready() || viewer.scene_token != scene) throw Error("STALE_SCENE");
        result = {{"edition", viewer.edition}, {"region", viewer.region}, {"visible", viewer.visible}};
        const auto removed = std::remove_if(rows.begin(), rows.end(), [&](const Json& row) {
            const auto uid = positive(row.at("uid"));
            const auto before = std::ranges::lower_bound(candidates, uid, {}, &social::Presence::uid);
            const auto live = impl_->links.find(uid);
            return before == candidates.end() || before->uid != uid || live == impl_->links.end() ||
                   before->digest != live->second.owner || !eligible(viewer, live->second);
        });
        rows.erase(removed, rows.end());
    }
    if (rows.size() > social::page_size) {
        rows.erase(social::page_size);
        result["next"] = rows.back().at("uid");
    }
    result["players"] = std::move(rows);
    return result;
}

Connections::Json Connections::status(Access session, Clock::time_point now) {
    std::lock_guard guard(impl_->lock);
    auto& link = impl_->lookup(session, now);
    link.seen = std::max(now, link.seen);
    return link.info();
}

void Connections::close(Access session) {
    const auto owner = fingerprint(session);
    // Logout may have revoked the session already. Order it after an open
    // in progress, then remove only the matching owner, without revalidating.
    std::lock_guard admission(impl_->gate(session));
    std::lock_guard guard(impl_->lock);
    auto it = impl_->links.find(session.uid);
    if (it != impl_->links.end() && it->second.owner == owner) impl_->links.erase(it);
}

void Connections::purge(Clock::time_point now) {
    std::lock_guard guard(impl_->lock);
    impl_->prune(now);
}

Frame Connections::answer(const Registry& schema, Access session, const ConnectionRoute& route,
                          const Json& input, std::string header, const social::Service* service, Clock::time_point now) {
    if (route.request == "GetPlayerTokenReq") {
        const auto options = entry::select(impl_->discovery, session, input);
        const auto value = entry::Ticket::generate();
        auto admission = impl_->admit(session);
        std::lock_guard guard(impl_->lock);
        auto next = impl_->prepare(session, options, now);
        if (next.phase != 0) throw Error("CONNECTION_SEQUENCE");
        const auto body = entry::reply(session, input, next.scene_token, value);
        const auto opcode = schema.id(route.response);
        if (!opcode) throw Error("UNSUPPORTED_PACKET");
        Frame response{*opcode, std::move(header), schema.encode(route.response, body)};
        next.ticket = entry::Ticket{entry::digest(value), now + entry::lifetime};
        impl_->links.insert_or_assign(session.uid, std::move(next));
        return response;
    }
    if (route.request == "GetOnlinePlayerListReq") {
        if (!service) throw Error("ONLINE_UNAVAILABLE");
        domain::rule_data::fields(input, {});
        const auto page = online(session, *service, 0, now);
        auto body = Json::object();
        for (const auto& row : page.at("players"))
            body["player_info_list"].push_back({{"uid", row.at("uid")}, {"nickname", row.at("nickname")},
                {"player_level", row.at("level")}, {"avatar_id", row.at("avatarId")}});
        return {schema.id(route.response).value(), std::move(header), schema.encode(route.response, body)};
    }
    std::lock_guard guard(impl_->lock);
    auto& link = impl_->lookup(session, now);
    auto next = link;
    const auto body = next.apply(session, route.request, input, now);
    const auto opcode = schema.id(route.response);
    if (!opcode) throw Error("UNSUPPORTED_PACKET");
    Frame reply{*opcode, std::move(header), schema.encode(route.response, body)};
    next.seen = std::max(now, next.seen);
    link = std::move(next);
    return reply;
}
} // namespace io::xiaohua::protocol
