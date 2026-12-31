#include <io/xiaohua/protocol/connection.hpp>
#include <iostream>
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
} // namespace

int main() {
    timeout();
    lifecycle();
    std::cout << "Verified session binding, region selection, scene sequence, snapshot and reconnect\n";
}
