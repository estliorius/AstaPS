#include "packet_fixture.hpp"
#include "../src/protocol/estates.hpp"

using namespace io::xiaohua;
using namespace io::xiaohua::testing;

int main() {
    PacketFixture<> f(examples({"housing.json", "estates.json"}));
    constexpr auto init = "HomeSceneInitFinishReq", transfer = "HomeTransferReq", jump = "HomeSceneJumpReq",
                   choose = "HomeChooseModuleReq", change = "HomeChangeModuleReq", seen = "HomeModuleSeenReq",
                   unchanged = "HomeSaveArrangementNoChangeReq", position = "ScenePlayerLocationNotify";
    const Json module{{"module_id", 2}}, first{{"target_module_id", 1}}, second{{"target_module_id", 2}};
    const Json pair{{"seen_module_id_list", Json::array({1, 2})}}, enter{{"is_enter_room_scene", true}};
    const Json door{{"_is_transfer_to_main_house_point", true}}, same{{"scene_id", 301}};
    const auto uid = f.uid;
    auto act = [&](string_view action, const Json& args) { f.players.execute(uid, action, args); };
    auto edit = [&] {
        act("home.edit", {{"enabled", true}});
        act("home.editReady", empty);
    };
    f.denied(init, empty, "HOME_REQUIRED");
    act("home.enter", empty);
    f.denied(choose, module, "HOME_COMFORT_REQUIRED");
    f.denied(change, second, "HOME_MODULE_LOCKED");
    f.denied(seen, pair, "HOME_MODULE_LOCKED");
    f.denied(unchanged, same, "HOME_EDIT_REQUIRED");
    f.db.update_player(uid, [](Json& state) { state["housing"]["furniture"]["801"] = 1; });
    edit();
    const Json bench{{"furnitureId", 801}, {"x", 3}, {"z", 1}, {"rotation", 0}};
    act("home.arrange", {{"placements", Json::array({bench})}});
    f.denied(unchanged, same, "HOME_LAYOUT_CHANGED");
    act("home.edit", {{"enabled", false}});
    edit();
    f.denied(unchanged, {{"scene_id", 311}}, "UNKNOWN_HOME_SCENE");
    require(f.send(unchanged, same) == same);
    require(f.players.get(uid).state.at("housing").at("mode") == "view");
    const auto entry = f.send(init, empty, true, "HomeMarkPointNotify").at("mark_point_data_list").front();
    require(entry.at("scene_id") == 301 && entry.at("module_id") == 1 && entry.contains("safe_point_pos"));
    const auto item = entry.at("furniture_list").front();
    require(item.at("guid") == 1 && item.at("furniture_id") == 801);
    f.denied(choose, module, "HOME_VISIT_REQUIRED");
    f.denied(transfer, empty, "UNKNOWN_HOME_POINT");
    f.denied(transfer, {{"guid", 1}, {"is_transfer_to_safe_point", true}}, "UNKNOWN_HOME_POINT");
    f.denied(transfer, {{"guid", 99}}, "UNKNOWN_HOME_POINT");
    const auto nearby = f.send(transfer, {{"guid", 1}}, true, position);
    require(nearby.at("scene_id") == 301 && nearby.at("player_loc_list").front().at("uid") == uid);
    require(nearby.at("player_loc_list").front().at("pos") != item.at("pos"));
    f.denied(jump, enter, "HOME_DOOR_REQUIRED");
    const auto porch = f.send(transfer, door, true, position);
    require(porch.at("player_loc_list").front().at("pos").at("x") == 5);
    require(f.send(jump, enter, true, position).at("scene_id") == 311);
    f.denied(jump, enter, "HOME_ROOM_ACTIVE");
    require(f.send(choose, module) == module);
    f.denied(change, second, "HOME_ROOM_ACTIVE");
    require(f.send(jump, empty, true, position) == porch);
    f.denied(jump, empty, "HOME_ROOM_REQUIRED");
    require(f.send(seen, pair) == pair);
    const auto snapshot = f.players.get(uid);
    require(snapshot.state.at("estates").at("seen").size() == 2);
    require(f.send(change, second) == second);
    f.denied(change, second, "HOME_MODULE_ACTIVE");
    f.denied(transfer, {{"guid", 1}}, "UNKNOWN_HOME_POINT");
    require(f.players.get(uid).state.at("housing").at("placements").empty());
    require(f.send(change, first) == first);
    const auto home = f.players.get(uid).state.at("housing");
    require(home.at("placements") == Json::array({bench}) && home.at("furniture") == Json({{"801", 1}}));
    require(home.at("jobs") == snapshot.state.at("housing").at("jobs"));
    f.uid = f.db.create_account("neighbor", "another test password", 43).uid;
    f.players.execute(f.uid, "home.enter", empty);
    f.denied(change, second, "HOME_MODULE_LOCKED");
    f.denied(transfer, {{"guid", 1}}, "UNKNOWN_HOME_POINT");
    require(f.tested.size() == protocol::handlers::estates_requests.size());
    for (auto name : protocol::handlers::estates_requests) require(f.tested.contains(name));
}
