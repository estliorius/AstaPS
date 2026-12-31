#include "growth.hpp"
#include <io/xiaohua/domain/rule_data.hpp>
#include <set>

namespace io::xiaohua::protocol::handlers {
namespace {
using domain::rule_data::fields;

Json train(Context& ctx) {
    fields(ctx.in, {"avatar_guid", "target_level"});
    const auto& key = ctx.in.at("avatar_guid").get_ref<const std::string&>();
    const auto avatar = identifier(key);
    const auto& roster = section(section(ctx.read(), "world"), "avatars");
    if (!roster.contains(key)) throw Error("AVATAR_NOT_OWNED");
    const auto level = roster.at(key).value("level", 1);
    const auto& result = ctx.change("avatar.advance", {{"avatarId", avatar}, {"targetLevel", id(ctx.in, "target_level")}});
    return {{"avatar_guid", key}, {"old_level", level},
            {"cur_level", result.at("world").at("avatars").at(key).at("level")}};
}

Json groups(Context& ctx) {
    fields(ctx.in, {"id_list"});
    const auto& ids = batch(ctx.in, "id_list");
    const auto& saved = section(section(ctx.read(), "world"), "achievementGroups");
    const auto& definitions = section(ctx.players.catalog().at("world"), "achievementGroups");
    Json items = Json::object(), actions = Json::array();
    std::set<int> requested;
    for (const auto& value : ids) {
        const auto group = positive(value);
        if (!requested.insert(group).second) throw Error("DUPLICATE_ACHIEVEMENT_GROUP");
        const auto key = std::to_string(group);
        const auto& rewards = saved.contains(key) ? section(saved.at(key), "pendingRewards")
                                                  : section(section(definitions, key), "rewards");
        for (const auto& [item, count] : rewards.items()) {
            const auto total = domain::number(items.value(item, Json(0))) + positive(count);
            if (total > INT32_MAX) throw Error("STACK_LIMIT");
            items[item] = total;
        }
        actions.push_back({{"groupId", group}});
    }
    // This confirms completion even for imports that predate group records.
    // The response and all claims are committed against the same version.
    ctx.change("achievement.group.claim", actions);
    return {{"id_list", ids}, {"item_list", item_list(items)}};
}
} // namespace

Json growth_packet(Context& ctx) {
    if (ctx.request == "AvatarPromotionLevelReq") return train(ctx);
    if (ctx.request == "TakeAchievementGoalRewardReq") return groups(ctx);
    throw Error("UNSUPPORTED_PACKET");
}
} // namespace io::xiaohua::protocol::handlers
