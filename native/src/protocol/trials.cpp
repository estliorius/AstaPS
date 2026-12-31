#include "trials.hpp"
#include <io/xiaohua/domain/rule_data.hpp>

namespace io::xiaohua::protocol::handlers {
namespace {
using domain::rule_data::fields;

Json gallery(Context& ctx) {
    fields(ctx.in, {});
    const auto& active = section(section(ctx.read(), "trials"), "active");
    if (active.empty() || active.at("expiresAt") <= ctx.now()) return Json::object();
    const auto& fight = active.at("fight");
    if (active.at("expiresAt") > UINT32_MAX) throw Error("INVALID_TIME");
    auto progress = Json::array();
    auto add = [&](const std::string& name, const Json& value, const Json& goal) {
        progress.push_back({{"key", name}, {"progress", value}, {"progress_stage_list", Json::array({goal})}});
    };
    add("turns", fight.at("turn"), fight.at("turnLimit"));
    add("waves", positive(fight.at("wave")) - 1, fight.at("waves").size());
    if (active.contains("requiredSkill")) {
        const auto& skill = active.at("requiredSkill").get_ref<const std::string&>();
        add("skill." + skill, active.at("usedSkills").contains(skill) ? 1 : 0, 1);
    }
    Json entry{{"gallery_id", active.at("trialId")}, {"stage", "GalleryStageType_GALLERY_START"},
               {"owner_uid", ctx.uid}, {"player_count", 1}, {"start_time", fight.at("startedAt")},
               {"end_time", active.at("expiresAt")}, {"progress_info_list", std::move(progress)}};
    return {{"gallery_info_list", Json::array({entry})}};
}
} // namespace

Json trials_packet(Context& ctx) {
    if (ctx.request == "GetAllSceneGalleryInfoReq") return gallery(ctx);
    if (ctx.request == "EnterTrialAvatarActivityDungeonReq") {
        fields(ctx.in, {"activity_id", "trial_avatar_index_id"}, {"enter_point_id"});
        Json args{{"activityId", id(ctx.in, "activity_id")}, {"trialId", id(ctx.in, "trial_avatar_index_id")}};
        if (ctx.in.contains("enter_point_id")) args["pointId"] = id(ctx.in, "enter_point_id");
        const auto& active = ctx.change("trials.enter", args).at("trials").at("active");
        return {{"activity_id", active.at("activityId")}, {"trial_avatar_index_id", active.at("trialId")}};
    }
    if (ctx.request == "ReceivedTrialAvatarActivityRewardReq") {
        fields(ctx.in, {"trial_avatar_index_id"});
        const int trial = id(ctx.in, "trial_avatar_index_id");
        const auto& records = section(section(ctx.read(), "trials"), "records");
        const auto pending = section(section(records, std::to_string(trial)), "pending");
        ctx.change("trials.claim", {{"trialId", trial}});
        return {{"trial_avatar_index_id", trial}, {"activity_id", pending.at("activityId")}};
    }
    throw Error("UNKNOWN_REQUEST");
}
} // namespace io::xiaohua::protocol::handlers
