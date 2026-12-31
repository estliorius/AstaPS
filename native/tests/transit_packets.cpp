#include "packet_fixture.hpp"
#include "../src/protocol/transit.hpp"

using namespace io::xiaohua;
using namespace io::xiaohua::testing;

int main() {
    PacketFixture<> f(examples({"housing.json", "facilities.json", "scenes.json", "devices.json", "transit.json"}));
    const auto uid = f.uid;
    constexpr auto call = "SnezhnayaTrainCallReq", ride = "SnezhnayaTrainSetDestReq", layer = "_EnterMapLayerReq";
    const Json board{{"vine_man_run_platform", {{"track_id", 81}}}}, branch{{"vine_man_run_platform", {{"track_id", 82}}}};
    const Json main_map{{"_map_layer_id", 91}}, side_map{{"_map_layer_id", 92}};
    const Json travel{{"source_id", 811}, {"dest_id", 813}};
    f.denied(call, board, "NO_ACTIVE_SCENE");
    f.players.execute(uid, "scene.enter", {{"sceneId", 1}});
    f.denied(call, board, "EMPTY_ROSTER");
    f.players.administer(uid, "avatar.grant", {{"avatarId", 7}});
    f.denied(layer, side_map, "MAP_LAYER_LOCKED");
    require(f.send(layer, main_map, true, "EnterMapLayerRsp").empty());
    f.denied(call, branch, "MAP_LAYER_LOCKED");
    f.denied("CreateVehicleReq", {{"vehicle_id", 82}, {"scene_point_id", 1}}, "MAP_LAYER_LOCKED");
    auto bad = board;
    bad["vine_man_run_platform"]["speed"] = 99;
    f.denied(call, bad, "INVALID_FIELDS");
    bad = board;
    bad["vine_man_run_platform"]["start_index"] = 1;
    f.denied(call, bad, "STATION_REQUIRED");
    require(f.send(call, board).empty());
    require(f.players.get(uid).state.at("facilities").at("vehicle").at("aboard") == true);
    f.denied(call, board, "VEHICLE_EXISTS");
    bad = travel;
    bad["station_id_list"] = {811, 813};
    f.denied(ride, bad, "INVALID_TRANSIT_PATH");
    bad = travel;
    bad["curve_group_list"] = Json::parse(R"([{"curve_id_list":[8101]},{"curve_id_list":[99]}])");
    f.denied(ride, bad, "INVALID_TRANSIT_PATH");
    const auto outbound = f.send(ride, travel);
    require(outbound.at("station_id_list") == Json::array({811, 812, 813}));
    require(outbound.at("curve_group_list") == Json::parse(R"([{"curve_id_list":[8101]},{"curve_id_list":[8102]}])"));
    require(f.players.get(uid).state.at("scene").at("position") == Json::array({7, 0, 0}));
    require(f.send(layer, side_map, true, "EnterMapLayerRsp").empty());
    const auto state = f.players.get(uid).state;
    require(state.at("transit").at("selected").at("1") == 92 && state.at("transit").at("arrived").size() == 2);
    const auto back = Json::parse(R"({"source_id":813,"dest_id":812,"station_id_list":[813,812],"curve_group_list":[{"curve_id_list":[8102]}]})");
    // Use an explicit future boundary so slow CI cannot make a cooldown test flaky.
    f.db.update_player(uid, [](Json& saved) { saved["facilities"]["rideReadyAt"] = 4102444800LL; });
    f.denied(ride, back, "VEHICLE_COOLDOWN");
    f.db.update_player(uid, [](Json& saved) { saved["facilities"]["rideReadyAt"] = 0; });
    require(f.send(ride, back) == back);
    require(f.send(call, branch).empty());
    const auto joined = f.players.get(uid).state.at("facilities");
    require(joined.at("vehicle").at("vehicleId") == 82 && joined.at("vehicle").at("stationId") == 1);
    require(joined.at("vehicle").at("entityId") != state.at("facilities").at("vehicle").at("entityId"));
    f.db.update_player(uid, [](Json& saved) { saved["facilities"]["rideReadyAt"] = 0; });
    const auto across = f.send(ride, {{"source_id", 812}, {"dest_id", 815}});
    require(across.at("station_id_list") == Json::array({812, 814, 815}));
    require(f.players.get(uid).state.at("scene").at("position") == Json::array({4, 0, 8}));
    f.uid = f.db.create_account("other", "another test password", 43).uid;
    f.players.execute(f.uid, "scene.enter", {{"sceneId", 1}});
    f.denied(layer, side_map, "MAP_LAYER_LOCKED");
    f.denied(ride, travel, "NOT_ABOARD");
    require(f.tested.size() == protocol::handlers::transit_requests.size());
    for (auto name : protocol::handlers::transit_requests) require(f.tested.contains(name));
}
