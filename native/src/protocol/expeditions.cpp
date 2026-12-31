#include "handlers.hpp"

namespace io::xiaohua::protocol::handlers {
namespace {
Json info(const std::string& avatar, const Json& job) {
    return {{"avatar_guid", avatar}, {"exp_id", job.at("routeId")}, {"hour_time", job.at("hours")}};
}

Json active(const Json& state, std::int64_t now) {
    Json map = Json::object();
    for (const auto& [avatar, job] : section(state, "expeditions").items()) {
        const bool ready = job.at("finishAt") <= now;
        map[avatar] = {{"exp_id", job.at("routeId")}, {"hour_time", job.at("hours")},
                       {"start_time", domain::number(job.at("startedAt"), 0, UINT32_MAX)},
                       {"state", ready ? "AvatarExpeditionState_AVATAR_EXPEDITION_FINISH_WAIT_REWARD" :
                                        "AvatarExpeditionState_AVATAR_EXPEDITION_DOING"}};
    }
    return map;
}
} // namespace

Json expedition_overview(Context& ctx) {
    const auto& state = ctx.read();
    const auto& config = ctx.players.catalog().at("expeditions");
    const auto level = positive(state.at("profile").at("level"));
    Json result{{"expedition_count_limit", config.value("limit", 0)}, {"expedition_info_map", active(state, ctx.now())}};
    for (const auto& [key, route] : section(config, "routes").items()) {
        if (level >= route.value("minLevel", 1)) result["open_expedition_list"].push_back(identifier(key));
    }
    return result;
}

Json expedition_start(Context& ctx) {
    Json actions = Json::array();
    for (const auto& basic : batch(ctx.in, "_basic_info_list")) {
        if (basic.value("shorten_ratio", 0.0) != 0) throw Error("UNSUPPORTED_SHORTENING");
        actions.push_back({{"avatarId", identifier(basic.value("avatar_guid", ""))},
                           {"routeId", id(basic, "exp_id")}, {"hours", id(basic, "hour_time")}});
    }
    const auto& state = ctx.change("expedition.start", actions);
    Json result{{"expedition_info_map", active(state, ctx.now())}};
    for (const auto& args : actions) {
        const auto key = std::to_string(positive(args.at("avatarId")));
        result["_expedition_basic_info_list"].push_back(info(key, state.at("expeditions").at(key)));
    }
    return result;
}

Json expedition_recall(Context& ctx) {
    Json actions = Json::array();
    for (const auto& avatar : batch(ctx.in, "avatar_guid")) {
        actions.push_back({{"avatarId", identifier(avatar.get_ref<const std::string&>())}});
    }
    const auto& state = ctx.change("expedition.recall", actions);
    return {{"expedition_info_map", active(state, ctx.now())}};
}

Json expedition_claim(Context& ctx) {
    const auto all = ctx.in.value("_is_claim_all", false);
    if (all && ctx.in.contains("avatar_guid")) throw Error("INVALID_ARGUMENTS");
    const auto target = all ? 0 : identifier(ctx.in.value("avatar_guid", ""));
    Json rewards = Json::array();
    const auto now = ctx.now();
    for (const auto& [avatar, job] : section(ctx.read(), "expeditions").items()) {
        if ((all || identifier(avatar) == target) && job.at("finishAt") <= now) {
            rewards.push_back({{"basic_info", info(avatar, job)}, {"item_list", item_list(job.at("items"))}});
        }
    }
    const auto& state = all ? ctx.change("expedition.claimAll", Json::object()) :
                              ctx.change("expedition.claim", {{"avatarId", target}});
    return {{"_expedition_reward_list", std::move(rewards)}, {"expedition_info_map", active(state, now)}};
}
} // namespace io::xiaohua::protocol::handlers
