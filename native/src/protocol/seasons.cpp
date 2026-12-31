#include "seasons.hpp"
#include <io/xiaohua/domain/seasons.hpp>

#include <set>

namespace io::xiaohua::protocol::handlers {
namespace {
using domain::rule_data::fields;
namespace seasons = domain::seasons;

Json activities(Context& ctx, const Json& schedule) {
    fields(ctx.in, {}, {"activity_id_list"});
    std::set<int> selected;
    if (ctx.in.contains("activity_id_list")) {
        const auto& ids = ctx.in.at("activity_id_list");
        if (!ids.is_array() || ids.size() > 64) throw Error("INVALID_BATCH");
        for (const auto& item : ids) {
            const auto id = positive(item);
            if (!selected.insert(id).second) throw Error("DUPLICATE_ID");
            if (!schedule.contains(std::to_string(id))) throw Error("UNKNOWN_SEASON");
        }
    }
    const auto now = ctx.now();
    const auto active = seasons::current(schedule, now);
    const auto& state = ctx.read();
    auto reply = Json::object();
    for (const auto& [key, live] : schedule.items()) {
        const auto sid = identifier(key);
        if (!selected.empty() && !selected.contains(sid)) continue;
        const auto status = sid == active ? seasons::snapshot(state, schedule, sid, now)
                                          : section(section(state, "seasons"), key);
        const auto& config = status.contains("definition") ? status.at("definition") : live;
        Json info{{"activity_id", sid}, {"schedule_id", sid}, {"begin_time", config.at("startsAt")},
                  {"end_time", config.at("endsAt")}, {"score_limit", config.at("scoreLimit")},
                  {"cur_score", status.value("score", 0)}, {"is_finished", now >= config.at("endsAt")},
                  {"is_starting", now >= config.at("startsAt") && now < config.at("endsAt")}};
        for (const auto& [id, task] : config.at("tasks").items()) {
            const auto& saved = section(section(status, "tasks"), id);
            info["watcher_info_list"].push_back({{"watcher_id", identifier(id)},
                {"total_progress", task.at("target")}, {"cur_progress", saved.value("progress", 0)},
                {"is_taken_reward", saved.contains("claimedAt")}});
        }
        for (const auto& [id, entry] : section(status, "tiers").items())
            info["taken_reward_list"].push_back(identifier(id));
        reply["activity_info_list"].push_back(std::move(info));
    }
    return reply;
}

// Report only the items actually credited by this staged transaction.
Json inventory_delta(Context& ctx, const Json& before) {
    Json gained = Json::object();
    for (const auto& [key, value] : ctx.read().at("inventory").items()) {
        const auto delta = positive(value) - before.value(key, 0);
        if (delta > 0) gained[key] = delta;
    }
    return item_list(gained);
}

Json missions(Context& ctx, int sid) {
    fields(ctx.in, {"mission_id_list"});
    const auto& ids = batch(ctx.in, "mission_id_list");
    std::set<int> seen;
    auto requests = Json::array();
    for (const auto& value : ids) {
        const auto mission = positive(value);
        if (!seen.insert(mission).second) throw Error("DUPLICATE_ID");
        requests.push_back({{"seasonId", sid}, {"taskId", mission}});
    }
    ctx.change("season.task", requests);
    return {{"mission_id_list", ids}};
}

Json tiers(Context& ctx, int sid) {
    fields(ctx.in, {"take_option_list"});
    const auto& options = batch(ctx.in, "take_option_list");
    std::set<int> seen;
    auto requests = Json::array();
    for (const auto& option : options) {
        fields(option, {"tag"}, {"_battle_pass_plan"});
        const auto& tag = option.at("tag");
        fields(tag, {"level"}, {"reward_id", "unlock_status"});
        const auto tier = id(tag, "level");
        if (!seen.insert(tier).second) throw Error("DUPLICATE_ID");
        if (tag.contains("unlock_status") && tag.at("unlock_status") != "BattlePassUnlockStatus_BATTLE_PASS_UNLOCK_FREE")
            throw Error("FREE_TIER_ONLY");
        if (tag.contains("reward_id") && tag.at("reward_id") != tier) throw Error("INVALID_REWARD_ID");
        Json request{{"seasonId", sid}, {"tierId", tier}};
        if (option.contains("_battle_pass_plan")) request["planId"] = id(option, "_battle_pass_plan");
        requests.push_back(std::move(request));
    }
    const auto before = ctx.read().at("inventory");
    ctx.change("season.tier", requests);
    return {{"take_option_list", options}, {"item_list", inventory_delta(ctx, before)}};
}

Json set_plan(Context& ctx, int sid) {
    fields(ctx.in, {"_battle_pass_plan"}, {"_is_no_remind"});
    const auto plan = id(ctx.in, "_battle_pass_plan");
    const auto& result = ctx.change("season.plan", {{"seasonId", sid}, {"planId", plan},
                                      {"noRemind", ctx.in.value("_is_no_remind", false)}});
    const auto& saved = result.at("seasons").at(std::to_string(sid));
    Json reply{{"_battle_pass_plan", plan}};
    for (const auto& [key, tier] : saved.at("definition").at("tiers").items()) {
        if (!saved.at("tiers").contains(key)) reply["_affected_tier_id_list"].push_back(identifier(key));
    }
    return reply;
}
} // namespace

Json season_packet(Context& ctx) {
    const auto& schedule = ctx.players.catalog().at("seasons");
    if (ctx.request == "GetActivityInfoReq") return activities(ctx, schedule);
    const auto sid = seasons::current(schedule, ctx.now());
    if (!sid) throw Error("SEASON_CLOSED");
    if (ctx.request == "ActivityTakeWatcherRewardReq") {
        fields(ctx.in, {"activity_id", "watcher_id"});
        if (id(ctx.in, "activity_id") != sid) throw Error("SEASON_CLOSED");
        ctx.change("season.task", {{"seasonId", sid}, {"taskId", id(ctx.in, "watcher_id")}});
        return ctx.in;
    }
    if (ctx.request == "SetBattlePassViewedReq") {
        fields(ctx.in, {"schedule_id"});
        if (id(ctx.in, "schedule_id") != sid) throw Error("SEASON_CLOSED");
        ctx.change("season.view", {{"seasonId", sid}});
        return ctx.in;
    }
    if (ctx.request == "TakeBattlePassMissionPointReq") return missions(ctx, sid);
    if (ctx.request == "TakeBattlePassRewardReq") return tiers(ctx, sid);
    if (ctx.request == "_BattlePassSetRewardPlanReq") return set_plan(ctx, sid);
    if (ctx.request == "_TakeDailyTaskScoreRewardReq") {
        fields(ctx.in, {}, {"_is_claim_daily_attendance"});
        const bool attendance = ctx.in.value("_is_claim_daily_attendance", false);
        const auto before = ctx.read().at("inventory");
        if (attendance) {
            if (ctx.now() >= schedule.at(std::to_string(sid)).at("endsAt")) throw Error("SEASON_CLOSED");
            ctx.change("daily.claim", Json::object());
        } else {
            ctx.change("season.milestones", {{"seasonId", sid}});
        }
        return {{"_is_claim_daily_attendance", attendance}, {"item_list", inventory_delta(ctx, before)}};
    }
    throw Error("UNKNOWN_REQUEST");
}
} // namespace io::xiaohua::protocol::handlers
