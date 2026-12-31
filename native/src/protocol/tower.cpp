#include "tower.hpp"
#include <io/xiaohua/domain/tower.hpp>

namespace io::xiaohua::protocol::handlers {
namespace {
using domain::rule_data::fields;

Json progress(const Json& tower) {
    if (!tower.contains("active")) return {{"is_empty", true}};
    const auto& run = tower.at("active");
    auto guids = Json::array();
    for (const auto& avatar : tower.at("team")) guids.push_back(std::to_string(positive(avatar)));
    Json team{{"tower_team_id", 1}, {"avatar_guid_list", std::move(guids)}};
    Json result{{"cur_floor_id", run.at("floorId")}, {"cur_level_index", run.at("levelIndex")},
                {"tower_team_list", Json::array({team})}};
    for (const auto& level : run.at("levels")) result["buff_id_list"].push_back(level.at("buffId"));
    if (run.contains("buffId")) result["buff_id_list"].push_back(run.at("buffId"));
    return result;
}

Json overview(Context& ctx) {
    fields(ctx.in, {}, {"is_interact"});
    const auto tower = domain::tower::snapshot(ctx.read(), ctx.players.catalog(), ctx.now());
    const auto& records = tower.at("floors");
    Json result{{"tower_schedule_id", tower.at("scheduleId")}, {"schedule_start_time", tower.at("startsAt")},
                {"next_schedule_change_time", tower.at("endsAt")}, {"valid_tower_record_num", records.size()},
                {"is_first_interact", !tower.contains("lastAt")}, {"is_finished_entrance_floor", records.contains("1")},
                {"cur_level_record", progress(tower)}};
    for (const auto& [id, floor] : records.items()) {
        Json entry{{"floor_id", identifier(id)}, {"floor_star_reward_progress", floor.contains("starClaimedAt") ? 1 : 0}};
        int index = 0;
        for (const auto& level : floor.at("levels")) {
            ++index;
            entry["passed_level_map"][std::to_string(index)] = level.at("stars");
            entry["passed_level_record_list"].push_back({{"level_id", index},
                                                          {"satisfied_cond_list", level.at("conditions")}});
        }
        result["tower_floor_record_list"].push_back(std::move(entry));
    }
    return result;
}

Json team_args(const Json& input) {
    fields(input, {"floor_id", "tower_team_list"});
    const auto& teams = batch(input, "tower_team_list");
    if (teams.size() != 1) throw Error("INVALID_TEAM_SIZE");
    const auto& team = teams.front();
    fields(team, {"tower_team_id", "avatar_guid_list"});
    if (id(team, "tower_team_id") != 1) throw Error("UNKNOWN_TEAM");
    const auto& guids = batch(team, "avatar_guid_list");
    if (guids.size() > 4) throw Error("INVALID_TEAM_SIZE");
    auto avatars = Json::array();
    for (const auto& guid : guids) avatars.push_back(identifier(guid.get_ref<const std::string&>()));
    return {{"floorId", id(input, "floor_id")}, {"avatarIds", std::move(avatars)}};
}
} // namespace

Json tower_packet(Context& ctx) {
    if (ctx.request == "TowerAllDataReq") return overview(ctx);
    if (ctx.request == "TowerTeamSelectReq") {
        ctx.change("tower.select", team_args(ctx.in));
        return Json::object();
    }
    if (ctx.request == "TowerEnterLevelReq") {
        fields(ctx.in, {}, {"enter_point_id", "_is_restart_floor"});
        Json args{{"restart", ctx.in.value("_is_restart_floor", false)}};
        if (ctx.in.contains("enter_point_id")) args["entryId"] = id(ctx.in, "enter_point_id");
        const auto& run = ctx.change("tower.enter", args).at("tower").at("active");
        return {{"floor_id", run.at("floorId")}, {"level_index", run.at("levelIndex")},
                {"tower_buff_id_list", run.at("buffIds")}};
    }
    if (ctx.request == "TowerBuffSelectReq") {
        fields(ctx.in, {"tower_buff_id"});
        ctx.change("tower.buff", {{"buffId", id(ctx.in, "tower_buff_id")}});
        return ctx.in;
    }
    if (ctx.request == "TowerSurrenderReq") {
        fields(ctx.in, {}, {"is_reconfigure_party"});
        ctx.change("tower.retreat", {{"reconfigure", ctx.in.value("is_reconfigure_party", false)}});
        return Json::object();
    }
    if (ctx.request == "TowerGetFloorStarRewardReq") {
        fields(ctx.in, {"floor_id"});
        ctx.change("tower.claim", {{"floorId", id(ctx.in, "floor_id")}});
        return ctx.in;
    }
    throw Error("UNKNOWN_REQUEST");
}
} // namespace io::xiaohua::protocol::handlers
