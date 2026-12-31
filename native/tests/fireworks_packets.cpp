#include "packet_fixture.hpp"
#include "../src/protocol/fireworks.hpp"

using namespace io::xiaohua;
using namespace io::xiaohua::testing;

namespace {
Json effect(int id, int color, int height) {
    return {{"fireworks_reform_data", {{"id", id}, {"reform_param_list", Json::array({
        {{"type", "FireworksReformParamType_FIREWORKS_REFORM_PARAM_COLOR"}, {"value", color}},
        {{"type", "FireworksReformParamType_FIREWORKS_REFORM_PARAM_HEIGHT"}, {"value", height}},
        {{"type", "FireworksReformParamType_FIREWORKS_REFORM_PARAM_SIZE"}, {"value", 1}}
    })}}}};
}
} // namespace

int main() {
    auto rules = examples({"scenes.json", "devices.json", "fireworks.json"});
    rules["scenes"]["1"]["onFireworks"]["951"] = Json::array({{{"op", "flag"}, {"flagId", 961}}});
    PacketFixture<> f(rules);
    constexpr auto edit = "ReformFireworksReq", launch = "LaunchFireworksReq";
    constexpr auto details = "FireworksReformDataNotify", launched = "FireworksLaunchDataNotify";
    const auto first = effect(9511, 1, 1), last = effect(9512, 3, 3);
    const Json scheme{{"scheme_id", 951}, {"fireworks_id_list", {9511, 9512}},
        {"launch_param_list", Json::array({
            {{"type", "FireworksLaunchParamType_FIREWORKS_LAUNCH_PARAM_REPEAT"}, {"value", 2}},
            {{"type", "FireworksLaunchParamType_FIREWORKS_LAUNCH_PARAM_INTEVAL"}, {"value", 2}}
        })}};
    const Json request{{"scheme_data", scheme}};
    f.denied(edit, first, "WRONG_SCENE");
    f.players.administer(f.uid, "avatar.grant", {{"avatarId", 7}});
    f.players.execute(f.uid, "scene.enter", {{"sceneId", 1}});
    f.denied(edit, first, "FIREWORKS_LOCKED");
    f.players.execute(f.uid, "scene.interact", {{"entityId", 11}});
    f.denied(edit, effect(9511, 5, 1), "INVALID_EFFECT");
    f.denied(edit, effect(9512, 3, -2), "OUT_OF_RANGE");
    f.denied(edit, effect(9999, 1, 1), "UNKNOWN_EFFECT");
    auto bad = first;
    bad["fireworks_reform_data"]["reform_param_list"][1]["type"] =
        "FireworksReformParamType_FIREWORKS_REFORM_PARAM_COLOR";
    f.denied(edit, bad, "INVALID_EFFECT");
    const auto saved = f.send(edit, first, true, details);
    require(saved.at("fireworks_reform_data_list") == Json::array({first.at("fireworks_reform_data")}));
    f.denied(edit, first, "FIREWORKS_UNCHANGED");
    f.denied(launch, request, "FIREWORKS_INCOMPLETE");
    require(f.send(edit, last, true, details).at("fireworks_reform_data_list").front() ==
            last.at("fireworks_reform_data"));
    bad = request;
    bad["scheme_data"]["fireworks_id_list"] = {9511, 9511};
    f.denied(launch, bad, "FIREWORKS_ORDER");
    bad = request;
    bad["scheme_data"]["launch_param_list"][0]["type"] = "FireworksLaunchParamType_FIREWORKS_LAUNCH_PARAM_DELAY";
    f.denied(launch, bad, "INVALID_EFFECT");
    f.denied(launch, request, "INSUFFICIENT_ITEMS");
    f.players.administer(f.uid, "inventory.give", {{"items", {{"101", 5}}}});
    const auto before = f.players.get(f.uid);
    const Json args{{"schemeId", 951}, {"effectIds", {9511, 9512}}, {"repeat", 2}, {"interval", 2}};
    try {
        f.players.execute_many(f.uid, "fireworks.launch", Json::array({args, args}), before.version);
        require(false);
    } catch (const domain::Error& error) {
        require(string_view(error.what()) == "FIREWORKS_ACTIVE");
    }
    const auto rollback = f.players.get(f.uid);
    require(rollback.version == before.version && rollback.state == before.state);
    const auto reply = f.send(launch, request, true, launched);
    require(reply.at("last_use_scheme_id") == 951 && reply.at("scheme_data_list") == Json::array({scheme}));
    const auto after = f.players.get(f.uid);
    require(after.state.at("inventory").at("101") == 3 && after.state.at("scene").at("flags").at("961") == true);
    const auto& display = after.state.at("fireworks").at("show");
    require(display.at("endsAt").get<std::int64_t>() - display.at("startedAt").get<std::int64_t>() == 8);
    require(display.at("frames").size() == 2 && display.at("frames").front().at("color") == 1);
    try {
        f.dispatcher.dispatch(f.uid, f.frame(launch, request), before.version);
        require(false);
    } catch (const storage::Conflict&) {}
    require(f.players.get(f.uid).state == after.state);
    require(f.tested.size() == protocol::handlers::fireworks_requests.size());
    for (auto name : protocol::handlers::fireworks_requests) require(f.tested.contains(name));
}
