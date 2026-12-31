#include "challenge.hpp"
#include <io/xiaohua/domain/rule_data.hpp>

#include <set>

namespace io::xiaohua::protocol::handlers {
namespace {
using domain::rule_data::fields;

Json overview(Context& ctx) {
    fields(ctx.in, {});
    const auto& saved = section(ctx.read(), "challenge");
    const auto& config = section(ctx.players.catalog(), "challenge");
    const auto& active = section(saved, "active");
    Json data = Json::object();
    if (!active.empty()) data["activity_schedule_id"] = active.at("scheduleId");
    else if (!config.empty()) data["activity_schedule_id"] = config.at("scheduleId");
    else if (!saved.contains("records")) throw Error("CHALLENGE_DISABLED");
    for (const auto& [schedule, history] : section(saved, "records").items()) {
        for (const auto& [difficulty, record] : history.items()) {
            Json entry{{"schedule_id", identifier(schedule)}, {"difficulty", identifier(difficulty)},
                       {"timestamp", std::to_string(domain::number(record.at("bestAt"), 0, 253402300799))}};
            for (const auto& clear : record.at("results")) {
                Json team{{"uid", ctx.uid}};
                for (const auto& avatar : clear.at("avatarIds"))
                    team["avatar_info_list"].push_back({{"avatar_id", avatar}});
                // In this turn-based mode, cost_time counts server-simulated
                // turns, including any discarded by retrying the round.
                entry["record_list"].push_back({{"round_id", clear.at("roundId")}, {"is_finished", true},
                    {"cost_time", clear.at("turns")}, {"team_info_list", Json::array({team})}});
            }
            data["schedule_record_list"].push_back(std::move(entry));
        }
    }
    return {{"data", std::move(data)}};
}

Json available(Context& ctx) {
    fields(ctx.in, {});
    const auto& state = ctx.read();
    const auto& active = section(section(state, "challenge"), "active");
    if (active.empty() && section(ctx.players.catalog(), "challenge").empty()) throw Error("CHALLENGE_DISABLED");
    std::set<int> ids;
    for (const auto& [key, avatar] : section(section(state, "world"), "avatars").items())
        ids.insert(identifier(key));
    for (const auto& clear : section(active, "results"))
        for (const auto& avatar : clear.at("avatarIds")) ids.erase(positive(avatar));
    return {{"avatar_id_list", ids}};
}

Json members(const Json& team) {
    fields(team, {"avatar_list"});
    auto result = Json::array();
    for (const auto& avatar : batch(team, "avatar_list")) {
        fields(avatar, {"avatar_id"}, {"is_trial_avatar"});
        if (avatar.value("is_trial_avatar", false)) throw Error("TRIAL_AVATAR_UNSUPPORTED");
        result.push_back(id(avatar, "avatar_id"));
    }
    return result;
}

Json lineup(const Json& input) {
    auto args = Json::object();
    if (input.contains("difficulty")) args["difficulty"] = id(input, "difficulty");
    if (input.contains("avatar_id_list")) args["avatarIds"] = batch(input, "avatar_id_list");
    if (input.contains("team_list"))
        for (const auto& team : batch(input, "team_list")) args["teams"].push_back(members(team));
    return args;
}

Json active_team(const Json& state) {
    const auto& run = state.at("challenge").at("active");
    const auto& teams = run.at("teams");
    const auto index = domain::number(run.at("roundId"), 1, teams.size()) - 1;
    return {{"avatar_id_list", teams.at(index)}};
}

Json confirm_round(Context& ctx) {
    fields(ctx.in, {"round_id"}, {"avatar_id_list", "team"});
    if (ctx.in.contains("avatar_id_list") == ctx.in.contains("team")) throw Error("INVALID_CHALLENGE_TEAMS");
    auto list = ctx.in.contains("team") ? members(ctx.in.at("team")) : batch(ctx.in, "avatar_id_list");
    const auto round = id(ctx.in, "round_id");
    const auto& state = ctx.change("challenge.round", {{"roundId", round}, {"avatarIds", list}});
    return {{"avatar_id_list", state.at("challenge").at("active").at("teams").at(round - 1)}};
}
} // namespace

Json challenge_packet(Context& ctx) {
    if (ctx.request == "LeyLineChallengeGetDataReq") return overview(ctx);
    if (ctx.request == "LeyLineChallengeGetAvatarListReq") return available(ctx);
    if (ctx.request == "LeyLineChallengeSetTeamReq") {
        fields(ctx.in, {"difficulty", "team_list"});
        ctx.change("challenge.team", lineup(ctx.in));
        return Json::object();
    }
    if (ctx.request == "LeyLineChallengeEnterReq") {
        fields(ctx.in, {"difficulty"}, {"team_list", "avatar_id_list"});
        return active_team(ctx.change("challenge.enter", lineup(ctx.in)));
    }
    if (ctx.request == "LeyLineChallengeSetRoundTeamReq") return confirm_round(ctx);
    if (ctx.request == "LeyLineChallengeStartReq") {
        fields(ctx.in, {}, {"avatar_id_list", "team_list"});
        return active_team(ctx.change("challenge.start", lineup(ctx.in)));
    }
    if (ctx.request == "LeyLineChallengeRetryReq") {
        fields(ctx.in, {}, {"avatar_id_list"});
        return active_team(ctx.change("challenge.retry", lineup(ctx.in)));
    }
    if (ctx.request == "LeyLineChallengeTerminateReq") {
        fields(ctx.in, {});
        ctx.change("challenge.terminate", Json::object());
        return Json::object();
    }
    if (ctx.request == "LeyLineChallengeTakeRewardReq") {
        fields(ctx.in, {});
        const auto& pending = section(section(ctx.read(), "challenge"), "pending");
        const auto items = item_list(section(pending, "items"));
        ctx.change("challenge.claim", Json::object());
        return {{"item_list", items}};
    }
    throw Error("UNKNOWN_REQUEST");
}
} // namespace io::xiaohua::protocol::handlers
