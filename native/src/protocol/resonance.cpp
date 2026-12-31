#include "resonance.hpp"
#include "vector.hpp"
#include <io/xiaohua/domain/rule_data.hpp>

namespace io::xiaohua::protocol::handlers {
namespace {
using domain::rule_data::fields;

Json attune(Context& ctx) {
    fields(ctx.in, {"area_id", "scene_id"});
    const auto area = id(ctx.in, "area_id");
    const auto& state = ctx.change("resonance.attune", {{"areaId", area}, {"sceneId", id(ctx.in, "scene_id")}});
    const auto avatar = positive(state.at("world").at("activeAvatarId"));
    // There is no registered opcode for AvatarChangeElementTypeRsp. Expose
    // the actual newly assigned local skill depot through its notification.
    return {{"avatar_guid", std::to_string(avatar)}, {"entity_id", ctx.uid}, {"skill_depot_id", area}};
}

Json pulse(Context& ctx) {
    fields(ctx.in, {"attacker_id", "shape_sphere"}, {"entity_type"});
    if (id(ctx.in, "attacker_id") != ctx.uid) throw Error("UID_MISMATCH");
    if (ctx.in.contains("entity_type") && ctx.in.at("entity_type") != 2) throw Error("INVALID_FIELD_TARGET");
    const auto& sphere = ctx.in.at("shape_sphere");
    fields(sphere, {"center", "radius"});
    const auto& current = section(section(ctx.read(), "field"), "active");
    if (current.empty()) throw Error("NO_ACTIVE_FIELD");
    if (sphere.at("radius") != 3 || grid_point(sphere.at("center")) != current.at("position"))
        throw Error("INVALID_PULSE_SHAPE");
    ctx.change("field.pulse", Json::object());
    // The receipt acknowledges the action only. A late command may have
    // resolved an automatic substitution or ended the run during catch-up.
    return {{"attacker_id", ctx.uid}, {"shape_sphere", sphere}, {"entity_type", 2}};
}

Json gallery(Context& ctx) {
    fields(ctx.in, {});
    const auto& run = section(section(ctx.read(), "field"), "active");
    if (run.empty()) return Json::object();
    const auto& foes = run.at("enemies");
    const auto downs = std::count_if(foes.begin(), foes.end(), [](const auto& enemy) { return enemy.at("hp") == 0; });
    const auto reactions = domain::number(run.value("reactions", Json(0)), 0, 8 * 180);
    const auto& bench = section(section(run, "party"), "bench");
    std::size_t standing = 1;
    for (const auto& ally : bench)
        if (ally.at("hp") != 0) ++standing;
    auto progress = Json::array();
    progress.push_back({{"key", "foes"}, {"progress", downs}, {"progress_stage_list", {foes.size()}}});
    progress.push_back({{"key", "standing"}, {"progress", standing}, {"progress_stage_list", {bench.size() + 1}}});
    progress.push_back({{"key", "reactions"}, {"progress", reactions}});
    Json view{{"gallery_id", run.at("id")}, {"stage", "GalleryStageType_GALLERY_START"},
              {"player_count", 1}, {"owner_uid", ctx.uid}, {"progress_info_list", std::move(progress)}};
    // A uint32 wire timestamp cannot represent dates beyond February 2106.
    // Omit both fields together rather than wrap one side of the interval.
    if (domain::number(run.at("deadline"), 0, 253402300799) <= UINT32_MAX) {
        view["start_time"] = run.at("startedAt");
        view["end_time"] = run.at("deadline");
    }
    return {{"gallery_info_list", Json::array({view})}};
}
} // namespace

Json resonance_packet(Context& ctx) {
    if (ctx.request == "AvatarChangeElementTypeReq") return attune(ctx);
    if (ctx.request == "MassiveEntityElementOpBatchNotify") return pulse(ctx);
    if (ctx.request == "GetAllSceneGalleryInfoReq") return gallery(ctx);
    throw Error("UNSUPPORTED_PACKET");
}
} // namespace io::xiaohua::protocol::handlers
