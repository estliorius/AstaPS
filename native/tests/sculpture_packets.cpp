#include "packet_fixture.hpp"
#include "../src/protocol/sculpture.hpp"

using namespace io::xiaohua;
using namespace io::xiaohua::testing;

int main() {
    auto rules = examples({"scenes.json", "devices.json", "housing.json", "facilities.json", "transit.json", "sculpture.json"});
    rules["scenes"]["1"]["onSculpture"]["961"] = Json::array({{{"op", "flag"}, {"flagId", 971}}});
    PacketFixture<> f(rules);
    constexpr auto choose = "IceCreatureSetTypeGadgetReq", notify = "IceCreatureDataNotify";
    constexpr auto build = "IceCreatureBuildReq", remove = "IceCreatureGadgetRemoveReq", like = "IceCreatureLikeReq";
    const Json model{{"type", 96}, {"gadget_id", 961}, {"auto_replace", "ICE_CREATURE_AUTO_REPLACE_NOT_AUTO_REPLACE"}};
    const Json light{{"gadget_id", 961}, {"map_layer_id", 91}, {"pos", {{"x", 2}, {"z", -1}}},
                     {"rot", {{"y", 90}}}, {"limit_type", "ICE_CREATURE_LIMIT_TYPE_AREA_LIMIT"},
                     {"build_detail", {{"beacon", {{"icon_id", 1}}}}}};
    auto prepare = [&] {
        f.players.administer(f.uid, "avatar.grant", {{"avatarId", 7}});
        f.players.execute(f.uid, "scene.enter", {{"sceneId", 1}});
        f.denied(choose, model, "SCULPTURE_LOCKED");
        f.players.execute(f.uid, "scene.interact", {{"entityId", 11}});
        f.denied(build, light, "SCULPTURE_NOT_SELECTED");
        require(f.send(choose, model, true, notify).at("type_gadget_list") == Json::array({model}));
        f.denied(build, light, "INSUFFICIENT_ITEMS");
        f.players.administer(f.uid, "inventory.give", {{"items", {{"101", 5}}}});
    };
    const auto uid = f.uid;
    f.denied(choose, model, "WRONG_SCENE");
    prepare();
    auto bad = light;
    bad["pos"]["x"] = 1.5;
    f.denied(build, bad, "INVALID_POSITION");
    bad = light;
    bad["rot"]["x"] = 90;
    f.denied(build, bad, "INVALID_SCULPTURE");
    bad = light;
    bad["build_detail"] = {{"decorate", {{"buff_id", 1}}}};
    f.denied(build, bad, "MISSING_FIELD");
    bad = light;
    bad["limit_type"] = "ICE_CREATURE_LIMIT_TYPE_COST_LIMIT";
    f.denied(build, bad, "SCULPTURE_SITE");
    const auto first = f.send(build, light).at("ice_creature_gadget_info");
    require(first.at("creator_uid") == uid && first.at("scene_id") == 1 && first.at("map_layer_id") == 91);
    require(first.at("gadget_id") == 961 && first.at("area_id") == 9611 && first.at("guid").is_string());
    require(first.at("detail").at("build_detail") == light.at("build_detail"));
    require(f.players.get(uid).state.at("scene").at("flags").at("971"));
    const Json heart{{"guid", first.at("guid")}};
    const auto mark = f.send(like, heart);
    require(mark.at("guid") == first.at("guid") && mark.at("like_num") == 1);
    f.denied(like, heart, "SCULPTURE_LIKED");

    // Both players receive the same local handle. Their public references
    // are disjoint, so a foreign GUID cannot alter the matching local work.
    f.uid = f.db.create_account("sculptor", "another test password", 43).uid;
    prepare();
    const auto foreign = f.send(build, light).at("ice_creature_gadget_info");
    require(foreign.at("entity_id") == first.at("entity_id") && foreign.at("guid") != first.at("guid"));
    f.denied(like, heart, "UID_MISMATCH");
    f.uid = uid;
    const Json replacement{{"type", 96}, {"gadget_id", 962}, {"auto_replace", "ICE_CREATURE_AUTO_REPLACE_AUTO_REPLACE"}};
    require(f.send(choose, replacement, true, notify).at("type_gadget_list").front() == replacement);
    auto change = light;
    change["gadget_id"] = 962;
    change["build_detail"]["beacon"]["icon_id"] = 3;
    f.denied(build, change, "SCULPTURE_OCCUPIED");
    change["replace_guid_list"] = Json::array({foreign.at("guid")});
    f.denied(build, change, "UID_MISMATCH");
    change["replace_guid_list"] = Json::array({first.at("guid"), first.at("guid")});
    f.denied(build, change, "INVALID_BATCH");
    change["replace_guid_list"] = Json::array({first.at("guid")});
    f.db.update_player(uid, [](Json& state) {
        auto& data = state.at("sculpture");
        data["readyAt"] = data.at("lastAt");
    });
    const auto replacement_info = f.send(build, change).at("ice_creature_gadget_info");
    require(replacement_info.at("gadget_id") == 962 && replacement_info.at("guid") != first.at("guid"));
    f.denied(like, heart, "UNKNOWN_SCULPTURE");
    f.denied(build, change, "SCULPTURE_STALE");
    const auto id = replacement_info.at("entity_id");
    f.denied(remove, {{"scene_id", 1}, {"entity_id_list", {id, id}}}, "INVALID_BATCH");
    f.denied(remove, {{"scene_id", 2}, {"entity_id_list", Json::array({id})}}, "WRONG_SCENE");
    const Json erase{{"scene_id", 1}, {"entity_id_list", Json::array({id})}};
    require(f.send(remove, erase).at("entity_id") == id);
    f.denied(remove, erase, "UNKNOWN_SCULPTURE");
    const auto final = f.players.get(uid);
    require(final.state.at("inventory").at("101") == 2 && final.state.at("sculpture").at("works").empty());
    require(f.tested.size() == protocol::handlers::sculpture_requests.size());
    for (auto name : protocol::handlers::sculpture_requests) require(f.tested.contains(name));
}
