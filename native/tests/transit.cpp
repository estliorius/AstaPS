#include "example_rules.hpp"
#include <io/xiaohua/domain/devices.hpp>
#include <io/xiaohua/domain/facilities.hpp>
#include <io/xiaohua/domain/scenes.hpp>
#include <io/xiaohua/domain/transit.hpp>

using namespace io::xiaohua;
using namespace io::xiaohua::testing;

int main() {
    auto rules = examples({"housing.json", "facilities.json", "scenes.json", "devices.json", "transit.json"});
    auto& map = rules["scenes"]["1"];
    map["zones"].push_back(Json::parse(R"({"position":[4,0,0],"range":1,"onEnter":[{"op":"flag","flagId":120}]})"));
    domain::scenes::validate(rules);
    domain::facilities::validate(rules);
    domain::devices::validate(rules);
    domain::transit::validate(empty);
    domain::transit::validate(rules);
    require(domain::transit::catalog(rules) == rules.at("transit"));
    auto invalid = [&](const char* path, const Json& value, string_view code) {
        auto bad = rules;
        bad[Json::json_pointer(path)] = value;
        try {
            domain::transit::validate(bad);
            require(false);
        } catch (const domain::Error& e) {
            if (e.what() != code) throw;
        }
    };
    invalid("/transit/tracks/81/curves/1", 8101, "INVALID_TRANSIT_PATH");
    invalid("/transit/tracks/81/stations/1", 998, "UNKNOWN_STATION");
    invalid("/transit/tracks/82/stations/0", 811, "INVALID_TRANSIT_NETWORK");
    invalid("/transit/tracks/82/layerId", 90, "UNKNOWN_MAP_LAYER");
    invalid("/transit/layers/92/requiresArrival", 815, "INVALID_TRANSIT_NETWORK");
    invalid("/transit/layers/92/sceneId", 2, "WRONG_SCENE");
    invalid("/facilities/vehicles/82/stations/0/position", {5, 0, 0}, "INVALID_TRANSIT_NETWORK");

    auto state = Json::parse(R"({"inventory":{},"world":{"activeAvatarId":7,"avatars":{"7":{}}}})");
    domain::Signals signals;
    std::int64_t now = 200;
    const Json call{{"trackId", 81}, {"stationId", 811}}, connect{{"trackId", 82}, {"stationId", 812}};
    const Json outbound{{"sourceId", 811}, {"destId", 813}}, back{{"sourceId", 813}, {"destId", 812}};
    const Json branch{{"sourceId", 812}, {"destId", 815}}, layer{{"layerId", 92}};
    auto run = [&](string_view action, const Json& args) {
        signals.clear();
        domain::transit::before(state, action, args, rules, now);
        if (domain::transit::apply(state, action, args, rules, now, false, signals)) return;
        if (domain::facilities::apply(state, action, args, rules, now, false, signals)) return;
        require(domain::scenes::apply(state, action, args, rules, now, false, signals));
    };
    auto denied = [&](string_view action, const Json& args, string_view code,
                      std::source_location at = std::source_location::current()) {
        const auto before = state;
        try {
            run(action, args);
        } catch (const domain::Error& e) {
            if (e.what() != code) throw;
            require(state == before && signals.empty(), at);
            return;
        }
        require(false, at);
    };
    auto view = [&]() { return domain::transit::visible(state, rules, now); };
    auto car = [&]() { return state.at("facilities").at("vehicle"); };
    auto position = [&]() { return state.at("scene").at("position"); };
    require(view().empty());
    denied("transit.call", call, "NO_ACTIVE_SCENE");
    run("scene.enter", {{"sceneId", 1}});
    const auto before = state;
    require(view().at("layers").size() == 1 && view().at("layerId") == 91 && view().at("stations").size() == 3);
    require(!view().contains("entities") && state == before);
    denied("transit.layer", layer, "MAP_LAYER_LOCKED");
    denied("transit.call", connect, "MAP_LAYER_LOCKED");
    denied("facilities.create", {{"vehicleId", 82}, {"stationId", 1}}, "MAP_LAYER_LOCKED");
    denied("transit.call", {{"trackId", 81}, {"stationId", 813}}, "STATION_REQUIRED");
    denied("transit.call", {{"trackId", 81}, {"startIndex", 1}}, "STATION_REQUIRED");
    denied("transit.ride", outbound, "NOT_ABOARD");
    state["challenge"]["active"] = empty;
    denied("transit.call", call, "BATTLE_IN_PROGRESS");
    state = before;
    state["hazards"]["active"] = empty;
    denied("transit.call", call, "WATER_ACTIVE");
    state = before;
    run("facilities.reserve", {{"chairId", 61}});
    run("facilities.sit", {{"chairId", 61}});
    denied("transit.call", call, "FACILITY_OCCUPIED");
    run("facilities.stand", {{"chairId", 61}});
    run("transit.call", call);
    const auto handle = car().at("entityId");
    require(car().at("aboard") == true && car().at("stationId") == 1);
    denied("transit.call", call, "VEHICLE_EXISTS");
    denied("transit.ride", {{"sourceId", 812}, {"destId", 813}}, "STATION_REQUIRED");
    denied("transit.ride", {{"sourceId", 811}, {"destId", 815}}, "UNKNOWN_STATION");
    auto malformed = outbound;
    malformed["stations"] = {811, 813};
    denied("transit.ride", malformed, "INVALID_TRANSIT_PATH");
    malformed = outbound;
    malformed["curves"] = {8102, 8101};
    denied("transit.ride", malformed, "INVALID_TRANSIT_PATH");

    // Move through the freight zone, then hit a wall in segment two. The
    // passenger, vehicle, intermediate script and emitted signals all roll back.
    map["obstacles"] = Json::parse(R"([{"min":[6,0,0],"max":[6,0,0]}])");
    denied("transit.ride", outbound, "SCENE_OBSTRUCTED");
    map.erase("obstacles");
    require(!state.at("scene").at("flags").contains("120"));
    // Validated deployments normally protect every authorized track. Inject
    // a conflicting legacy instance to check defense at the ride boundary.
    auto& wall = rules["devices"]["602"];
    const auto old = wall;
    wall["position"] = {6, 0, 0};
    state["devices"]["instances"]["602"] = {{"sceneId", 1}, {"kind", "barrier"}, {"enabled", true},
                                          {"definition", wall}, {"expiresAt", now + 1}};
    denied("transit.ride", outbound, "SCENE_OBSTRUCTED");
    ++now;
    run("transit.ride", outbound);
    wall = old;
    require(position() == Json::array({7, 0, 0}) && car().at("stationId") == 3);
    require(signals.size() == 3 && signals.at(0).type == "scene.flag" && signals.at(0).id == 120);
    require(signals.at(1).type == "transit.arrive" && signals.at(1).id == 812 && signals.at(2).id == 813);
    require(state.at("scene").at("regions").at("71").at("inside") == true);
    require(state.at("transit").at("lastTrip").at("stations") == Json::array({811, 812, 813}));
    require(view().at("layers").size() == 2);
    run("transit.layer", layer);
    require(view().at("layerId") == 92 && view().at("tracks").front().at("id") == 82);
    require(position() == Json::array({7, 0, 0}) && car().at("vehicleId") == 81);
    denied("transit.ride", back, "VEHICLE_COOLDOWN");
    now += 3;
    run("transit.ride", back);
    require(signals.empty() && position() == Json::array({4, 0, 0}));
    require(state.at("transit").at("lastTrip").at("curves") == Json::array({8102}));
    const auto ready = state.at("facilities").at("rideReadyAt");
    run("transit.call", connect);
    require(car().at("entityId") != handle && car().at("vehicleId") == 82 && car().at("stationId") == 1);
    require(state.at("facilities").at("rideReadyAt") == ready);
    denied("transit.ride", branch, "VEHICLE_COOLDOWN");
    now += 3;
    state = Json::parse(state.dump());
    run("transit.ride", branch);
    require(position() == Json::array({4, 0, 8}) && signals.size() == 2 && signals.at(1).id == 815);
    require(state.at("transit").at("arrived").size() == 4);
    --now;
    denied("transit.layer", layer, "CLOCK_ROLLBACK");
    ++now;
    run("facilities.leave", {{"entityId", car().at("entityId")}});
    denied("transit.ride", branch, "NOT_ABOARD");
    run("transit.call", {{"trackId", 82}});
    require(car().at("aboard") == true);
    run("facilities.dismiss", {{"entityId", car().at("entityId")}});
    require(!state.at("facilities").contains("vehicle"));
}
