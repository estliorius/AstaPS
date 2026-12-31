#include "example_rules.hpp"
#include <io/xiaohua/domain/facilities.hpp>
#include <io/xiaohua/domain/housing.hpp>
#include <io/xiaohua/domain/scenes.hpp>

using namespace io::xiaohua;
using namespace io::xiaohua::testing;

int main() {
    auto rules = examples({"scenes.json", "housing.json", "facilities.json"});
    domain::scenes::validate(rules);
    domain::housing::validate(rules);
    domain::facilities::validate(rules);
    domain::facilities::validate(empty);
    auto state = Json::parse(R"({"inventory":{"101":24},"world":{"activeAvatarId":7,"avatars":{"7":{}}}})");
    std::int64_t now = 100;
    domain::Signals events;
    auto run = [&](string_view name, const Json& args = empty) {
        domain::Signals signals;
        if (!domain::facilities::apply(state, name, args, rules, now, false, signals) &&
            !domain::scenes::apply(state, name, args, rules, now, false, signals))
            require(domain::housing::apply(state, name, args, rules, now, false));
        domain::facilities::after(state, name, signals);
        events = signals;
    };
    auto denied = [&](string_view name, const Json& args, string_view code,
                      std::source_location at = std::source_location::current()) {
        const auto before = state;
        try {
            domain::Signals signals;
            try {
                domain::facilities::apply(state, name, args, rules, now, false, signals);
            } catch (...) {
                require(signals.empty(), at);
                throw;
            }
        } catch (const domain::Error& error) {
            if (code != error.what()) throw;
            require(before == state, at);
            return;
        }
        require(false, at);
    };
    const Json chair{{"chairId", 61}}, tree{{"treeId", 71}}, order{{"itemId", 42}, {"count", 3}};
    denied("facilities.reserve", chair, "NO_ACTIVE_SCENE");
    run("scene.enter", {{"sceneId", 1}});
    denied("facilities.sit", chair, "CHAIR_NOT_RESERVED");
    run("facilities.reserve", chair);
    require(!domain::facilities::occupied(state));
    denied("facilities.reserve", chair, "CHAIR_RESERVED");
    now += 15;
    denied("facilities.sit", chair, "CHAIR_EXPIRED");
    run("facilities.reserve", chair);
    run("scene.move", {{"position", {1, 0, 0}}});
    denied("facilities.sit", chair, "CHAIR_NOT_RESERVED");
    run("facilities.reserve", chair);
    run("facilities.sit", chair);
    require(domain::facilities::occupied(state) && state.at("scene").at("position") == Json::array({0, 0, 0}));
    denied("facilities.harvest", tree, "FACILITY_OCCUPIED");
    const auto config = rules.at("facilities");
    rules.erase("facilities");
    run("facilities.stand", chair);
    rules["facilities"] = config;
    require(!domain::facilities::occupied(state));
    rules["scenes"]["1"]["obstacles"] = Json::parse(R"([{"min":[0,0,1],"max":[0,0,1]}])");
    denied("facilities.harvest", tree, "SCENE_OBSTRUCTED");
    rules["scenes"]["1"].erase("obstacles");
    rules["economy"] = {{"slots", 1}};
    denied("facilities.harvest", tree, "INVENTORY_FULL");
    rules.erase("economy");
    run("facilities.harvest", tree);
    require(state.at("inventory").at("42") == 2);
    denied("facilities.harvest", tree, "TREE_COOLDOWN");
    denied("facilities.exchange", order, "HOME_REQUIRED");
    run("home.enter");
    rules["economy"] = {{"stackLimit", 4}};
    denied("facilities.exchange", order, "STACK_LIMIT");
    rules.erase("economy");
    run("facilities.exchange", order);
    require(state.at("inventory").at("42") == 5 && state.at("inventory").at("101") == 18);
    denied("facilities.exchange", order, "LIMIT_REACHED");
    now += 30;
    run("facilities.harvest", tree);
    now = 72000;
    run("facilities.exchange", order);
    require(state.at("inventory").at("42") == 10 && domain::facilities::wood_used(state, "42", now) == 3);
    --now;
    denied("facilities.harvest", tree, "CLOCK_ROLLBACK");
    ++now;

    const Json create{{"vehicleId", 81}, {"stationId", 1}}, car{{"entityId", 1000001}};
    const Json outward{{"entityId", 1000001}, {"stationId", 3}}, back{{"entityId", 1000001}, {"stationId", 1}};
    denied("facilities.create", {{"vehicleId", 81}, {"stationId", 3}}, "ENTITY_TOO_FAR");
    run("facilities.create", create);
    denied("facilities.ride", outward, "NOT_ABOARD");
    run("facilities.board", car);
    require(domain::facilities::occupied(state));
    // Force a script on the first leg and a blocked second leg. Neither
    // the position nor flag nor emitted event may escape the failed ride.
    auto& scene = rules["scenes"]["1"];
    scene["zones"].push_back(Json::parse(R"({"position":[4,0,0],"range":1,"onEnter":[{"op":"flag","flagId":501}]})"));
    scene["obstacles"] = Json::parse(R"([{"min":[5,0,0],"max":[5,0,0]}])");
    try {
        domain::facilities::validate(rules);
        require(false);
    } catch (const domain::Error& error) {
        require(string_view(error.what()) == "SCENE_OBSTRUCTED");
    }
    denied("facilities.ride", outward, "SCENE_OBSTRUCTED");
    scene.erase("obstacles");
    run("facilities.ride", outward);
    require(state.at("scene").at("position") == Json::array({7, 0, 0}));
    require(state.at("scene").at("flags").contains("501") && !events.empty());
    require(state.at("scene").at("regions").at("71").at("visits") == 1);
    denied("facilities.ride", back, "VEHICLE_COOLDOWN");
    now += 3;
    run("facilities.ride", back);
    run("facilities.leave", car);
    run("facilities.dismiss", car);
    run("facilities.create", create);
    denied("facilities.board", car, "UNKNOWN_VEHICLE");
    run("facilities.board", {{"entityId", 1000002}});
    denied("facilities.ride", {{"entityId", 1000002}, {"stationId", 2}}, "VEHICLE_COOLDOWN");
    rules["facilities"].erase("vehicles");
    run("facilities.leave", {{"entityId", 1000002}});
    run("facilities.reserve", chair);
    domain::facilities::after(state, "scene.interact", {{"scene.enter", 2}});
    require(!state.at("facilities").contains("vehicle") && !state.at("facilities").contains("chair"));
    run("facilities.reserve", chair);
    run("facilities.sit", chair);
    domain::facilities::after(state, "waypoint.teleport", {});
    require(!domain::facilities::occupied(state) && state.at("facilities").contains("trees"));
}
