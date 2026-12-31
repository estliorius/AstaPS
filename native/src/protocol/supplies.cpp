#include "supplies.hpp"
#include <io/xiaohua/domain/rule_data.hpp>
#include <io/xiaohua/domain/supplies.hpp>

#include <algorithm>

namespace io::xiaohua::protocol::handlers {
namespace {
using domain::rule_data::fields;

Json cook(Context& ctx) {
    const bool quote = ctx.request == "PlayerCookArgsReq";
    if (quote) fields(ctx.in, {"recipe_id"}, {"assist_avatar"});
    else fields(ctx.in, {"recipe_id", "cook_count"}, {"assist_avatar", "qte_quality"});
    const auto recipe = id(ctx.in, "recipe_id");
    Json args{{"recipeId", recipe}};
    if (ctx.in.contains("assist_avatar")) args["avatarId"] = id(ctx.in, "assist_avatar");
    const auto info = domain::supplies::inspect(ctx.read(), args, ctx.players.catalog());
    if (quote) {
        const auto fraction = static_cast<double>(std::min(info.proficiency, info.mastery)) / info.mastery;
        return {{"qte_range_ratio", 1.0 + fraction}};
    }
    // A quality supplied on the wire is a prediction, never an award.
    const auto quality = info.mastered() ? 2 : 1;
    if (ctx.in.contains("qte_quality") && ctx.in.at("qte_quality") != quality) throw Error("COOK_QUALITY_MISMATCH");
    const auto count = id(ctx.in, "cook_count");
    args["count"] = count;
    const auto& saved = ctx.change("supplies.cook", args).at("supplies");
    const auto& learned = saved.at("proficiency").at(std::to_string(recipe));
    const auto items = Json::array({{{"item_id", info.item_id}, {"count", count}}});
    Json reply{{"recipe_data", {{"recipe_id", recipe}, {"proficiency", learned}}},
               {"qte_quality", quality}, {"item_list", items}, {"cook_count", count}};
    if (info.mastered()) reply["extral_item_list"] = items;
    return reply;
}

Json quick_list(const Json& state) {
    const auto& saved = section(state, "supplies");
    if (!domain::supplies::selected(state)) return Json::object();
    return {{"_material_id_list", saved.at("itemIds")}, {"_current_slot_num", saved.at("slot")}};
}

Json get_slot(Context& ctx) {
    fields(ctx.in, {});
    const auto& state = ctx.read();
    if (ctx.request == "_GetWidgetQuickSlotListReq") return quick_list(state);
    const auto item = domain::supplies::selected(state);
    if (!item) return Json::object();
    const auto& meals = ctx.players.catalog().at("supplies").at("meals");
    const auto available = meals.contains(std::to_string(item)) && state.at("inventory").contains(std::to_string(item));
    Json slot{{"material_id", item}, {"is_active", available}};
    const auto until = domain::number(state.at("supplies").value("nextUseAt", Json(0)), 0, UINT32_MAX);
    if (until > ctx.now()) slot["cd_over_time"] = until;
    return {{"slot_list", Json::array({slot})}};
}

Json set_slot(Context& ctx) {
    fields(ctx.in, {"material_id", "tag_list"}, {"op"});
    if (ctx.in.at("tag_list") != Json::array({"WidgetSlotTag_WIDGET_SLOT_QUICK_USE"}))
        throw Error("INVALID_SUPPLY_SLOTS");
    const auto item = id(ctx.in, "material_id");
    const auto& state = ctx.read();
    const auto current = domain::supplies::selected(state);
    const auto& saved = section(state, "supplies");
    auto list = saved.value("itemIds", Json::array());
    std::size_t slot = 1;
    if (ctx.in.contains("op")) {
        // ATTACH is proto3's omitted default. No other non-default
        // operation can be interpreted as DETACH.
        if (ctx.in.at("op") != "WidgetSlotOp_DETACH" || current != item) throw Error("INVALID_SUPPLY_SLOTS");
        list.erase(list.begin() + (positive(saved.at("slot")) - 1));
        if (list.empty()) slot = 0;
    } else if (list.empty()) list.push_back(item);
    else {
        const auto it = std::find(list.begin(), list.end(), item);
        if (it != list.end()) slot = static_cast<std::size_t>(it - list.begin()) + 1;
        else {
            slot = positive(saved.at("slot"));
            list.at(slot - 1) = item;
        }
    }
    ctx.change("supplies.slots", {{"itemIds", list}, {"slot", slot}});
    return ctx.in;
}

Json lunch_box(Context& ctx) {
    fields(ctx.in, {"lunch_box_data"});
    const auto& box = ctx.in.at("lunch_box_data");
    fields(box, {}, {"slot_material_map"});
    const auto& map = section(box, "slot_material_map");
    if (!map.is_object() || map.size() > 4) throw Error("INVALID_SUPPLY_SLOTS");
    Json items = Json::array();
    for (std::size_t slot = 1; slot <= map.size(); ++slot) {
        const auto key = std::to_string(slot);
        if (!map.contains(key)) throw Error("INVALID_SUPPLY_SLOTS");
        items.push_back(positive(map.at(key)));
    }
    ctx.change("supplies.slots", {{"itemIds", items}});
    return ctx.in;
}
} // namespace

Json supplies_packet(Context& ctx) {
    if (ctx.players.catalog().at("supplies").empty()) throw Error("SUPPLIES_DISABLED");
    if (ctx.request == "PlayerCookArgsReq" || ctx.request == "PlayerCookReq") return cook(ctx);
    if (ctx.request == "GetWidgetSlotReq" || ctx.request == "_GetWidgetQuickSlotListReq") return get_slot(ctx);
    if (ctx.request == "_SetWidgetQuickSlotListReq") {
        fields(ctx.in, {}, {"_material_id_list", "_current_slot_num"});
        Json args{{"itemIds", ctx.in.value("_material_id_list", Json::array())}};
        if (ctx.in.contains("_current_slot_num")) args["slot"] = id(ctx.in, "_current_slot_num");
        return quick_list(ctx.change("supplies.slots", args));
    }
    if (ctx.request == "SetWidgetSlotReq") return set_slot(ctx);
    if (ctx.request == "SetUpLunchBoxWidgetReq") return lunch_box(ctx);
    if (ctx.request == "QuickUseWidgetReq") {
        fields(ctx.in, {}, {"client_sequence"});
        const auto item = domain::supplies::selected(ctx.read());
        ctx.change("supplies.use", Json::object());
        return {{"material_id", item}, {"client_sequence", ctx.in.value("client_sequence", 0U)}};
    }
    if (ctx.request == "WidgetDoBagReq") {
        fields(ctx.in, {"material_id"});
        ctx.change("supplies.use", {{"itemId", id(ctx.in, "material_id")}});
        return ctx.in;
    }
    throw Error("UNKNOWN_REQUEST");
}
} // namespace io::xiaohua::protocol::handlers
