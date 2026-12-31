#include <io/xiaohua/client/session.hpp>
#include "snapshot.hpp"
#include <io/xiaohua/kcp/local.hpp>
#include <io/xiaohua/protocol/frame.hpp>
#include <io/xiaohua/protocol/entry.hpp>
#include <io/xiaohua/protocol/registry.hpp>
#include <io/xiaohua/support/json.hpp>

#include <httplib.h>

#include <array>
#include <charconv>
#include <chrono>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace io::xiaohua::client {
namespace {
using Json = nlohmann::json;
using protocol::Frame;
using protocol::Registry;
using protocol::entry::application;
constexpr auto version = "7.3.0";
constexpr auto loopback = "127.0.0.1";
constexpr auto binary = "application/octet-stream";
constexpr auto json_type = "application/json";
constexpr std::size_t frame_limit = protocol::max_body_bytes + 4096 + 12;
constexpr std::size_t snapshot_limit = 4 * protocol::max_body_bytes;

using detail::Failure;
using detail::require;

bool positive(const Json& value, std::uint64_t limit) {
    return value.is_number_unsigned() && value > 0 && value.get<std::uint64_t>() <= limit;
}

bool decimal(std::string_view value) {
    return !value.empty() && value.size() <= 20 && value.front() != '0' &&
           value.find_first_not_of("0123456789") == std::string_view::npos;
}

// Only DNS labels and canonical IPv4 literals are valid. In particular,
// no scheme, port, user info, path, trailing dot or embedded control byte
// may change how the underlying HTTP library interprets the authority.
bool valid_host(std::string_view host) {
    if (host.empty() || host.size() > 253 || host.back() == '.') return false;
    const bool numeric = host.find_first_not_of("0123456789.") == host.npos;
    int labels = 0;
    while (!host.empty()) {
        const auto end = host.find('.');
        const auto label = host.substr(0, end);
        if (label.empty() || label.size() > 63 || label.front() == '-' || label.back() == '-') return false;
        if (numeric) {
            int octet{};
            if ((label.size() > 1 && label.front() == '0') || label.size() > 3 ||
                std::from_chars(label.data(), label.data() + label.size(), octet).ec != std::errc{} || octet > 255)
                return false;
        } else {
            for (char c : label) {
                if ((c < 'a' || c > 'z') && (c < 'A' || c > 'Z') && (c < '0' || c > '9') && c != '-')
                    return false;
            }
        }
        ++labels;
        if (end == host.npos) break;
        host.remove_prefix(end + 1);
    }
    return !numeric || labels == 4;
}

class Endpoint {
    httplib::Client client_;
public:
    Endpoint(const std::string& host, int port, const Tls& tls) :
        client_((tls.enabled ? "https://" : "http://") + host + ":" + std::to_string(port)) {
        require(client_.is_valid(), "INVALID_ENDPOINT");
        if (tls.enabled) {
            // The native listeners use IPv4. A Windows resolver can select
            // ::1 first for localhost, consuming the entire connect timeout.
            // Override only the socket address, retaining the DNS name for
            // the HTTP Host, SNI and certificate identity checks.
            if (host == "localhost") client_.set_hostname_addr_map({{host, loopback}});
            client_.enable_server_certificate_verification(true);
            client_.enable_server_hostname_verification(true);
            if (!tls.ca_file.empty()) client_.set_ca_cert_path(tls.ca_file);
        }
        client_.set_follow_location(false);
        client_.set_decompress(false);
        client_.set_connection_timeout(2, 0);
        client_.set_read_timeout(3, 0);
        client_.set_write_timeout(3, 0);
    }

    std::string request(const char* method, const char* path, const std::string& token,
                        std::string body, const char* type, std::size_t limit,
                        std::int64_t* returned = nullptr, std::optional<std::int64_t> expected = {},
                        std::string* room_tag = nullptr) {
        httplib::Request req;
        req.method = method;
        req.path = std::string("/api/v1/") + path;
        req.headers.emplace("Accept", type);
        if (!token.empty()) req.headers.emplace("Authorization", "Bearer " + token);
        if (expected) req.headers.emplace("If-Match", "\"" + std::to_string(*expected) + "\"");
        if (!body.empty()) {
            req.headers.emplace("Content-Type", type);
            req.body = std::move(body);
        }
        std::string bytes;
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        req.content_receiver = [&](const char* data, std::size_t size, std::uint64_t, std::uint64_t total) {
            if (size > limit - bytes.size() || total > limit || std::chrono::steady_clock::now() > deadline)
                return false;
            bytes.append(data, size);
            return true;
        };
        const auto result = client_.send(req);
        require(bool(result), "TRANSPORT_FAILED");
        // During startup the listener may already accept requests while
        // the node explicitly reports that it is not ready to serve.
        const std::string_view route = path;
        if (req.method == "GET" && result->status == 503 &&
            (route == "discovery" || route == "connect" || route == "session"))
            throw Failure{"NODE_UNAVAILABLE"};
        if (result->status == 422 && req.method == "GET" && route == "connect" &&
            bytes.size() <= 4096 && result->get_header_value_count("Content-Type") == 1 &&
            !result->has_header("Content-Encoding")) {
            const auto media = result->get_header_value("Content-Type");
            if (media.substr(0, media.find(';')) == json_type &&
                support::document(bytes, 4096).value("error", "") == "CONNECTION_REQUIRED")
                throw Failure{"CONNECTION_REQUIRED"};
        }
        const bool operation = returned && (req.method == "POST" || route == "connect/scene" ||
                                            route == "connect/map" || route.starts_with("advisor?avatarId="));
        if (result->status != 200 && (room_tag || operation || route == "social")) {
            if (room_tag && result->status == 409) throw detail::Rejected{"ROOM_CONFLICT"};
            std::string code;
            if (result->status == 422 && bytes.size() <= 4096) {
                auto problem = support::document(bytes, 4096);
                code = problem.value("error", "");
            }
            detail::rejected(result->status, code);
        }
        require(result->status == 200, result->status == 401 ? "UNAUTHORIZED" : "HTTP_REJECTED");
        const auto media = result->get_header_value("Content-Type");
        require(result->get_header_value_count("Content-Type") == 1 &&
                media.substr(0, media.find(';')) == type && !result->has_header("Content-Encoding"));
        if (room_tag) {
            const auto count = result->get_header_value_count("ETag");
            require(count <= 1, "INVALID_ROOM_TAG");
            if (count) {
                *room_tag = result->get_header_value("ETag");
                require(!room_tag->empty() && room_tag->size() <= 1024, "INVALID_ROOM_TAG");
            }
        }
        if (returned) {
            const auto tag = result->get_header_value("ETag");
            require(result->get_header_value_count("ETag") == 1 && tag.size() >= 3 && tag.front() == '"' &&
                    tag.back() == '"', "INVALID_REVISION");
            const auto end = tag.data() + tag.size() - 1;
            const auto [pos, ec] = std::from_chars(tag.data() + 1, end, *returned);
            require(ec == std::errc{} && pos == end && *returned >= 0 &&
                    tag.substr(1, tag.size() - 2) == std::to_string(*returned), "INVALID_REVISION");
        }
        return bytes;
    }

    Json api(const char* method, const char* path, const std::string& token = {}, const Json& body = nullptr) {
        constexpr auto limit = protocol::max_body_bytes;
        auto raw = request(method, path, token, body.is_null() ? std::string{} : body.dump(), json_type, limit);
        auto result = support::document(raw, limit);
        require(result.at("retcode").is_number_integer() && result.at("retcode") == 0 &&
                result.at("data").is_object());
        return std::move(result.at("data"));
    }

    bool close(const char* path, const char* field, const std::string& token) noexcept {
        // Closing an already-closed connection with the same session is
        // idempotent. A lost response can therefore be retried once at the
        // same verified node. Do not retry a rejection or token revocation.
        for (int attempt = 0; attempt < 2; ++attempt) {
            try {
                return api("DELETE", path, token).at(field) == true;
            } catch (const Failure& failure) {
                if (std::string_view(path) != "connect" || std::string_view(failure.code) != "TRANSPORT_FAILED")
                    return false;
            } catch (...) {
                return false;
            }
        }
        return false;
    }
};

std::size_t discover(Endpoint& node, const std::string& edition, std::string_view region, const std::string& game_host,
              int port, bool need_kcp, bool tls) {
    const auto data = node.api("GET", "discovery");
    require(data.at("application") == application && data.at("version") == version &&
            data.at("transport") == (tls ? "https" : "http") && data.at("authorization") == "local-bearer", "INCOMPATIBLE_NODE");
    require(!need_kcp || data.at("kcpLoopback") == true, "KCP_UNAVAILABLE");
    const auto& editions = data.at("editions");
    require(editions.contains(edition) && editions.at(edition).is_array(), "REGION_UNAVAILABLE");
    std::size_t slot = 0, index = 0;
    for (const auto& entry : editions.at(edition)) {
        ++index;
        if (entry.at("name") != std::string(region)) continue;
        require(!slot && entry.at("address") == game_host && entry.at("port").is_number_integer() &&
                entry.at("port") == port, "REGION_MISMATCH");
        slot = index;
    }
    require(slot && slot <= INT32_MAX, "REGION_UNAVAILABLE");
    if (!data.contains("binaryEntry")) return 0;
    const auto& capability = data.at("binaryEntry");
    require(capability.at("request") == "GetPlayerTokenReq" &&
            capability.at("ticketSeconds") == protocol::entry::lifetime.count() &&
            capability.at("channels").at(edition) == protocol::entry::channel(edition), "INCOMPATIBLE_NODE");
    return slot;
}

struct Step { const char* request; const char* response; };
constexpr Step steps[] = {
    {"PlayerLoginReq", "PlayerLoginRsp"},
    {"EnterSceneReadyReq", "EnterSceneReadyRsp"},
    {"SceneInitFinishReq", "SceneInitFinishRsp"},
    {"EnterSceneDoneReq", "EnterSceneDoneRsp"},
    {"PostEnterSceneReq", "PostEnterSceneRsp"}
};
constexpr std::array<std::string_view, 7> notifications{"PlayerDataNotify", "PlayerTimeNotify", "PlayerStoreNotify",
    "AvatarDataNotify", "QuestListNotify", "AchievementAllDataNotify", "PlayerEnterSceneNotify"};

struct Handshake {
    Registry schema;
    std::uint32_t uid;
    std::uint32_t scene_token;
    std::string ticket{};

    void begin(Endpoint& game, const std::string& token, int port, bool local_kcp, std::string_view edition,
               std::size_t slot, const Json& account) {
        constexpr auto name = "GetPlayerTokenReq", reply = "GetPlayerTokenRsp";
        const auto channel = protocol::entry::channel(edition);
        const Json request{{"client_version", version}, {"auth_appid", application}, {"channel_id", channel},
                           {"sub_channel_id", slot}, {"uid", uid}, {"account_uid", account}};
        const auto wire = Frame{schema.id(name).value(), schema.encode("PacketHead", {{"client_sequence_id", 1}}),
                                schema.encode(name, request)}.serialize();
        std::string bytes;
        if (local_kcp) {
            const auto res = kcp::exchange(port, {token, std::nullopt, wire});
            require(res.status == 200, "KCP_REJECTED");
            bytes = res.body;
        } else {
            bytes = game.request("POST", "packet", token, wire, binary, frame_limit);
        }
        const auto frame = Frame::parse(bytes);
        require(frame.opcode == schema.id(reply), "UNEXPECTED_PACKET");
        require(schema.decode("PacketHead", frame.header).at("client_sequence_id") == 1, "SEQUENCE_MISMATCH");
        const auto data = schema.decode(reply, frame.body);
        require((!data.contains("retcode") || data.at("retcode") == 0) && data.at("uid") == uid &&
                data.at("account_uid") == account && data.at("auth_appid") == application &&
                data.at("game_biz") == application && data.at("client_version") == version &&
                data.at("channel_id") == channel && data.at("sub_channel_id") == slot &&
                data.at("tag").is_number_integer() && data.at("tag").get<std::int64_t>() > 0, "ENTRY_MISMATCH");
        const auto& grant = data.at("token").get_ref<const std::string&>();
        require(grant.size() == 70 && grant.starts_with("local.") &&
                grant.find_first_not_of("0123456789abcdef", 6) == std::string::npos, "INVALID_ENTRY_TICKET");
        scene_token = data.at("tag").get<std::uint32_t>();
        ticket = grant;
    }

    std::size_t sequence(std::size_t index) const { return index + (ticket.empty() ? 1 : 2); }

    std::string encode(std::size_t i) const {
        const auto name = steps[i].request;
        Json body = i == 0 ? Json{{"client_version", version}, {"target_uid", uid}}
                                 : Json{{"enter_scene_token", scene_token}};
        if (i == 0 && !ticket.empty()) body["token"] = ticket;
        return Frame{schema.id(name).value(), schema.encode("PacketHead", {{"client_sequence_id", sequence(i)}}),
                     schema.encode(name, body)}.serialize();
    }

    void verify(std::size_t i, std::string_view bytes) const {
        const auto frame = Frame::parse(bytes);
        const auto name = steps[i].response;
        require(frame.opcode == schema.id(name), "UNEXPECTED_PACKET");
        const auto head = schema.decode("PacketHead", frame.header);
        require(head.at("client_sequence_id") == sequence(i), "SEQUENCE_MISMATCH");
        const auto body = schema.decode(name, frame.body);
        require(!body.contains("retcode") || body.at("retcode") == 0, "PACKET_REJECTED");
        if (i == 0)
            require(body.at("game_biz") == application && body.at("target_uid") == uid);
        else
            require(body.at("enter_scene_token") == scene_token, "STALE_SCENE");
    }

    void run(Endpoint& game, const std::string& token, int port, bool local_kcp) const {
        if (local_kcp) {
            std::vector<kcp::Request> requests;
            for (std::size_t i = 0; i < std::size(steps); ++i)
                requests.push_back({token, std::nullopt, encode(i)});
            const auto replies = kcp::exchange_many(port, requests);
            require(replies.size() == requests.size(), "KCP_INCOMPLETE");
            for (std::size_t i = 0; i < replies.size(); ++i) {
                require(replies[i].status == 200, "KCP_REJECTED");
                verify(i, replies[i].body);
            }
        } else {
            for (std::size_t i = 0; i < std::size(steps); ++i)
                verify(i, game.request("POST", "packet", token, encode(i), binary, frame_limit));
        }
    }

    void snapshot(std::string_view bytes) const {
        detail::SnapshotReader frames(schema, bytes);
        for (const auto name : notifications) {
            const auto body = frames.read(name);
            if (name == notifications[0] || name == notifications[1])
                require(body.at("server_time") == frames.stamp());
            if (name == notifications.back())
                require(body.at("target_uid") == uid && body.at("create_player_uid") == uid &&
                        body.at("enter_scene_token") == scene_token && positive(body.at("scene_id"), INT32_MAX),
                        "ARRIVAL_MISMATCH");
        }
        require(frames.empty(), "TRAILING_SNAPSHOT");
    }
};
Json session(std::string_view edition, std::string_view region, std::string_view host,
             int dispatch_port, int game_port, std::string_view username,
             std::string_view password, bool local_kcp, const Tls& tls, const detail::Console* console) {
    const char* stage = "input";
    const char* error = nullptr;
    Json result{{"ok", false}, {"application", application}, {"transport", tls.enabled ? "https" : local_kcp ? "kcp" : "http"}};
    if (console) result["event"] = "session";
    std::optional<Endpoint> dispatch, game;
    std::string token;
    bool attempted = false;
    bool dispatch_checked = false, game_checked = false;
    try {
        const auto game_host = tls.game_host.empty() ? std::string(host) : tls.game_host;
        if (tls.enabled) {
            require(!local_kcp && tls.ca_file.find('\0') == std::string::npos, "INVALID_TRANSPORT");
            require(valid_host(host) && valid_host(game_host), "INVALID_HOST");
        } else {
            require(host == loopback && tls.game_host.empty() && tls.ca_file.empty(), "LOOPBACK_REQUIRED");
        }
        require(dispatch_port >= 1 && dispatch_port <= 65535 && game_port >= 1 && game_port <= 65535,
                "INVALID_PORT");
        require((edition == "CN" || edition == "OS") && !region.empty() && region.size() <= 128,
                "INVALID_PROFILE");
        require(!username.empty() && username.size() <= 64 && !password.empty() && password.size() <= 1024,
                "INVALID_CREDENTIALS");
        result["edition"] = edition;
        dispatch.emplace(std::string(host), dispatch_port, tls);
        game.emplace(game_host, game_port, tls);
        stage = "discovery";
        const auto slot = discover(*dispatch, std::string(edition), region, game_host, game_port, false, tls.enabled);
        require(discover(*game, std::string(edition), region, game_host, game_port, local_kcp, tls.enabled) == slot,
                "INCOMPATIBLE_NODE");

        dispatch_checked = game_checked = true;
        stage = "login";
        const auto user = dispatch->api("POST", "login", {}, {{"username", username}, {"password", password}});
        const auto& key = user.at("token").get_ref<const std::string&>();
        require(key.size() == 64 && key.find_first_not_of("0123456789abcdef") == std::string::npos);
        token = key;
        const auto now = std::chrono::duration_cast<std::chrono::seconds>(
            std::chrono::system_clock::now().time_since_epoch()).count();
        require(user.at("username") == std::string(username) && positive(user.at("uid"), INT32_MAX) &&
                decimal(user.at("accountId").get_ref<const std::string&>()) &&
                positive(user.at("expiresAt"), INT64_MAX) && user.at("expiresAt") > now);

        stage = "connect";
        attempted = true;
        Handshake handshake{{}, user.at("uid").get<std::uint32_t>(), 0};
        auto enter = [&](bool initial) {
            if (slot) {
                handshake.begin(*game, token, game_port, local_kcp, edition, slot, user.at("accountId"));
            } else {
                // Preserve support for nodes predating binary entry. An invalid or
                // mismatched capability on either node is never a reason to retry.
                const Json options{{"edition", edition}, {"region", region}, {"version", version}};
                const auto link = game->api("POST", "connect", token, options);
                require(link.at("edition") == std::string(edition) && link.at("region") == std::string(region) &&
                        link.at("version") == version && link.at("paused") == false &&
                        positive(link.at("enterSceneToken"), UINT32_MAX) && link.at("phase") == "connected" &&
                        link.at("next") == steps[0].request);
                handshake.scene_token = link.at("enterSceneToken").get<std::uint32_t>();
            }
            if (initial) stage = "handshake";
            handshake.run(*game, token, game_port, local_kcp);
            handshake.ticket.clear();
        };
        enter(true);
        result["packets"] = std::size(steps) + (slot ? 1 : 0);
        stage = "ready";
        auto check_connection = [&] {
            const auto ready = game->api("GET", "connect", token);
            require(ready.at("edition") == std::string(edition) && ready.at("region") == std::string(region) &&
                    ready.at("version") == version && ready.at("paused") == false &&
                    ready.at("enterSceneToken") == handshake.scene_token && ready.at("phase") == "ready" &&
                    !ready.contains("next"), "CONNECTION_LOST");
        };
        check_connection();
        result["phase"] = "ready";
        stage = "snapshot";
        std::int64_t revision{};
        handshake.snapshot(game->request("GET", "connect/snapshot", token, {}, binary, snapshot_limit,
                                         console ? &revision : nullptr));
        result["snapshotFrames"] = notifications.size();
        if (console) {
            stage = "play";
            auto post = [&](bool packet, std::string body, std::optional<std::int64_t> expected) {
                std::int64_t current{};
                auto bytes = game->request("POST", packet ? "packet" : "actions", token, std::move(body),
                                           packet ? binary : json_type, packet ? frame_limit : snapshot_limit,
                                           &current, expected);
                return kcp::Response{200, current, std::move(bytes)};
            };
            auto read_view = [&](detail::ViewKind view) {
                std::int64_t current{};
                try {
                    if (view == detail::ViewKind::catalog)
                        return kcp::Response{200, {}, game->request("GET", "catalog", token, {}, json_type, snapshot_limit)};
                    const bool scene = view == detail::ViewKind::snapshot;
                    const auto* path = scene ? "connect/scene" : view == detail::ViewKind::map ? "connect/map" : "player";
                    auto bytes = game->request("GET", path, token, {}, scene ? binary : json_type, snapshot_limit, &current);
                    return kcp::Response{200, current, std::move(bytes)};
                } catch (const Failure& problem) {
                    // A read can fail without making the next write ambiguous.
                    // Revoked sessions still terminate immediately.
                    if (std::string_view(problem.code) == "UNAUTHORIZED") throw;
                    throw detail::Rejected{problem.code};
                }
            };
            auto advisor = [&](std::int32_t avatar) {
                require(avatar > 0);
                const auto path = "advisor?avatarId=" + std::to_string(avatar);
                std::int64_t current{};
                auto bytes = game->request("GET", path.c_str(), token, {}, json_type, snapshot_limit, &current);
                return kcp::Response{200, current, std::move(bytes)};
            };
            auto visit = [&](std::string_view action, const Json& args) {
                require(action == "visit.list" || action == "visit.request" || action == "visit.respond" ||
                        action == "visit.layout" || action == "visit.leave" || action == "visit.kick");
                return game->api("POST", "social", token, {{"action", std::string(action)}, {"args", args}});
            };
            auto request_room = [&](std::int64_t after, const Json& command) {
                // Rooms use their own CAS fields in the body. Never substitute
                // a player's revision or send an arbitrary URL from the console.
                std::string path = "dungeons";
                if (after > 0) path += "?after=" + std::to_string(after);
                detail::RoomReply reply;
                const bool read = command.is_null();
                auto bytes = game->request(read ? "GET" : "POST", path.c_str(), token,
                                           read ? std::string{} : command.dump(), json_type,
                                           protocol::max_body_bytes, nullptr, {}, &reply.tag);
                auto doc = support::document(bytes, protocol::max_body_bytes);
                require(doc.at("retcode").is_number_integer() && doc.at("retcode") == 0 &&
                        doc.at("data").is_object());
                reply.data = std::move(doc.at("data"));
                return reply;
            };
            auto reconnect = [&](std::int64_t known_revision) -> detail::Restored {
                // Rediscover both *original* endpoints before sending any
                // credential. Do not redirect or downgrade binary entry.
                bool rebuild = false;
                try {
                    dispatch_checked = game_checked = false;
                    require(discover(*dispatch, std::string(edition), region, game_host, game_port,
                                     false, tls.enabled) == slot, "INCOMPATIBLE_NODE");
                    dispatch_checked = true;
                    require(discover(*game, std::string(edition), region, game_host, game_port,
                                     local_kcp, tls.enabled) == slot, "INCOMPATIBLE_NODE");
                    const auto at = std::chrono::duration_cast<std::chrono::seconds>(
                        std::chrono::system_clock::now().time_since_epoch()).count();
                    require(user.at("expiresAt") > at, "UNAUTHORIZED");
                    const auto account = dispatch->api("GET", "session", token);
                    if (!positive(account.at("uid"), INT32_MAX) || account.at("uid") != user.at("uid") ||
                        account.at("accountId") != user.at("accountId") ||
                        account.at("username") != user.at("username")) {
                        dispatch_checked = false;
                        throw Failure{"SESSION_MISMATCH"};
                    }
                    game_checked = true;
                    try {
                        check_connection();
                    } catch (const Failure& failure) {
                        if (std::string_view(failure.code) != "CONNECTION_REQUIRED") throw;
                        rebuild = true;
                    }
                } catch (const Failure& failure) {
                    // The preflight is read-only. A stopped node can be
                    // brought back before the user explicitly tries again.
                    const std::string_view reason = failure.code;
                    if (reason == "TRANSPORT_FAILED" || reason == "NODE_UNAVAILABLE")
                        throw detail::Rejected{failure.code};
                    throw;
                }
                if (rebuild) {
                    enter(false);
                    check_connection();
                }
                std::int64_t captured{}, current{};
                handshake.snapshot(game->request("GET", "connect/snapshot", token, {}, binary,
                                                 snapshot_limit, &captured));
                require(captured >= known_revision, "INVALID_REVISION");
                auto room = request_room(0, nullptr);
                // The room read may observe a concurrent party settlement.
                // Check the player revision again before publishing anything.
                const auto record = support::document(game->request("GET", "player", token, {}, json_type,
                                                                     snapshot_limit, &current), snapshot_limit);
                require(record.at("retcode").is_number_integer() && record.at("retcode") == 0 &&
                        positive(record.at("data").at("uid"), INT32_MAX) &&
                        record.at("data").at("uid") == handshake.uid &&
                        record.at("data").at("version").is_number_unsigned() &&
                        record.at("data").at("version") == current && current >= captured, "INVALID_REVISION");
                if (current != captured) throw detail::Rejected{"VERSION_CHANGED", true};
                return {current, std::move(room), rebuild};
            };
            console->run(handshake.schema, handshake.uid, token, local_kcp ? game_port : 0, revision,
                         post, read_view, advisor, visit, request_room, check_connection, reconnect, result);
        }
    } catch (const Failure& failure) {
        error = failure.code;
    } catch (...) {
        // 外部库异常可能包含响应原文或输入，禁止将异常文本写进报告。
        error = console ? "PLAY_FAILED" : "PROBE_FAILED";
    }

    // 分离节点需先关闭游戏连接。即使此步骤失败，也继续向调度节点撤销会话。
    // Never send the Bearer to an endpoint whose rediscovery failed.
    const bool closed = !attempted || (game_checked && game->close("connect", "closed", token));
    const bool revoked = token.empty() || (dispatch_checked && dispatch->close("session", "revoked", token));
    if (attempted) result["connectionClosed"] = closed;
    if (!token.empty()) result["sessionRevoked"] = revoked;
    if (!error && (!closed || !revoked)) {
        stage = "cleanup";
        error = "CLEANUP_FAILED";
    }
    if (error) {
        result["stage"] = stage;
        result["error"] = error;
    } else {
        result["ok"] = true;
    }
    return result;
}
} // namespace

Json probe(std::string_view edition, std::string_view region, std::string_view host,
           int dispatch_port, int game_port, std::string_view username,
           std::string_view password, bool local_kcp, const Tls& tls) {
    return session(edition, region, host, dispatch_port, game_port, username, password, local_kcp, tls, nullptr);
}

Json play(std::string_view edition, std::string_view region, std::string_view host,
          int dispatch_port, int game_port, std::string_view username,
          std::string_view password, bool local_kcp, std::istream& input, const EventSink& emit,
          const Tls& tls) {
    const detail::Console console{input, emit};
    return session(edition, region, host, dispatch_port, game_port, username, password, local_kcp, tls, &console);
}
} // namespace io::xiaohua::client
