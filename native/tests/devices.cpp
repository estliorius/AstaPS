#include "example_rules.hpp"
#include <io/xiaohua/domain/devices.hpp>
#include <io/xiaohua/domain/navigation.hpp>
#include <io/xiaohua/domain/scenes.hpp>

using namespace io::xiaohua;
using namespace io::xiaohua::testing;

int main() {
    auto rules = examples({"scenes.json", "world.json", "facilities.json", "hazards.json", "devices.json"});
    domain::devices::validate(empty);
    domain::scenes::validate(rules);
    domain::devices::validate(rules);
    auto invalid = [&](const Json& bad, string_view code) {
        try {
            domain::devices::validate(bad);
            require(false);
        } catch (const domain::Error& error) {
            if (error.what() != code) throw;
        }
    };
    auto bad = rules;
    bad["devices"]["601"]["position"] = {7, 0, 0};
    invalid(bad, "DEVICE_SITE_CONFLICT");
    bad = rules;
    bad["devices"]["602"]["position"] = {0, 0, 0};
    invalid(bad, "DEVICE_SITE_CONFLICT");
    bad = rules;
    bad["devices"]["603"]["route"] = Json::array({Json::array({0, 0, -2})});
    invalid(bad, "SCENE_STEP_TOO_LARGE");
    bad = rules;
    bad["devices"]["602"]["requiresFlag"] = 99999;
    invalid(bad, "UNKNOWN_SCENE_FLAG");
    bad = rules;
    auto& blocks = bad["scenes"]["1"]["obstacles"];
    for (int i = 0; i < 32; ++i) blocks.push_back({{"min", {10, 0, 1}}, {"max", {10, 0, 2}}});
    invalid(bad, "TOO_MANY_DEVICES");

    auto state = Json::parse(R"({"inventory":{"101":10},"world":{"activeAvatarId":7,"avatars":{"7":{}}}})");
    std::int64_t now = 100;
    domain::Signals signals;
    auto run = [&](string_view action, const Json& args) {
        signals.clear();
        if (domain::devices::apply(state, action, args, rules, now, false, signals)) return;
        auto adjusted = domain::devices::overlay(state, rules, now);
        require(domain::scenes::apply(state, action, args, adjusted ? *adjusted : rules, now, false, signals));
    };
    auto denied = [&](string_view name, const Json& args, string_view code,
                      std::source_location at = std::source_location::current()) {
        const auto before = state;
        try {
            run(name, args);
        } catch (const domain::Error& error) {
            if (error.what() != code) throw;
            require(state == before && signals.empty(), at);
            return;
        }
        require(false, at);
    };
    const Json light{{"deviceId", 601}}, barrier{{"deviceId", 602}}, platform{{"deviceId", 603}};
    const Json center{{"position", {-4, 0, 0}}}, start{{"position", {0, 0, 0}}};
    auto instance = [&](const char* id) {
        return state.at("devices").at("instances").at(id).at("entityId").get<int>();
    };
    run("scene.enter", {{"sceneId", 1}});
    denied("devices.place", barrier, "DEVICE_FLAG_REQUIRED");
    denied("devices.place", {{"deviceId", 602}, {"position", {-2, 0, 1}}}, "INVALID_FIELDS");
    run("scene.interact", {{"entityId", 11}});
    run("devices.place", barrier);
    require(!domain::devices::overlay(state, rules, now));
    denied("devices.place", barrier, "DEVICE_ALREADY_PLACED");
    const auto view = domain::devices::visible(state, rules, now);
    require(view.size() == 1 && view.front().at("deviceId") == 602 && view.front().at("state") == 1);
    require(view.front().at("available") == true && view.front().at("id") == instance("602"));
    const auto wall = instance("602");
    const Json enable{{"entityId", wall}, {"enabled", true}}, disable{{"entityId", wall}, {"enabled", false}};
    run("scene.move", center);
    denied("devices.set", enable, "DEVICE_OCCUPIED");
    run("scene.move", start);
    run("devices.set", enable);
    require(signals.size() == 1 && signals.front().type == "device.activate" && signals.front().id == 602);
    const auto blocked = domain::devices::visible(state, rules, now);
    require(blocked.front().at("state") == 2 && blocked.front().at("available") == false);
    denied("scene.move", center, "SCENE_OBSTRUCTED");
    denied("devices.set", disable, "DEVICE_COOLDOWN");
    const auto adjusted = domain::devices::overlay(state, rules, now);
    require(adjusted && !rules.at("scenes").at("1").contains("obstacles"));
    const auto path = domain::navigation::path(state, *adjusted, 1, Json::array({-6, 0, 0}));
    require(path.size() > 1);
    auto outsider = state;
    outsider.erase("devices");
    require(!domain::devices::overlay(outsider, rules, now));
    for (const auto& corner : path) run("scene.move", {{"position", corner}});
    require(state.at("scene").at("position") == Json::array({-6, 0, 0}));
    now += 2;
    require(domain::devices::visible(state, rules, now).front().at("available") == true);
    run("devices.set", disable);
    run("devices.remove", {{"entityId", wall}});
    require(state.at("inventory").at("101") == 9);
    denied("devices.remove", {{"entityId", wall}}, "DEVICE_NOT_FOUND");
    run("scene.move", {{"position", {-2, 0, 0}}});
    run("devices.place", barrier);
    denied("devices.set", enable, "DEVICE_NOT_FOUND");
    run("devices.set", {{"entityId", instance("602")}, {"enabled", true}});
    require(signals.empty());
    const auto stopped = state.at("scene");
    now += 180;
    const auto frozen = state;
    require(domain::devices::visible(state, rules, now).empty() && state == frozen);
    require(!domain::devices::overlay(state, rules, now) && state.at("scene") == stopped);
    denied("devices.set", {{"entityId", instance("602")}, {"enabled", false}}, "DEVICE_EXPIRED");
    run("scene.move", center);
    run("scene.move", start);
    run("devices.place", platform);
    const Json go{{"entityId", instance("603")}, {"enabled", true}};
    const Json back{{"entityId", instance("603")}, {"enabled", false}};
    denied("devices.set", go, "DEVICE_POSITION_REQUIRED");
    run("scene.move", {{"position", {0, 0, 3}}});
    require(domain::devices::visible(state, rules, now).front().at("available") == false);
    denied("devices.set", go, "DEVICE_LAMP_REQUIRED");
    run("scene.move", start);
    run("devices.place", light);
    require(signals.size() == 1 && signals.front().id == 601);
    run("scene.move", {{"position", {0, 0, 3}}});
    const auto snapshot = domain::devices::visible(state, rules, now);
    require(snapshot.size() == 2 && snapshot.back().at("deviceId") == 603 && snapshot.back().at("available") == true);
    auto& scene = rules["scenes"]["1"];
    scene["zones"].push_back(Json::parse(R"({"position":[-3,0,3],"range":1,"onEnter":[{"op":"flag","flagId":991}]})"));
    scene["obstacles"] = Json::parse(R"([{"min":[-5,0,3],"max":[-5,0,3]}])");
    denied("devices.set", go, "SCENE_OBSTRUCTED");
    scene.erase("obstacles");
    state["facilities"]["vehicle"]["aboard"] = true;
    denied("devices.set", go, "FACILITY_OCCUPIED");
    state.erase("facilities");
    run("devices.set", go);
    require(signals.size() == 2 && signals.back().id == 603);
    require(state.at("scene").at("flags").at("991") == true && state.at("scene").at("position") == Json::array({-6, 0, 3}));
    run("devices.remove", {{"entityId", instance("601")}});
    denied("devices.set", back, "DEVICE_COOLDOWN");
    now += 3;
    run("devices.set", back);
    require(state.at("scene").at("position") == Json::array({0, 0, 3}));
    rules["devices"]["603"]["name"] = "新版浮台";
    denied("devices.set", go, "DEVICE_CHANGED");
    rules.erase("devices");
    run("devices.remove", {{"entityId", instance("603")}});
    require(state.at("devices").at("instances").empty() && state.at("devices").at("activated").size() == 3);
}
