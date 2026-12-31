#include "handlers.hpp"
#include <io/xiaohua/domain/equipment.hpp>
#include <map>
#include <set>

namespace io::xiaohua::protocol::handlers {
namespace {
std::int32_t guid(const Json& input, string_view name) {
    return identifier(input.value(name, ""));
}

Json selected_gear(const Json& input) {
    auto ids = Json::array();
    for (const auto& value : batch(input, "equip_guid_list"))
        ids.push_back(identifier(value.get_ref<const std::string&>()));
    return {{"avatarId", guid(input, "avatar_guid")}, {"ids", std::move(ids)}};
}

} // namespace

Json avatar_view(const Json& member, int avatar, const Json& gear) {
    Json view{{"avatar_id", avatar}, {"guid", std::to_string(avatar)}};
    std::map<std::int32_t, std::string> sorted;
    for (const auto& [key, item] : section(gear, "items").items()) {
        if (item.at("avatarId") == avatar) sorted.emplace(positive(item.at("slot")), key);
    }
    for (const auto& entry : sorted) view["equip_guid_list"].push_back(entry.second);
    if (member.contains("skillLevelMap")) view["skill_level_map"] = member.at("skillLevelMap");
    if (member.contains("talentIdList")) view["talent_id_list"] = member.at("talentIdList");
    const auto& appearance = section(member, "appearance");
    if (appearance.contains("flyCloak")) view["wearing_flycloak_id"] = appearance.at("flyCloak");
    if (appearance.contains("costume")) view["costume_id"] = appearance.at("costume");
    if (appearance.contains("weaponSkin")) view["_weapon_skin_id"] = appearance.at("weaponSkin");
    if (appearance.contains("traceEffect")) view["_trace_effect_id"] = appearance.at("traceEffect");
    return view;
}

namespace {
Json materials(const Json& input) {
    auto items = Json::object();
    for (const auto& entry : batch(input, "item_param_list")) {
        const auto key = std::to_string(id(entry, "item_id"));
        if (items.contains(key)) throw Error("DUPLICATE_ID");
        items[key] = id(entry, "count");
    }
    return items;
}
} // namespace

Json avatar_upgrade(Context& ctx) {
    const auto avatar = guid(ctx.in, "avatar_guid");
    const auto key = std::to_string(avatar);
    const auto& roster = section(section(ctx.read(), "world"), "avatars");
    if (!roster.contains(key)) throw Error("AVATAR_NOT_OWNED");
    const auto level = roster.at(key).value("level", 1);
    const auto& after = ctx.change("avatar.upgrade", {{"avatarId", avatar}, {"items", materials(ctx.in)}});
    return {{"avatar_guid", key}, {"old_level", level},
            {"cur_level", after.at("world").at("avatars").at(key).at("level")}};
}

Json avatar_promote(Context& ctx) {
    const auto avatar = guid(ctx.in, "guid");
    ctx.change("avatar.promote", {{"avatarId", avatar}});
    return {{"guid", std::to_string(avatar)}};
}

Json avatar_skill(Context& ctx) {
    const auto avatar = guid(ctx.in, "avatar_guid");
    const auto key = std::to_string(avatar);
    const auto skill = id(ctx.in, "avatar_skill_id");
    const auto level = id(ctx.in, "old_level");
    const auto& after = ctx.change("avatar.skill", {{"avatarId", avatar}, {"skillId", skill}, {"oldLevel", level}});
    const auto& skills = after.at("world").at("avatars").at(key).at("skillLevelMap");
    return {{"avatar_guid", key}, {"avatar_skill_id", skill}, {"old_level", level},
            {"cur_level", skills.at(std::to_string(skill))}};
}

Json avatar_talent(Context& ctx) {
    const auto avatar = guid(ctx.in, "avatar_guid");
    const auto talent = id(ctx.in, "talent_id");
    ctx.change("avatar.talent", {{"avatarId", avatar}, {"talentId", talent}});
    return {{"avatar_guid", std::to_string(avatar)}, {"talent_id", talent}};
}

Json friendship_reward(Context& ctx) {
    const auto avatar = guid(ctx.in, "avatar_guid");
    const auto level = id(ctx.in, "fetter_level");
    ctx.change("avatar.friendship.claim", {{"avatarId", avatar}, {"level", level}});
    const auto key = std::to_string(avatar);
    const auto& reward = ctx.players.catalog().at("training").at(key).at("friendship").at("rewards")
                               .at(std::to_string(level)).at("rewardId");
    return {{"avatar_guid", key}, {"fetter_level", level}, {"reward_id", reward},
            {"_reward_id_list", Json::array({reward})}};
}

Json level_reward(Context& ctx) {
    const auto level = id(ctx.in, "level");
    const auto& state = ctx.change("player.level.claim", {{"level", level}});
    const auto& record = state.at("profile").at("levelRewards").at(std::to_string(level));
    return {{"level", level}, {"reward_id", record.at("rewardId")}};
}

Json equip(Context& ctx) {
    const auto item = guid(ctx.in, "equip_guid");
    const auto avatar = guid(ctx.in, "avatar_guid");
    ctx.change("equipment.equip", {{"id", item}, {"avatarId", avatar}});
    return {{"equip_guid", std::to_string(item)}, {"avatar_guid", std::to_string(avatar)}};
}

Json equip_batch(Context& ctx) {
    const auto type = ctx.in.value("equip_type", "EquipBatchType_NONE");
    if (type != "EquipBatchType_NONE" && type != "EquipBatchType_AUTO" && type != "EquipBatchType_CUSTOM")
        throw Error("UNSUPPORTED_EQUIP_TYPE");
    if (ctx.in.contains("IEBFLBFMENP")) throw Error("UNSUPPORTED_EQUIP_TYPE");
    ctx.change("equipment.loadout", selected_gear(ctx.in));
    return Json::object();
}

Json equip_preview(Context& ctx) {
    const auto index = domain::number(ctx.in.value("index", Json(0)), 0, 2);
    const auto args = selected_gear(ctx.in);
    const auto& state = ctx.read();
    const auto proposed = domain::equipment::loadout(state, args, ctx.players.catalog());
    const auto avatar = positive(args.at("avatarId"));
    const auto& member = state.at("world").at("avatars").at(std::to_string(avatar));
    return {{"index", index}, {"avatar_info", avatar_view(member, avatar, proposed)},
            {"_preview_avatar_info", avatar_view(member, avatar, state.at("equipment"))}};
}

Json unequip(Context& ctx) {
    const auto avatar = guid(ctx.in, "avatar_guid");
    const auto slot = id(ctx.in, "slot");
    const auto& items = section(section(ctx.read(), "equipment"), "items");
    for (const auto& [key, item] : items.items()) {
        if (item.at("slot") != slot || item.at("avatarId") != avatar) continue;
        ctx.change("equipment.unequip", {{"id", identifier(key)}});
        return {{"avatar_guid", std::to_string(avatar)}, {"slot", slot}};
    }
    throw Error("EQUIPMENT_NOT_FOUND");
}

Json lock_equipment(Context& ctx) {
    const bool locked = ctx.in.value("is_locked", false);
    Json reply{{"is_locked", locked}};
    if (ctx.request == "SetEquipLockStateReq") {
        const auto item = guid(ctx.in, "target_equip_guid");
        ctx.change("equipment.lock", {{"id", item}, {"locked", locked}});
        reply["target_equip_guid"] = std::to_string(item);
    } else {
        auto args = Json::array();
        std::set<std::int32_t> unique;
        for (const auto& entry : batch(ctx.in, "equip_guid_list")) {
            const auto item = identifier(entry.get_ref<const std::string&>());
            if (!unique.insert(item).second) throw Error("DUPLICATE_ID");
            args.push_back({{"id", item}, {"locked", locked}});
        }
        ctx.change("equipment.lock", args);
    }
    return reply;
}

Json enhance(Context& ctx) {
    if (ctx.in.contains("food_weapon_guid_list")) throw Error("UNSUPPORTED_EQUIPMENT_COST");
    const auto instance = guid(ctx.in, "target_weapon_guid");
    const auto key = std::to_string(instance);
    const auto& items = section(section(ctx.read(), "equipment"), "items");
    if (!items.contains(key)) throw Error("EQUIPMENT_NOT_FOUND");
    const auto& item = items.at(key);
    const auto old = positive(item.at("level"));
    const auto type = std::to_string(positive(item.at("itemId")));
    const auto& types = ctx.players.catalog().at("equipment").at("types");
    const auto& costs = section(section(types, type), "costs");
    if (!costs.is_array() || costs.size() < static_cast<std::size_t>(old)) throw Error("EQUIPMENT_MAX_LEVEL");
    // The caller confirms a quoted price. Only the authoritative next step
    // may be charged, even if the quote changed between reading and submitting.
    if (materials(ctx.in) != costs.at(old - 1)) throw Error("EQUIPMENT_COST_MISMATCH");
    const auto& after = ctx.change("equipment.enhance", {{"id", instance}});
    return {{"target_weapon_guid", key}, {"old_level", old},
            {"cur_level", after.at("equipment").at("items").at(key).at("level")}};
}
} // namespace io::xiaohua::protocol::handlers
