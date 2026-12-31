#include "packet_fixture.hpp"
#include "../src/protocol/resonance.hpp"

using namespace io::xiaohua;
using namespace io::xiaohua::testing;

int main() {
    auto data = examples({"scenes.json", "field.json", "resonance.json"});
    PacketFixture<> f(data);
    constexpr auto change = "AvatarChangeElementTypeReq", notify = "AvatarSkillDepotChangeNotify";
    constexpr auto cast = "MassiveEntityElementOpBatchNotify", gallery = "GetAllSceneGalleryInfoReq";
    const Json heat{{"area_id", 91}, {"scene_id", 1}}, cold{{"area_id", 92}, {"scene_id", 1}};
    const Json pulse{{"attacker_id", f.uid}, {"shape_sphere", {{"center", empty}, {"radius", 3}}}};
    const auto act = [&](string_view op, const Json& args) { f.players.execute(f.uid, op, args); };
    for (int id : {7, 8}) f.players.administer(f.uid, "avatar.grant", {{"avatarId", id}});
    act("team.set", {{"teamId", 1}, {"avatarIds", {7, 8}}});
    require(f.send(gallery, empty, false).empty());
    f.denied(change, heat, "WRONG_SCENE");
    act("scene.enter", {{"sceneId", 1}});
    require(f.send(change, heat, true, notify) ==
        Json{{"avatar_guid", "7"}, {"entity_id", f.uid}, {"skill_depot_id", 91}});
    f.denied(change, heat, "RESONANCE_UNCHANGED");
    f.denied(change, {{"area_id", 0}, {"scene_id", 1}}, "MISSING_FIELD");
    f.denied(cast, pulse, "NO_ACTIVE_FIELD");
    f.send("ChangeAvatarReq", {{"guid", "8"}});
    require(f.send(change, cold, true, notify).at("avatar_guid") == "8");
    act("field.start", {{"avatarId", 7}, {"fieldId", 3}, {"party", true}});
    f.denied(change, heat, "BATTLE_IN_PROGRESS");
    const auto view = f.send(gallery, empty, false).at("gallery_info_list").at(0);
    require(view.at("owner_uid") == f.uid && view.at("gallery_id") == 3);
    require(view.at("stage") == "GalleryStageType_GALLERY_START");
    require(view.at("progress_info_list")[1].at("progress") == 2);
    require(view.at("end_time").get<std::int64_t>() - view.at("start_time").get<std::int64_t>() == 120);
    auto bad = pulse;
    bad["attacker_id"] = f.uid + 1;
    f.denied(cast, bad, "UID_MISMATCH");
    bad = pulse;
    bad["shape_sphere"]["radius"] = 4;
    f.denied(cast, bad, "INVALID_PULSE_SHAPE");
    bad["shape_sphere"] = {{"center", {{"z", 2}}}, {"radius", 3}};
    f.denied(cast, bad, "INVALID_PULSE_SHAPE");
    bad["shape_sphere"]["center"]["z"] = 0.125;
    f.denied(cast, bad, "INVALID_POSITION");
    bad = pulse;
    bad["attack_element_durability"] = 10;
    f.denied(cast, bad, "INVALID_FIELDS");
    f.denied("ChangeAvatarReq", {{"guid", "9"}}, "NOT_IN_FIELD_PARTY");
    require(f.send(cast, pulse).at("entity_type") == 2);
    const auto run = f.players.get(f.uid).state.at("field").at("active");
    require(run.at("lastPulse").at("hits") == 3);
    require(f.send("ChangeAvatarReq", {{"guid", "8"}}).at("cur_guid") == "8");
    require(f.players.get(f.uid).state.at("field").at("active").at("member").at("avatarId") == 8);
    for (auto key : protocol::handlers::resonance_requests) require(f.tested.contains(key));
}
