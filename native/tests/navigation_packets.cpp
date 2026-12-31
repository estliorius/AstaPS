#include "../src/protocol/navigation.hpp"

#include <filesystem>
#include <fstream>
#include <set>
#include <source_location>

namespace {
using namespace io::xiaohua;
using domain::Json;
using std::string_view;

void require(bool ok, std::source_location at = std::source_location::current()) {
    if (!ok) throw std::runtime_error("Navigation packet assertion failed at line " + std::to_string(at.line()));
}

Json settings() {
    Json rules = Json::object();
    for (const auto* name : {"navigation.json", "scenes.json"}) {
        std::ifstream input(std::filesystem::path(__FILE__).parent_path().parent_path() / "examples" / name);
        require(input.good());
        rules.update(Json::parse(input));
    }
    rules["navigation"]["secondsPerMinute"] = 3600;
    rules["scenes"]["1"]["navVersion"] = 7;
    rules["scenes"]["1"]["obstacles"] = Json::parse(R"([{"min":[3,-4,-1],"max":[3,4,4]}])");
    return rules;
}
} // namespace

int main() {
    protocol::Registry registry;
    storage::Repository db(":memory:");
    domain::Players players(db, settings());
    protocol::Dispatcher dispatcher(registry, players);
    const auto uid = db.create_account("navigator", "test password", 42).uid;
    std::set<string_view> tested;
    auto frame = [&](string_view request, const Json& input) {
        return protocol::Frame{registry.id(request).value(), {}, registry.encode(request, input)};
    };
    auto denied = [&](string_view request, const Json& input, string_view code) {
        const auto before = players.get(uid);
        try {
            dispatcher.dispatch(uid, frame(request, input),
                                code == "REVISION_REQUIRED" ? std::nullopt : std::optional(before.version));
        } catch (const domain::Error& error) {
            if (code != error.what()) throw;
            const auto after = players.get(uid);
            require(after.version == before.version && after.state == before.state);
            return;
        }
        throw std::runtime_error("Unexpected packet success");
    };
    auto send = [&](string_view request, const Json& input, bool write) {
        auto version = players.get(uid).version;
        if (write) denied(request, input, "REVISION_REQUIRED");
        auto reply = dispatcher.dispatch(uid, frame(request, input), write ? std::optional(version) : std::nullopt);
        const auto response = request == "ClientLockGameTimeNotify" ? std::string("PlayerGameTimeNotify")
            : std::string(request.substr(0, request.size() - 3)) + "Rsp";
        require(registry.name(reply.frame.opcode) == response);
        require(reply.revision == version + write && players.get(uid).version == version + write);
        tested.insert(request);
        return registry.decode(response, reply.frame.body);
    };

    const Json change{{"game_time", 420}, {"extra_days", 1}};
    const Json client{{"game_time", 600}, {"client_game_time", UINT32_MAX}};
    denied("ChangeGameTimeReq", {{"game_time", UINT32_MAX}}, "OUT_OF_RANGE");
    denied("ChangeGameTimeReq", {{"extra_days", 7}}, "TIME_ADVANCE_LIMIT");
    denied("ClientSetGameTimeReq", {{"is_force_set", true}}, "INVALID_FIELDS");
    const auto time = send("ChangeGameTimeReq", change, true);
    require(time.at("cur_game_time") == 420 && time.at("extra_days") == 1);
    require(players.get(uid).state.at("navigation").at("day") == 1);
    const auto pause = send("ClientLockGameTimeNotify", {{"is_lock", true}}, true);
    require(pause.at("game_time") == 420 && pause.at("uid") == uid);
    denied("ClientSetGameTimeReq", client, "CLOCK_PAUSED");
    send("ClientLockGameTimeNotify", Json::object(), true);
    require(send("ClientSetGameTimeReq", client, true) == client);
    require(players.get(uid).state.at("navigation").at("minute") == 600);

    const Json goal{{"x", 8}, {"z", 3}};
    Json query{{"scene_id", 1}, {"destination_pos", Json::array({goal})}, {"query_id", 18}};
    denied("QueryPathReq", query, "NO_ACTIVE_SCENE");
    const Json ready{{"scene_id", 1}, {"version", 7}};
    denied("PathfindingEnterSceneReq", ready, "NO_ACTIVE_SCENE");
    players.execute(uid, "scene.enter", {{"sceneId", 1}});
    denied("PathfindingEnterSceneReq", {{"scene_id", 1}, {"is_editor", true}}, "INVALID_FIELDS");
    denied("ToTheMoonEnterSceneReq", {{"scene_id", 1}, {"version", 6}}, "NAV_VERSION_MISMATCH");
    require(send("PathfindingEnterSceneReq", ready, false).empty());
    query["source_pos"] = {{"x", 1}};
    denied("QueryPathReq", query, "POSITION_MISMATCH");
    query["source_pos"] = Json::object();
    query["destination_pos"].push_back(goal);
    denied("QueryPathReq", query, "INVALID_DESTINATION");
    query["destination_pos"] = Json::array({goal});
    query["query_type"] = "OptionType_OPTION_NORMAL";
    const auto before = players.get(uid);
    const auto path = send("QueryPathReq", query, false);
    query["destination_pos"] = goal;
    require(send("ToTheMoonQueryPathReq", query, false) == path);
    require(before.state == players.get(uid).state);
    require(path.at("query_id") == 18 && path.at("query_status") == "PathStatusType_STATUS_SUCC");
    const auto& corners = path.at("corners");
    require(corners.size() >= 3 && corners.back() == goal);
    for (const auto& pos : corners) {
        players.execute(uid, "scene.move", {{"position", {pos.value("x", 0), pos.value("y", 0), pos.value("z", 0)}}});
    }
    require(players.get(uid).state.at("scene").at("position") == Json::array({8, 0, 3}));
    require(send("ToTheMoonEnterSceneReq", ready, false).empty());
    query.erase("source_pos");
    query["destination_pos"] = {{"x", 1.5}};
    denied("ToTheMoonQueryPathReq", query, "INVALID_POSITION");
    query["destination_pos"] = {{"x", 3}};
    denied("ToTheMoonQueryPathReq", query, "SCENE_OBSTRUCTED");
    query["destination_pos"] = {{"x", 40}};
    denied("ToTheMoonQueryPathReq", query, "OUTSIDE_SCENE");

    require(tested.size() == protocol::handlers::navigation_requests.size());
    for (auto name : protocol::handlers::navigation_requests) require(tested.contains(name));
}
