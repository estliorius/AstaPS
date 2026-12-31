#include "responses.hpp"
#include <io/xiaohua/domain/advisor.hpp>
#include "console.hpp"
#include <io/xiaohua/support/json.hpp>
#include <charconv>
#include <set>

namespace io::xiaohua::server {
namespace {

struct Unauthorized {};

std::pair<int, std::string> describe_failure(std::exception_ptr ex) {
    try {
        std::rethrow_exception(ex);
    } catch (const Unauthorized&) {
        return {401, "UNAUTHORIZED"};
    } catch (const domain::Error& rejected) {
        std::string code = rejected.what();
        if (code == "SESSION_REQUIRED") return {401, "UNAUTHORIZED"};
        return {code == "ADMIN_REQUIRED" ? 403 : code == "REVISION_REQUIRED" ? 428 : 422, std::move(code)};
    } catch (const storage::Conflict&) {
        return {409, "CONFLICT"};
    } catch (const storage::CapacityReached&) {
        return {503, "SERVER_FULL"};
    } catch (const Json::exception&) {
        return {400, "INVALID_REQUEST"};
    } catch (const std::invalid_argument&) {
        return {400, "INVALID_REQUEST"};
    } catch (const std::out_of_range&) {
        return {404, "NOT_FOUND"};
    } catch (...) {
        return {500, "INTERNAL_ERROR"};
    }
}

std::string bearer(const Request& request) {
    auto value = request.get_header_value("Authorization");
    if (request.get_header_value_count("Authorization") != 1 || !value.starts_with("Bearer ") ||
        value.size() > 256 || value.size() <= 7) throw Unauthorized{};
    return value.substr(7);
}

std::string content_type(const Request& request) {
    auto value = request.get_header_value("Content-Type");
    value.resize(std::min(value.size(), value.find(';')));
    for (char& c : value) if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
    return value;
}

Json input(const Request& request, std::size_t limit = 65536) {
    if (content_type(request) != "application/json") throw domain::Error("JSON_REQUIRED");
    return support::document(request.body, limit);
}

template<class Integer>
Integer cursor(const Request& request) {
    if (request.params.empty()) return 0;
    if (request.params.size() != 1 || !request.has_param("after")) throw domain::Error("INVALID_CURSOR");
    const auto value = request.get_param_value("after");
    const auto end = value.data() + value.size();
    Integer result{};
    const auto [position, ec] = std::from_chars(value.data(), end, result);
    if (ec != std::errc{} || position != end || result < 0) throw domain::Error("INVALID_CURSOR");
    return result;
}

Json account_info(const storage::Account& account) {
    return {{"accountId", std::to_string(account.id)}, {"uid", account.uid}, {"username", account.username}};
}

void set_version(Response& response, std::int64_t version) {
    response.set_header("ETag", "\"" + std::to_string(version) + "\"");
}

void send_record(Response& response, storage::Player record, bool preview = false) {
    set_version(response, record.version);
    Json data = {{"uid", record.uid}, {"version", record.version}};
    if (preview) data["preview"] = true;
    data["state"] = std::move(record.state);
    success(response, std::move(data));
}

// A social block can change the visible chat without a room write. The
// viewer, visible authors and non-expired applications distinguish projections.
void send_room(const Request& request, Response& response, std::int32_t uid, Json data) {
    const auto& room = data.at("room");
    if (!room.is_null()) {
        std::string tag = "\"r" + std::to_string(room.at("version").get<std::int64_t>()) +
                          "-u" + std::to_string(uid);
        std::set<std::int32_t> authors;
        for (const auto& message : room.at("messages"))
            authors.insert(domain::positive(message.at("uid")));
        for (const auto author : authors) tag += "-m" + std::to_string(author);
        if (room.contains("applications")) {
            for (const auto& application : room.at("applications"))
                tag += "-a" + std::to_string(domain::positive(application.at("uid")));
        }
        tag += '"';
        response.set_header("ETag", tag);
        if (request.method == "GET" && request.get_header_value_count("If-None-Match") == 1 &&
            request.get_header_value("If-None-Match") == tag) {
            response.status = 304;
            return;
        }
    }
    success(response, std::move(data));
}

std::optional<std::int64_t> revision(const Request& request) {
    if (!request.has_header("If-Match")) return {};
    const auto value = request.get_header_value("If-Match");
    if (request.get_header_value_count("If-Match") != 1 || value.size() < 3 ||
        value.front() != '"' || value.back() != '"') throw domain::Error("INVALID_REVISION");
    const auto end = value.data() + value.size() - 1;
    std::int64_t result = 0;
    auto [pos, ec] = std::from_chars(value.data() + 1, end, result);
    if (ec != std::errc{} || pos != end || result < 0) throw domain::Error("INVALID_REVISION");
    return result;
}

storage::Player transact(domain::Players& players, std::int32_t uid, const Request& request, bool preview) {
    const auto body = input(request);
    auto version = revision(request);
    if (body.contains("version")) {
        const auto supplied = domain::number(body.at("version"), 0, INT64_MAX - 1);
        if (version && supplied != *version) throw domain::Error("INVALID_REVISION");
        version = supplied;
    }
    if (!version) throw domain::Error("REVISION_REQUIRED");
    domain::Players::Transaction pending(players, uid, *version);
    const auto stage = [&](const Json& action, bool nested) {
        if (!action.is_object() || !action.contains("action")) throw domain::Error("INVALID_PARAMETERS");
        for (const auto& [key, value] : action.items()) {
            if (key != "action" && key != "args" && (nested || key != "version"))
                throw domain::Error("INVALID_PARAMETERS");
        }
        const auto& name = action.at("action").get_ref<const std::string&>();
        // Reject before evaluating even a single nested or simulated draw.
        if ((nested || preview) && domain::Players::requires_single_commit(name))
            throw domain::Error("SINGLE_ACTION_REQUIRED");
        pending.apply(name, action.value("args", Json::object()));
    };
    if (request.path == "/api/v1/actions/batch" || (preview && body.contains("actions"))) {
        if (!body.contains("actions") || body.size() != 1u + body.contains("version"))
            throw domain::Error("INVALID_BATCH");
        const auto& list = body.at("actions");
        if (!list.is_array() || list.empty() || list.size() > 32) throw domain::Error("INVALID_BATCH");
        for (const auto& action : list) stage(action, true);
    } else {
        stage(body, false);
    }
    return preview ? pending.preview() : pending.commit();
}

} // namespace

bool Admission::accept(const std::string& peer, Clock::time_point now) {
    using namespace std::chrono_literals;
    std::lock_guard lock(mutex_);
    constexpr std::size_t max_peers = 4096;
    if (buckets_.size() >= max_peers && !buckets_.contains(peer)) {
        std::erase_if(buckets_, [&](const auto& entry) { return now - entry.second.updated > 1min; });
        if (buckets_.size() >= max_peers) return false;
    }
    auto& bucket = buckets_.try_emplace(peer, Bucket{now, 12}).first->second;
    bucket.credit = std::min(12.0, bucket.credit + std::chrono::duration<double>(now - bucket.updated).count() / 5.0);
    bucket.updated = now;
    if (bucket.credit < 1) return false;
    bucket.credit -= 1;
    return true;
}

storage::Account Node::authenticate(const Request& request) {
    const auto token = bearer(request);
    auto account = db_->validate(token);
    if (!account) throw Unauthorized{};
    if (connections_ && request.path != "/api/v1/packet")
        connections_->touch({account->uid, account->id, token});
    return std::move(*account);
}

bool Node::account_route(const Request& request, Response& response) {
    if (request.method == "GET" && request.path == "/api/v1/regions") {
        success(response, options_.regions);
    } else if (request.method == "GET" && request.path == "/api/v1/session") {
        success(response, account_info(authenticate(request)));
    } else if (request.method == "DELETE" && request.path == "/api/v1/session") {
        const auto token = bearer(request);
        const auto user = db_->validate(token);
        if (!user || !db_->revoke(token)) throw Unauthorized{};
        if (connections_) connections_->close({user->uid, user->id, token});
        success(response, {{"revoked", true}});
    } else if (request.method == "POST" && (request.path == "/api/v1/login" || request.path == "/api/v1/register")) {
        const bool registration = request.path == "/api/v1/register";
        if (registration && !options_.registration) {
            error(response, 403, "REGISTRATION_DISABLED");
            return true;
        }
        if (!admission_.accept(request.remote_addr)) {
            ++counters_.rejected_logins;
            response.set_header("Retry-After", "5");
            error(response, 429, "RATE_LIMITED");
            return true;
        }
        auto body = input(request, 4096);
        auto username = body.at("username").get<std::string>();
        auto password = body.at("password").get<std::string>();
        if (body.size() != 2) throw domain::Error("INVALID_PARAMETERS");
        if (registration) {
            success(response, account_info(db_->create_account(username, password)), 201);
        } else {
            auto session = db_->login(username, password, options_.session_lifetime, options_.max_players);
            if (!session) {
                ++counters_.rejected_logins;
                throw Unauthorized{};
            }
            auto data = account_info(session->account);
            data["token"] = session->token;
            data["expiresAt"] = session->expires_at;
            ++counters_.logins;
            success(response, data);
        }
    } else return false;
    return true;
}

bool Node::player_route(const Request& request, Response& response) {
    if ((request.path == "/api/v1/connect" && (request.method == "GET" || request.method == "POST" ||
                                               request.method == "DELETE")) ||
        (request.path == "/api/v1/connect/web" && request.method == "POST") ||
        (request.path == "/api/v1/connect/online" && (request.method == "GET" || request.method == "POST")) ||
        ((request.path == "/api/v1/connect/snapshot" || request.path == "/api/v1/connect/scene" ||
          request.path == "/api/v1/connect/map") &&
         request.method == "GET")) {
        const auto token = bearer(request);
        const auto user = db_->validate(token);
        if (!user) throw Unauthorized{};
        const protocol::Access session{user->uid, user->id, token};
        if (request.path == "/api/v1/connect/web") {
            success(response, connections_->web(session, input(request, 4096)));
        } else if (request.path == "/api/v1/connect/online") {
            if (!social_) throw domain::Error("ONLINE_UNAVAILABLE");
            if (request.method == "POST") success(response, connections_->visibility(session, input(request, 4096)));
            else success(response, connections_->online(session, *social_, cursor<std::int32_t>(request)));
        } else if (request.path == "/api/v1/connect/map") {
            const auto player = players_->get(user->uid);
            auto view = connections_->map_snapshot(session, player, players_->catalog());
            set_version(response, player.version);
            success(response, std::move(view));
        } else if (request.path == "/api/v1/connect/snapshot" || request.path == "/api/v1/connect/scene") {
            const auto player = players_->get(user->uid);
            auto output = request.path == "/api/v1/connect/scene"
                ? connections_->scene_snapshot(*registry_, session, player, players_->catalog())
                : connections_->snapshot(*registry_, session, player, players_->catalog());
            set_version(response, player.version);
            response.status = 200;
            response.set_content(std::move(output), "application/octet-stream");
        } else if (request.method == "GET") {
            success(response, connections_->status(session));
        } else if (request.method == "POST") {
            success(response, connections_->begin(session, input(request, 4096)));
        } else {
            connections_->close(session);
            success(response, {{"closed", true}});
        }
    } else if (request.method == "GET" && request.path == "/api/v1/advisor") {
        const auto user = authenticate(request);
        if (request.params.size() != 1 || !request.has_param("avatarId"))
            throw domain::Error("INVALID_PARAMETERS");
        const auto id = domain::identifier(request.get_param_value("avatarId"));
        const auto player = players_->get(user.uid);
        auto advice = domain::advisor::recommend(player.state, players_->catalog(), id);
        set_version(response, player.version);
        success(response, {{"uid", user.uid}, {"version", player.version}, {"advice", std::move(advice)}});
    } else if (request.method == "GET" && request.path == "/api/v1/player") {
        send_record(response, players_->get(authenticate(request).uid));
    } else if (request.path == "/api/v1/dungeons" && request.method == "GET") {
        const auto user = authenticate(request);
        send_room(request, response, user.uid, rooms_->view(user.uid, cursor<std::int64_t>(request)));
    } else if (request.path == "/api/v1/dungeons" && request.method == "POST") {
        const auto user = authenticate(request);
        send_room(request, response, user.uid, rooms_->execute(user.uid, input(request, 4096)));
        ++counters_.mutations;
    } else if (request.method == "GET" && request.path == "/api/v1/social") {
        success(response, social_->view(authenticate(request).uid));
    } else if (request.method == "POST" && request.path == "/api/v1/social") {
        const auto user = authenticate(request);
        const auto body = input(request);
        if (body.size() != 2 || !body.contains("action") || !body.contains("args")) {
            throw domain::Error("INVALID_PARAMETERS");
        }
        success(response, social_->execute(user.uid, body.at("action").get<std::string>(), body.at("args")));
    } else if (request.method == "GET" && request.path == "/api/v1/catalog") {
        authenticate(request);
        success(response, players_->catalog());
    } else if (request.method == "POST" &&
               (request.path == "/api/v1/actions" || request.path == "/api/v1/actions/batch" ||
                request.path == "/api/v1/actions/preview")) {
        const bool preview = request.path == "/api/v1/actions/preview";
        auto player = transact(*players_, authenticate(request).uid, request, preview);
        if (!preview) ++counters_.mutations;
        send_record(response, std::move(player), preview);
    } else if (request.method == "GET" && request.path == "/api/v1/protocol") {
        success(response, {{"version", "7.3.0"}, {"commands", registry_->command_count()},
                           {"files", registry_->file_count()}, {"handlers", packets_->supported()}});
    } else if (request.method == "POST" && request.path == "/api/v1/packet") {
        const auto account = authenticate(request);
        auto type = content_type(request);
        if (type != "application/octet-stream" && type != "application/x-protobuf") {
            error(response, 415, "BINARY_REQUIRED");
            return true;
        }
        const auto token = bearer(request);
        const protocol::Access access{account.uid, account.id, token};
        auto packet = packets_->dispatch(account.uid, protocol::Frame::parse(request.body), revision(request), &access);
        ++counters_.packets;
        if (packet.revision) set_version(response, *packet.revision);
        response.status = 200;
        response.set_content(packet.frame.serialize(), "application/octet-stream");
    } else return false;
    return true;
}

void Node::handle(Role role, const Request& request, Response& response) {
    if (monitoring_route(request, response)) return;
    if (readiness() != "READY") {
        error(response, 503, "UNAVAILABLE");
        return;
    }
    const bool console = options_.player_console && options_.has_game() && role == Role::dispatch;
    if (console && serve_console(request, response)) return;
    if (request.method == "GET" && (request.path == "/" || request.path == "/api/help")) {
        Json endpoints = {"/health/live", "/health/ready", "/api/status", "/status/server", "/metrics", "/api/v1/discovery"};
        if (console) endpoints.push_back("/console/");
        if (role == Role::dispatch) {
            for (auto route : {"/api/v1/login", "/api/v1/session", "/api/v1/regions"}) endpoints.push_back(route);
            if (options_.registration) endpoints.push_back("/api/v1/register");
        }
        if (options_.has_game()) {
            for (auto route : {"/api/v1/connect", "/api/v1/connect/web", "/api/v1/connect/online",
                               "/api/v1/connect/snapshot", "/api/v1/connect/scene", "/api/v1/connect/map",
                               "/api/v1/player", "/api/v1/advisor", "/api/v1/dungeons", "/api/v1/social", "/api/v1/catalog", "/api/v1/actions",
                               "/api/v1/actions/batch", "/api/v1/actions/preview", "/api/v1/packet",
                               "/api/v1/protocol"}) endpoints.push_back(route);
        }
        success(response, {{"server", "io.xiaohua.astaps"}, {"endpoints", std::move(endpoints)}});
        return;
    }
    if (request.method == "GET" && request.path == "/api/v1/discovery") {
        success(response, options_.discovery);
        return;
    }
    if (role == Role::dispatch && account_route(request, response)) return;
    if (options_.has_game() && player_route(request, response)) return;
    error(response, 404, "NOT_FOUND");
}

void Node::route(Role role, const Request& request, Response& response) {
    ++counters_.requests;
    try {
        handle(role, request, response);
    } catch (...) {
        auto [status, code] = describe_failure(std::current_exception());
        if (status == 401) response.set_header("WWW-Authenticate", "Bearer");
        error(response, status, code);
    }
    if (response.status >= 400) ++counters_.errors;
}

kcp::Response Node::local_request(const kcp::Request& request) {
    try {
        if (readiness() != "READY") return {503, {}, "UNAVAILABLE"};
        const auto user = db_->validate(request.token);
        if (!user) throw Unauthorized{};
        const protocol::Access access{user->uid, user->id, request.token};
        auto reply = packets_->dispatch(user->uid, protocol::Frame::parse(request.frame), request.revision, &access);
        ++counters_.packets;
        return {200, reply.revision, reply.frame.serialize()};
    } catch (...) {
        auto [status, code] = describe_failure(std::current_exception());
        return {status, {}, std::move(code)};
    }
}
} // namespace io::xiaohua::server
