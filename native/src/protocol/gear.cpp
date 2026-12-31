#include "gear.hpp"
#include <io/xiaohua/domain/gear.hpp>
#include <io/xiaohua/domain/rule_data.hpp>

#include <set>

namespace io::xiaohua::protocol::handlers {
namespace {
using domain::rule_data::fields;

int guid(const Json& input, string_view key) {
    return identifier(input.value(key, ""));
}

Json ids(const Json& input, string_view name) {
    auto result = Json::array();
    for (const auto& item : batch(input, name))
        result.push_back(identifier(item.get_ref<const std::string&>()));
    return result;
}

Json materials(const Json& input) {
    auto items = Json::object();
    for (const auto& entry : batch(input, "item_param_list")) {
        const auto key = std::to_string(id(entry, "item_id"));
        if (items.contains(key)) throw Error("DUPLICATE_ID");
        items[key] = id(entry, "count");
    }
    return items;
}

void owner(const Json& state, const std::string& key) {
    if (!section(section(state, "world"), "avatars").contains(key)) throw Error("AVATAR_NOT_OWNED");
}

Json project(const Json& settings, bool preset) {
    Json result{{"avatar_id", settings.at("avatarId")}, {"reliquary_set_id_list", settings.at("sets")}};
    if (preset) {
        result["index"] = settings.at("index");
        result["is_all"] = settings.at("all");
        result["priority_append_prop_type_list"] = settings.at("priority");
        result["sub_priority_append_prop_type_list"] = settings.at("secondary");
    }
    for (const auto& entry : settings.at("slots")) {
        if (preset) {
            result["main_prop_type_map"].push_back({{"key", entry.at("slot")}, {"value", entry.at("main")}});
        } else {
            result["equip_filter_list"].push_back({{"equip_type", entry.at("slot")}, {"main_affix_id", entry.at("main")},
                                                    {"affix_list", entry.at("affixes")}});
        }
    }
    return result;
}
} // namespace

Json gear_promote(Context& ctx) {
    const bool weapon = ctx.request == "WeaponPromoteReq";
    const auto item = guid(ctx.in, weapon ? "target_weapon_guid" : "target_guid");
    const auto key = std::to_string(item);
    Json args{{"id", item}, {"kind", weapon ? "weapon" : "artifact"}};
    if (ctx.in.contains("item_guid")) args["materialId"] = guid(ctx.in, "item_guid");
    const auto& gear = ctx.change("gear.promote", args).at("gear");
    const auto rank = positive(gear.at("items").at(key).at("promotion"));
    return {{weapon ? "target_weapon_guid" : "target_reliquary_guid", key},
            {"old_promote_level", rank - 1}, {"cur_promote_level", rank}};
}

Json gear_refine(Context& ctx) {
    fields(ctx.in, {"target_weapon_guid", "item_guid_list"});
    const auto item = guid(ctx.in, "target_weapon_guid");
    const auto key = std::to_string(item);
    const auto& after = ctx.change("gear.refine", {{"id", item}, {"copies", ids(ctx.in, "item_guid_list")}});
    const auto& rank = after.at("gear").at("items").at(key).at("refinement");
    Json reply{{"target_weapon_guid", key}, {"target_weapon_awaken_level", rank}};
    const auto& owner = after.at("equipment").at("items").at(key).at("avatarId");
    if (owner != 0) reply["avatar_guid"] = std::to_string(positive(owner));
    return reply;
}

Json gear_upgrade(Context& ctx) {
    fields(ctx.in, {"target_reliquary_guid", "item_param_list"});
    const auto item = guid(ctx.in, "target_reliquary_guid");
    const auto key = std::to_string(item);
    const auto& after = ctx.change("gear.upgrade", {{"id", item}, {"items", materials(ctx.in)}});
    const auto level = positive(after.at("equipment").at("items").at(key).at("level"));
    return {{"target_reliquary_guid", key}, {"old_level", level - 1}, {"cur_level", level}};
}

Json gear_quote(Context& ctx) {
    fields(ctx.in, {"target_weapon_guid", "item_param_list"});
    const auto item = guid(ctx.in, "target_weapon_guid");
    const auto surplus = domain::gear::surplus(ctx.read(), ctx.players.catalog(), item, materials(ctx.in));
    return {{"target_weapon_guid", std::to_string(item)}, {"item_param_list", item_list(surplus)}};
}

Json gear_salvage(Context& ctx) {
    Json args{{"ids", ids(ctx.in, "guid_list")}};
    if (ctx.in.contains("target_count") && ctx.in.at("target_count") != args.at("ids").size())
        throw Error("INVALID_BATCH");
    if (ctx.in.contains("config_id")) args["itemId"] = id(ctx.in, "config_id");
    ctx.change("gear.salvage", args);
    return {{"guid_list", ctx.in.at("guid_list")}};
}

Json gear_star(Context& ctx) {
    const auto item = guid(ctx.in, "target_reliquary_guid");
    const auto favorite = ctx.in.value("_is_relic_starred", false);
    ctx.change("gear.favorite", {{"id", item}, {"favorite", favorite}});
    return {{"target_reliquary_guid", std::to_string(item)}, {"_is_relic_starred", favorite}};
}

Json gear_save_filter(Context& ctx) {
    const bool preset = ctx.request == "SaveReliquaryWearCustomDataReq";
    const auto& data = section(ctx.in, preset ? "custom_data" : "filter_settings");
    if (data.contains("_avatar_element_type")) throw Error("UNSUPPORTED_GEAR_FILTER");
    Json args{{"avatarId", id(data, "avatar_id")}, {"slots", Json::array()},
              {"sets", data.value("reliquary_set_id_list", Json::array())}};
    if (preset) {
        args["index"] = id(data, "index");
        args["priority"] = data.value("priority_append_prop_type_list", Json::array());
        args["secondary"] = data.value("sub_priority_append_prop_type_list", Json::array());
        args["all"] = data.value("is_all", false);
    }
    for (const auto& slot : section(data, preset ? "main_prop_type_map" : "equip_filter_list")) {
        Json entry{{"slot", id(slot, preset ? "key" : "equip_type")},
                   {"main", id(slot, preset ? "value" : "main_affix_id")}};
        if (!preset) entry["affixes"] = slot.value("affix_list", Json::array());
        args["slots"].push_back(std::move(entry));
    }
    ctx.change(preset ? "gear.preset.save" : "gear.filter", args);
    return Json::object();
}

Json gear_delete_filter(Context& ctx) {
    fields(ctx.in, {"avatar_id", "index"});
    ctx.change("gear.preset.delete", {{"avatarId", id(ctx.in, "avatar_id")}, {"index", id(ctx.in, "index")}});
    return ctx.in;
}

Json gear_filters(Context& ctx) {
    if (ctx.players.catalog().at("gear").empty()) throw Error("GEAR_DISABLED");
    const auto& state = ctx.read();
    const auto& gear = section(state, "gear");
    auto reply = Json::object();
    if (ctx.request == "GetReliquaryWearCustomDataReq") {
        fields(ctx.in, {"avatar_id"});
        const auto key = std::to_string(id(ctx.in, "avatar_id"));
        owner(state, key);
        for (const auto& data : section(section(gear, "presets"), key))
            reply["custom_data_list"].push_back(project(data, true));
    } else {
        std::set<std::int32_t> seen;
        for (const auto& value : batch(ctx.in, "avatar_id_list")) {
            const auto avatar = positive(value);
            if (!seen.insert(avatar).second) throw Error("DUPLICATE_ID");
            const auto key = std::to_string(avatar);
            owner(state, key);
            const auto& filters = section(gear, "filters");
            if (filters.contains(key)) reply["param_list"].push_back(project(filters.at(key), false));
        }
    }
    return reply;
}
} // namespace io::xiaohua::protocol::handlers
