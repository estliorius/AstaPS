#include "private_directory.hpp"
#include <io/xiaohua/protocol/connection.hpp>
#include <io/xiaohua/social/service.hpp>
#include <sqlite3.h>
#include <future>
#include <iostream>
#include <random>
#include <source_location>
#include <set>

using namespace io::xiaohua;
using namespace std::chrono_literals;
using namespace protocol;
using domain::Json;

namespace {
void check(bool ok, std::source_location at = std::source_location::current()) {
    if (!ok) throw std::runtime_error("connection test failed on line " + std::to_string(at.line()));
}

template<class Action>
void rejects(std::string_view code, Action action, std::source_location at = std::source_location::current()) {
    try { action(); } catch (const domain::Error& error) { check(error.what() == code, at); return; }
    check(false, at);
}

const Json discovery = Json::parse(R"({"version":"7.3.0","editions":{"OS":[{"name":"west"}],"CN":[{"name":"east"}]}})");
const Json setup{{"edition", "CN"}, {"region", "east"}, {"version", "7.3.0"}};
const std::string secret(64, 'a'), other(64, 'b');
const Access one{51, 10001, secret}, two{52, 10002, other}, fresh{51, 10001, other};

void timeout() {
    Connections gateway(discovery, 1);
    const Connections::Clock::time_point start{};
    auto opened = gateway.begin(one, setup, start);
    rejects("SCENE_NOT_READY", [&] { gateway.visibility(one, {{"visible", true}}, start); });
    check(gateway.status(one, start + 299s) == opened);
    try { gateway.begin(two, setup, start + 301s); check(false); } catch (const storage::CapacityReached&) {}
    rejects("CONNECTION_REQUIRED", [&] { gateway.status(one, start + 599s); });
    gateway.begin(two, setup, start + 600s);
    gateway.purge(start + 901s);
    check(gateway.begin(one, setup, start + 901s).at("phase") == "connected");
    rejects("CONNECTION_REQUIRED", [&] { gateway.status(fresh, start + 901s); });
    // Direct begin at the idle boundary must agree with begin after a purge.
    const auto expired = gateway.begin(one, setup, start + 1201s);
    check(expired.at("reconnect") == false && expired.at("next") == "PlayerLoginReq");
    gateway.purge(start + 1501s);
    check(gateway.begin(one, setup, start + 1501s).at("reconnect") == expired.at("reconnect"));
    gateway.touch(one, start + 1700s);
    rejects("CONNECTION_REQUIRED", [&] { gateway.status(one, start + 1801s); });
    check(gateway.web(one, setup, start + 1801s).at("phase") == "ready");
    gateway.touch(one, start + 2090s);
    gateway.touch(fresh, start + 2180s);
    gateway.touch(one, start + 2390s);
    rejects("CONNECTION_REQUIRED", [&] { gateway.status(one, start + 2390s); });
}

void lifecycle() {
    Registry schema;
    Connections gateway(discovery);
    storage::Repository repo(":memory:");
    domain::Players players(repo);
    Dispatcher packets(schema, players, nullptr, &gateway);
    const auto account = repo.create_account("tester", "example-test", one.uid);
    check(account.id == one.account);
    players.administer(one.uid, "avatar.grant", {{"avatarId", 7}});
    const auto player = players.get(one.uid);
    const auto send = [&](std::string_view name, const Json& input) {
        Frame request{schema.id(name).value(), schema.encode("PacketHead", {{"client_sequence_id", 8}}),
                      schema.encode(name, input)};
        auto response = packets.dispatch(one.uid, request, {}, &one);
        check(!response.revision);
        const auto& frame = response.frame;
        check(schema.decode("PacketHead", frame.header).at("client_sequence_id") == 8);
        check(schema.name(frame.opcode) == std::string(name.substr(0, name.size()-3)) + "Rsp");
        return schema.decode(schema.name(frame.opcode).value(), frame.body);
    };
    const Json login{{"client_version", "7.3.0"}, {"account_uid", "10001"}, {"target_uid", 51}};
    rejects("CONNECTION_REQUIRED", [&] { send("PlayerLoginReq", login); });
    auto connect = setup;
    connect["region"] = "west";
    rejects("REGION_UNAVAILABLE", [&] { gateway.begin(one, connect); });
    connect["edition"] = "OS";
    connect["version"] = "7.2.9";
    rejects("CLIENT_VERSION_MISMATCH", [&] { gateway.begin(one, connect); });
    connect["version"] = "7.3.0";
    const auto first = gateway.begin(one, setup);
    check(first.at("next") == "PlayerLoginReq" && !first.at("reconnect").get<bool>());
    check(first == gateway.begin(one, setup) && first.dump().find(secret) == std::string::npos);
    rejects("CONNECTION_IN_USE", [&] { gateway.begin(one, connect); });
    rejects("LOGIN_REQUIRED", [&] { gateway.snapshot(schema, one, player, players.catalog()); });
    rejects("UID_MISMATCH", [&] { gateway.snapshot(schema, two, player, players.catalog()); });
    rejects("CLIENT_VERSION_MISMATCH", [&] { send("PlayerLoginReq", {{"client_version", "7.0"}}); });
    rejects("UID_MISMATCH", [&] { send("PlayerLoginReq", {{"client_version", "7.3.0"}, {"target_uid", 52}}); });
    rejects("INVALID_FIELDS", [&] { send("PlayerLoginReq", {{"client_version", "7.3.0"}, {"token", "blocked"}}); });
    rejects("SCENE_NOT_READY", [&] { send("PlayerSetPauseReq", {{"is_paused", true}}); });
    const Json transition{{"enter_scene_token", first.at("enterSceneToken")}};
    rejects("CONNECTION_SEQUENCE", [&] { send("EnterSceneReadyReq", transition); });
    check(send("PlayerLoginReq", login).at("target_uid") == one.uid);
    check(send("PlayerLoginReq", login).at("game_biz") == "io.xiaohua.astaps");
    const auto bytes = gateway.snapshot(schema, one, player, players.catalog());
    check(bytes.find(secret) == std::string::npos);
    std::string_view stream(bytes);
    for (auto name : {"PlayerDataNotify", "PlayerTimeNotify", "PlayerStoreNotify", "AvatarDataNotify",
                      "QuestListNotify", "AchievementAllDataNotify", "PlayerEnterSceneNotify"}) {
        check(stream.size() >= 12);
        auto read = [&](int offset, int count) {
            std::size_t value{};
            while (count-- > 0) value = (value << 8) + static_cast<unsigned char>(stream.at(offset++));
            return value;
        };
        const auto n = 12 + read(4, 2) + read(6, 4);
        auto message = Frame::parse(stream.substr(0, n));
        check(schema.name(message.opcode) == name);
        auto decoded = schema.decode(name, message.body);
        if (decoded.contains("avatar_list")) check(decoded.at("avatar_list").at(0).at("guid") == "7");
        if (decoded.contains("enter_scene_token")) check(decoded.at("enter_scene_token") == first.at("enterSceneToken"));
        stream.remove_prefix(n);
    }
    check(stream.empty());
    rejects("STALE_SCENE", [&] { send("EnterSceneReadyReq", Json::object()); });
    rejects("CONNECTION_SEQUENCE", [&] { send("EnterSceneDoneReq", transition); });
    for (auto step : {"EnterSceneReadyReq", "SceneInitFinishReq", "EnterSceneDoneReq", "PostEnterSceneReq"}) {
        check(gateway.status(one).at("next") == step);
        check(send(step, transition) == transition);
        check(send(step, transition) == transition);
    }
    rejects("CONNECTION_SEQUENCE", [&] { send("EnterSceneReadyReq", transition); });
    check(gateway.status(one).at("phase") == "ready");
    rejects("ONLINE_UNAVAILABLE", [&] { send("GetOnlinePlayerListReq", Json::object()); });
    check(send("PlayerSetPauseReq", {{"is_paused", true}}).empty());
    check(gateway.status(one).at("paused") == true);
    check(send("PlayerSetPauseReq", Json::object()).empty());
    check(gateway.status(one).at("paused") == false);
    connect["restart"] = true;
    const auto restarted = gateway.begin(one, connect);
    check(restarted.at("reconnect") == true && restarted.at("enterSceneToken") != first.at("enterSceneToken"));
    check(send("PlayerLoginReq", login).at("is_relogin") == true);
    rejects("STALE_SCENE", [&] { send("EnterSceneReadyReq", transition); });
    check(gateway.begin(fresh, setup).at("reconnect") == false);
    gateway.close(one);
    check(gateway.status(fresh).at("phase") == "connected");
    gateway.close(fresh);
    rejects("CONNECTION_REQUIRED", [&] { gateway.status(fresh); });
    check(players.get(one.uid).version == player.version);
}

struct Temporary {
    std::filesystem::path root = std::filesystem::temp_directory_path() /
        ("astaps-presence-" + std::to_string(std::random_device{}()));
    Temporary() { check(test::create_private_directory(root)); }
    ~Temporary() {
        std::error_code ignored;
        std::filesystem::remove_all(root, ignored);
    }
};

void local_entry() {
    Connections gateway(discovery, 3);
    Registry schema;
    const auto zero = Connections::Clock::time_point{};
    constexpr ConnectionRoute begin{"GetPlayerTokenReq", "GetPlayerTokenRsp"};
    constexpr ConnectionRoute login{"PlayerLoginReq", "PlayerLoginRsp"};
    constexpr ConnectionRoute ready{"EnterSceneReadyReq", "EnterSceneReadyRsp"};
    const Json request{{"auth_appid", "io.xiaohua.astaps"}, {"client_version", "7.3.0"},
                       {"channel_id", 2}, {"sub_channel_id", 1}};
    const Json no_ticket{{"client_version", "7.3.0"}};
    auto send = [&](Access who, ConnectionRoute route, const Json& body, std::chrono::seconds at = 0s) {
        const auto reply = gateway.answer(schema, who, route, body, {}, nullptr, zero + at);
        check(reply.opcode == schema.id(route.response));
        check(reply.body.find(secret) == std::string::npos);
        return schema.decode(route.response, reply.body);
    };
    auto issue = [&](const Json& input) { return send(one, begin, input); };
    auto body = [&](const Json& issued) { return Json{{"client_version", "7.3.0"}, {"token", issued.at("token")}}; };
    auto invalid = [&](auto code, const char* key, const Json& value) {
        auto bad = request;
        bad[key] = value;
        rejects(code, [&] { issue(bad); });
    };
    invalid("UID_MISMATCH", "account_uid", "10002");
    invalid("UID_MISMATCH", "uid", 52);
    invalid("UNKNOWN_APPLICATION", "auth_appid", "invalid");
    invalid("UNKNOWN_EDITION", "channel_id", 3);
    invalid("REGION_UNAVAILABLE", "sub_channel_id", 2);
    invalid("CLIENT_VERSION_MISMATCH", "client_version", "1");
    for (const auto* name : {"account_token", "client_rand_key", "device_name", "key_id"})
        invalid("INVALID_FIELDS", name, "invalid");
    rejects("UNSUPPORTED_PACKET", [&] { send(one, {begin.request, "MissingResponse"}, request); });
    rejects("CONNECTION_REQUIRED", [&] { gateway.status(one, zero); });

    const auto grant = issue(request);
    const auto state = gateway.status(one, zero);
    check(grant.at("uid") == one.uid && grant.at("account_uid") == "10001");
    check(grant.at("channel_id") == 2 && grant.at("tag") == state.at("enterSceneToken"));
    check(state.at("ticketRequired") == true && state.at("edition") == "CN" && state.at("region") == "east");
    const auto ticket = grant.at("token").get<std::string>();
    check(ticket.starts_with("local.") && ticket.size() == 70 && state.dump().find(ticket) == std::string::npos);
    rejects("ENTRY_TICKET_REQUIRED", [&] { send(one, login, no_ticket); });
    rejects("ENTRY_TICKET_REQUIRED", [&] { gateway.web(one, setup, zero); });
    check(gateway.begin(one, setup, zero) == state);
    rejects("CONNECTION_REQUIRED", [&] { send(fresh, login, body(grant)); });
    const auto b = send(two, begin, request);
    rejects("INVALID_ENTRY_TICKET", [&] { send(two, login, body(grant)); });
    rejects("INVALID_ENTRY_TICKET", [&] { send(one, login, body(b)); });
    auto different = request;
    different["channel_id"] = 1;
    rejects("CONNECTION_IN_USE", [&] { issue(different); });
    const auto newer = issue(request);
    check(newer.at("tag") == grant.at("tag") && newer.at("token") != ticket);
    rejects("INVALID_ENTRY_TICKET", [&] { send(one, login, body(grant)); });
    rejects("ENTRY_TICKET_EXPIRED", [&] { send(one, login, body(newer), 30s); });
    check(gateway.status(one, zero + 30s).at("phase") == "connected");
    const auto renewed = send(one, begin, request, 31s);
    const auto attempt = body(renewed);
    const auto accepted = send(one, login, attempt, 33s);
    check(accepted.at("target_uid") == one.uid && !accepted.contains("token"));
    check(send(one, login, attempt, 34s) == accepted);
    rejects("CONNECTION_SEQUENCE", [&] { send(one, begin, request, 34s); });
    check(!gateway.status(one, zero + 35s).contains("ticketRequired"));
    send(one, ready, {{"enter_scene_token", renewed.at("tag")}}, 36s);
    rejects("CONNECTION_SEQUENCE", [&] { send(one, login, attempt, 37s); });
    gateway.close(one);
    const auto os = send(one, begin, different, 38s);
    check(gateway.status(one, zero + 38s).at("region") == "west");
    rejects("INVALID_ENTRY_TICKET", [&] { send(one, login, attempt, 39s); });
    check(send(one, login, body(os), 40s).at("target_uid") == one.uid);
    check(gateway.web(one, {{"edition", "OS"}, {"region", "west"}, {"version", "7.3.0"}}, zero + 41s)
              .at("phase") == "ready");
}

void delayed_entry() {
    Temporary temp;
    const auto file = temp.root / "rotation.sqlite";
    storage::Repository dispatch(file), game(file);
    dispatch.create_account("rotation", "temporary-test", one.uid);
    const auto original = dispatch.login("rotation", "temporary-test").value();
    const Access old{one.uid, original.account.id, original.token};
    unsigned checks = 0;
    bool unavailable = false;
    Connections gateway(discovery, [&](Access request) {
        ++checks;
        if (unavailable) throw storage::CapacityReached("simulated unavailable authority");
        const auto current = game.validate(request.token);
        return current && current->uid == request.uid && current->id == request.account;
    }, 1);
    gateway.web(old, setup);
    Registry schema;
    constexpr ConnectionRoute begin{"GetPlayerTokenReq", "GetPlayerTokenRsp"};
    const Json request{{"auth_appid", "io.xiaohua.astaps"}, {"client_version", "7.3.0"},
                       {"channel_id", 2}, {"sub_channel_id", 1}};
    auto issue = [&](Access session) {
        return gateway.answer(schema, session, begin, request, {});
    };

    // Pause requests after successful transport authentication. Login and
    // publish on another thread using a separate database handle. Always
    // release the waiter (broken promise on failure) before joining it.
    const auto authenticated = game.validate(old.token);
    check(authenticated && authenticated->uid == old.uid && authenticated->id == old.account);
    std::future<void> delayed;
    std::promise<void> resume;
    delayed = std::async(std::launch::async, [&, ready = resume.get_future()]() mutable {
        ready.get();
        rejects("SESSION_REQUIRED", [&] { gateway.begin(old, setup); });
        auto restart = setup;
        restart["restart"] = true;
        rejects("SESSION_REQUIRED", [&] { gateway.web(old, restart); });
        rejects("SESSION_REQUIRED", [&] { issue(old); });
        gateway.close(old);
    });
    const auto updated = dispatch.login("rotation", "temporary-test").value();
    const Access next{one.uid, updated.account.id, updated.token};
    const auto expected = gateway.web(next, setup);
    resume.set_value();
    delayed.get();
    gateway.touch(next);
    check(gateway.status(next) == expected && checks == 5);
    rejects("CONNECTION_REQUIRED", [&] { gateway.status(old); });

    // Validate the complete principal. Exceptions must leave the previous
    // scene untouched and release both locks.
    rejects("SESSION_REQUIRED", [&] { gateway.begin({next.uid, next.account + 1, next.token}, setup); });
    rejects("SESSION_REQUIRED", [&] { gateway.web({two.uid, next.account, next.token}, setup); });
    unavailable = true;
    try { issue(next); check(false); } catch (const storage::CapacityReached&) {}
    unavailable = false;
    check(gateway.status(next) == expected);
    gateway.close(next);
    rejects("SESSION_REQUIRED", [&] { gateway.begin(old, setup); });
    const auto ticket = issue(next);
    const auto grant = schema.decode(begin.response, ticket.body);
    check(grant.at("tag") == gateway.status(next).at("enterSceneToken"));
    // Expire only this fixture's session without waiting for a real clock
    // boundary. Matching the in-memory owner must never bypass revalidation.
    {
        sqlite3* db = nullptr;
        const auto path = file.u8string();
        const auto rc = sqlite3_open_v2(reinterpret_cast<const char*>(path.c_str()), &db, SQLITE_OPEN_READWRITE, nullptr);
        std::unique_ptr<sqlite3, decltype(&sqlite3_close_v2)> close(db, sqlite3_close_v2);
        check(rc == SQLITE_OK);
        check(sqlite3_exec(db, "UPDATE sessions SET expires_at=1", nullptr, nullptr, nullptr) == SQLITE_OK);
        check(sqlite3_changes(db) == 1);
    }
    check(!game.validate(next.token));
    rejects("SESSION_REQUIRED", [&] { gateway.begin(next, setup); });
    rejects("SESSION_REQUIRED", [&] { gateway.web(next, setup); });
    rejects("SESSION_REQUIRED", [&] { issue(next); });
    check(dispatch.revoke(next.token));
    rejects("SESSION_REQUIRED", [&] { issue(next); });
    gateway.close(next);
    rejects("CONNECTION_REQUIRED", [&] { gateway.status(next); });
}

void presence() {
    Temporary temp;
    const auto file = temp.root / "playing.sqlite";
    storage::Repository db(file);
    domain::Players players(db);
    social::Service service(file);
    Registry schema;
    Connections gateway(discovery);
    Dispatcher packets(schema, players, &service, &gateway);
    auto login = [&](int uid) {
        const auto name = "member-only-" + std::to_string(uid);
        db.create_account(name, "temporary-test", uid);
        return db.login(name, "temporary-test").value();
    };
    const auto a = login(51), b = login(52);
    const Access viewer{51, a.account.id, a.token}, peer{52, b.account.id, b.token};
    players.administer(52, "profile.update", {{"nickname", "Courier"}, {"signature", "private"}, {"level", 7},
                                              {"avatarId", 12}});
    const auto send = [&](const char* name, const Access& user) {
        const Frame request{schema.id(name).value(), schema.encode("PacketHead", {{"client_sequence_id", 7}}),
                            schema.encode(name, Json::object())};
        auto reply = packets.dispatch(user.uid, Frame::parse(request.serialize()), {}, &user);
        const auto frame = Frame::parse(reply.frame.serialize());
        check(!reply.revision && schema.decode("PacketHead", frame.header).at("client_sequence_id") == 7);
        const auto response = std::string(name, std::string_view(name).size() - 3) + "Rsp";
        check(schema.name(frame.opcode) == response);
        return schema.decode(response, frame.body);
    };
    auto list = [&] { return send("GetOnlinePlayerListReq", viewer); };
    rejects("CONNECTION_REQUIRED", list);
    gateway.begin(viewer, setup);
    rejects("SCENE_NOT_READY", list);
    gateway.web(viewer, setup);
    gateway.web(peer, setup);
    check(list().empty());
    gateway.visibility(peer, {{"visible", true}});
    const Json card{{"uid", 52}, {"nickname", "Courier"}, {"avatar_id", 12}, {"player_level", 7}};
    check(list() == Json{{"player_info_list", Json::array({card})}});
    service.execute(52, "friend.block", {{"targetUid", 51}});
    check(list().empty());
    service.execute(52, "friend.unblock", {{"targetUid", 51}});
    check(db.revoke(b.token) && list().empty());
    check(db.revoke(a.token));
    rejects("SESSION_REQUIRED", list);

    // A real authenticated heartbeat renews a ready peer. Merely appearing
    // in another player's directory does not prolong that peer's lifetime.
    const auto c = db.login("member-only-51", "temporary-test").value();
    const auto d = db.login("member-only-52", "temporary-test").value();
    const Access reader{51, c.account.id, c.token}, sender{52, d.account.id, d.token};
    const auto now = Connections::Clock::now();
    gateway.web(reader, setup, now);
    gateway.web(sender, setup, now - 200s);
    gateway.visibility(sender, {{"visible", true}}, now - 200s);
    send("PingReq", sender);
    check(gateway.online(reader, service, 0, now + 150s).at("players").size() == 1);
    check(gateway.online(reader, service, 0, now + 310s).at("players").empty());
}
} // namespace

int main() {
    timeout();
    lifecycle();
    local_entry();
    delayed_entry();
    presence();
    std::cout << "Verified session binding, region selection, scene sequence, snapshot and reconnect\n";
}
