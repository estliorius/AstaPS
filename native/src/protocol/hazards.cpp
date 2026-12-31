#include "hazards.hpp"
#include <io/xiaohua/domain/rule_data.hpp>
#include <algorithm>

namespace io::xiaohua::protocol::handlers {
namespace {
using domain::rule_data::fields;

Json vector_at(const Json& scene) {
    const auto& pos = scene.at("position");
    return {{"x", pos.at(0)}, {"y", pos.at(1)}, {"z", pos.at(2)}};
}

Json trigger(Context& ctx) {
    fields(ctx.in, {"source_name", "source_entity_id", "target_entity_id"});
    if (id(ctx.in, "source_entity_id") != ctx.uid) throw Error("UID_MISMATCH");
    const auto target = id(ctx.in, "target_entity_id");
    const Json args{{"source", ctx.in.at("source_name")}, {"entityId", target}};
    const auto& scene = ctx.change("hazards.trigger", args).at("scene");
    const auto key = std::to_string(target);
    const auto& config = ctx.players.catalog().at("scenes").at(std::to_string(positive(scene.at("sceneId"))));
    const auto& spec = config.at("entities").at(key);
    const auto& states = spec.at("states");
    const auto& entry = section(section(scene, "entities"), key);
    const auto& name = entry.contains("state") ? entry.at("state") : spec.at("initialState");
    const auto found = std::find(states.begin(), states.end(), name);
    if (found == states.end()) throw Error("UNKNOWN_ENTITY_STATE");
    return {{"gadget_entity_id", target}, {"gadget_state", std::distance(states.begin(), found) + 1}};
}
} // namespace

Json hazards_packet(Context& ctx) {
    if (ctx.request == "SceneEntityDrownReq") {
        fields(ctx.in, {"entity_id"});
        if (id(ctx.in, "entity_id") != ctx.uid) throw Error("UID_MISMATCH");
        ctx.change("hazards.drown", Json::object());
        return {{"entity_id", ctx.uid}, {"life_state", 2}, {"die_type", "PlayerDieType_PLAYER_DIE_DRAWN"}};
    }
    if (ctx.request == "AvatarDieAnimationEndReq") {
        // Acknowledgement only. Reject client-selected reborn_pos and skill_id.
        fields(ctx.in, {"die_guid"});
        const auto& guid = ctx.in.at("die_guid").get_ref<const std::string&>();
        ctx.change("hazards.animation", {{"avatarId", identifier(guid)}});
        return {{"die_guid", guid}};
    }
    if (ctx.request == "WorldPlayerReviveReq") {
        fields(ctx.in, {});
        const auto& scene = ctx.change("hazards.revive", Json::object()).at("scene");
        Json location{{"uid", ctx.uid}, {"pos", vector_at(scene)}};
        return {{"scene_id", scene.at("sceneId")}, {"player_loc_list", Json::array({location})}};
    }
    if (ctx.request == "PersonalSceneJumpReq") {
        fields(ctx.in, {"point_id"});
        const auto& scene = ctx.change("hazards.jump", {{"pointId", id(ctx.in, "point_id")}}).at("scene");
        return {{"dest_scene_id", scene.at("sceneId")}, {"dest_pos", vector_at(scene)}};
    }
    if (ctx.request == "ExitTransPointRegionNotify") {
        fields(ctx.in, {"scene_id", "point_id"});
        ctx.change("hazards.exit", {{"sceneId", id(ctx.in, "scene_id")}, {"pointId", id(ctx.in, "point_id")}});
        return ctx.in;
    }
    if (ctx.request == "ExecuteGroupTriggerReq") return trigger(ctx);
    throw Error("UNKNOWN_REQUEST");
}
} // namespace io::xiaohua::protocol::handlers
