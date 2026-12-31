#include "advisor.hpp"
#include <io/xiaohua/domain/advisor.hpp>
#include <io/xiaohua/domain/rule_data.hpp>

namespace io::xiaohua::protocol::handlers {
namespace {
using domain::rule_data::fields;

Json advice(Context& ctx) {
    const auto type = id(ctx.in, "type"), avatar = id(ctx.in, "avatar_id");
    if (type == 1) {
        fields(ctx.in, {"type", "avatar_id", "WeaponRequest"});
        fields(ctx.in.at("WeaponRequest"), {});
    } else if (type == 2) {
        fields(ctx.in, {"type", "avatar_id", "SkillRequest"});
        const auto& request = ctx.in.at("SkillRequest");
        fields(request, {}, {"skill_depot_id"});
        // On this server the training table is keyed by the owned avatar.
        if (request.contains("skill_depot_id") && id(request, "skill_depot_id") != avatar)
            throw Error("ADVISOR_SKILL_SOURCE");
    } else throw Error("ADVISOR_UNSUPPORTED");
    const auto plan = domain::advisor::recommend(ctx.read(), ctx.players.catalog(), avatar);
    Json reply{{"type", type}, {"avatar_id", avatar}};
    if (type == 1) {
        auto weapons = Json::array();
        for (const auto& item : plan.at("weapons"))
            weapons.push_back({{"_use_weapon_id", item},
                               {"source", "_GameplayRecommendationWeaponSourceType_IN_BAG"}});
        if (weapons.empty()) throw Error("NO_RECOMMENDATION");
        reply["WeaponResponse"] = {{"weapon_list", weapons}};
    } else {
        auto skills = Json::array();
        for (const auto& option : plan.at("skills"))
            if (option.at("ready").get<bool>()) skills.push_back(option.at("skillId"));
        if (skills.empty()) throw Error("NO_RECOMMENDATION");
        reply["SkillResponse"] = {{"skill_depot_id", avatar}, {"skill_id_list", skills}};
    }
    return reply;
}
} // namespace

Json advisor_packet(Context& ctx) {
    if (ctx.request == "GetGameplayRecommendationReq") return advice(ctx);
    if (ctx.request != "WearTpsEquipReq") throw Error("UNSUPPORTED_PACKET");
    fields(ctx.in, {"avatar_guid", "equip_guid_list"});
    const auto avatar = identifier(ctx.in.at("avatar_guid").get_ref<const std::string&>());
    auto ids = Json::array();
    for (const auto& guid : batch(ctx.in, "equip_guid_list"))
        ids.push_back(identifier(guid.get_ref<const std::string&>()));
    const auto& updated = ctx.change("advisor.wear", {{"avatarId", avatar}, {"ids", ids}});
    const auto& items = updated.at("equipment").at("items");
    auto worn = Json::array();
    for (const auto& guid : ctx.in.at("equip_guid_list")) {
        if (items.at(guid.get_ref<const std::string&>()).at("avatarId") != avatar) throw Error("ADVISOR_STALE");
        worn.push_back(guid);
    }
    return {{"avatar_guid", std::to_string(avatar)}, {"equip_guid_list", worn}};
}
} // namespace io::xiaohua::protocol::handlers
