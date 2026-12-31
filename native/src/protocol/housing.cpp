#include "housing.hpp"
#include <io/xiaohua/domain/rule_data.hpp>

#include <cmath>

namespace io::xiaohua::protocol::handlers {
namespace {
using domain::rule_data::fields;
const Json empty = Json::object();

const Json& config(Context& ctx) {
    const auto& rules = ctx.players.catalog().at("housing");
    if (rules.empty()) throw Error("HOUSING_DISABLED");
    return rules;
}

const Json& home(Context& ctx) {
    const auto& state = ctx.read();
    if (!state.contains("housing")) throw Error("HOME_REQUIRED");
    return state.at("housing");
}

Json jobs(const Json& housing) {
    auto result = Json::object();
    for (const auto& [slot, order] : housing.at("jobs").items()) {
        const auto start = domain::number(order.at("startedAt"), 0, UINT32_MAX);
        result["furniture_make_data_list"].push_back({
            {"index", identifier(slot)}, {"make_id", order.at("furnitureId")}, {"begin_time", start},
            {"dur_time", order.at("seconds")}, {"avatar_id", order.value("avatarId", 0)}});
    }
    return result;
}

Json finish(Context& ctx, bool cancel) {
    fields(ctx.in, {"index", "make_id"});
    const auto recipe = id(ctx.in, "make_id");
    const Json args{{"slotId", id(ctx.in, "index")}, {"furnitureId", recipe}};
    const auto& record = ctx.change(cancel ? "home.cancel" : "home.take", args).at("housing");
    Json result{{"make_id", recipe}, {"furniture_make_slot", jobs(record)}};
    if (!cancel) result["output_item_list"].push_back({{"item_id", recipe}, {"count", 1}});
    return result;
}

// Each private home has one block. Wire GUIDs describe row order in this
// snapshot, never authority to create or move furniture a player does not own.
Json layout(const Json& scene_id, const Json& data) {
    Json block{{"block_id", 1}, {"is_unlocked", true}, {"comfort_value", data.at("comfort")}};
    int index = 0;
    for (const auto& item : data.at("placements")) {
        block["deploy_furniture_list"].push_back({
            {"guid", ++index}, {"furniture_id", item.at("furnitureId")},
            {"spawn_pos", {{"x", item.at("x")}, {"z", item.at("z")}}},
            {"spawn_rot", {{"y", item.at("rotation")}}}});
    }
    return {{"scene_id", scene_id}, {"comfort_value", data.at("comfort")},
            {"block_arrangement_info_list", Json::array({std::move(block)})}};
}

int coordinate(const Json& vector, string_view name) {
    const auto value = vector.value(name, Json(0));
    if (!value.is_number()) throw Error("INVALID_POSITION");
    const auto axis = value.get<double>();
    if (!std::isfinite(axis) || axis < 0 || axis > 270 || std::trunc(axis) != axis)
        throw Error("INVALID_POSITION");
    return static_cast<int>(axis);
}

Json placements(Context& ctx, const Json& info) {
    fields(info, {"scene_id", "block_arrangement_info_list"}, {"comfort_value"});
    if (info.at("scene_id") != config(ctx).at("sceneId")) throw Error("UNKNOWN_HOME_SCENE");
    const auto& blocks = info.at("block_arrangement_info_list");
    if (!blocks.is_array() || blocks.size() != 1) throw Error("INVALID_HOME_LAYOUT");
    const auto& block = blocks.front();
    fields(block, {"block_id"}, {"deploy_furniture_list", "is_unlocked", "comfort_value"});
    if (block.at("block_id") != 1) throw Error("INVALID_HOME_LAYOUT");
    const auto& items = section(block, "deploy_furniture_list");
    if (items.size() > 128) throw Error("INVALID_HOME_LAYOUT");
    auto result = Json::array();
    for (const auto& item : items) {
        fields(item, {"furniture_id", "spawn_pos"}, {"spawn_rot", "guid"});
        const auto& pos = item.at("spawn_pos");
        const auto& rot = section(item, "spawn_rot");
        fields(pos, {}, {"x", "z"});
        fields(rot, {}, {"y"});
        result.push_back({{"furnitureId", id(item, "furniture_id")}, {"x", coordinate(pos, "x")},
                          {"z", coordinate(pos, "z")}, {"rotation", coordinate(rot, "y")}});
    }
    return result;
}

Json slot_info(int slot, const Json& plan) {
    return {{"slot_id", slot}, {"scene_id", plan.at("sceneId")}, {"block_id", 1},
            {"create_time", domain::number(plan.at("createdAt"), 0, UINT32_MAX)}};
}
} // namespace

Json enter_home(Context& ctx) {
    fields(ctx.in, {}, {"target_uid"});
    ctx.self("target_uid");
    ctx.change("home.enter", empty);
    return {{"target_uid", ctx.uid}};
}

Json home_edit(Context& ctx) {
    const auto enable = ctx.in.value("is_enter_edit_mode", false);
    ctx.change("home.edit", {{"enabled", enable}});
    return {{"is_enter_edit_mode", enable}};
}

Json home_edit_ready(Context& ctx) {
    ctx.change("home.editReady", empty);
    return empty;
}

Json update_home_layout(Context& ctx) {
    fields(ctx.in, {"scene_arrangement_info"});
    ctx.change("home.arrange", {{"placements", placements(ctx, ctx.in.at("scene_arrangement_info"))}});
    return empty;
}

Json furniture_list(Context& ctx) {
    const auto& record = home(ctx);
    Json result{{"furniture_make_slot", jobs(record)}, {"_furniture_make_slot_num", config(ctx).at("workstations")}};
    for (const auto& [key, count] : record.at("furniture").items())
        result["make_info_list"].push_back({{"furniture_id", identifier(key)}, {"make_count", count}});
    return result;
}

Json furniture_start(Context& ctx) {
    Json args{{"furnitureId", id(ctx.in, "make_id")}};
    if (ctx.in.contains("avatar_id")) args["avatarId"] = id(ctx.in, "avatar_id");
    return {{"furniture_make_slot", jobs(ctx.change("home.make", args).at("housing"))}};
}

Json furniture_cancel(Context& ctx) {
    return finish(ctx, true);
}

Json furniture_take(Context& ctx) {
    return finish(ctx, false);
}

Json collect_home_coin(Context& ctx) {
    const auto& rules = config(ctx);
    const auto& record = ctx.change("home.collect", empty).at("housing");
    Json coins{{"store_limit", rules.at("coinLimit")}, {"store_value", record.at("coins")}};
    if (record.at("income") != 0) {
        const auto next = domain::number(record.at("intervalStartedAt"), 0, UINT32_MAX)
                        + positive(rules.at("intervalSeconds"));
        if (next > UINT32_MAX) throw Error("INVALID_TIME");
        coins["next_refresh_time"] = next;
    }
    return {{"home_coin", std::move(coins)}};
}

Json home_level_reward(Context& ctx) {
    const auto level = id(ctx.in, "level");
    ctx.change("home.reward", {{"level", level}});
    return {{"level", level}};
}

Json furniture_counts(Context& ctx) {
    Json counts = Json::object(), result = Json::object();
    for (const auto& placement : home(ctx).at("placements")) {
        const auto key = std::to_string(positive(placement.at("furnitureId")));
        counts[key] = counts.value(key, 0) + 1;
    }
    for (const auto& [key, count] : counts.items())
        result["furniture_arrange_count_list"].push_back({{"key", identifier(key)}, {"value", count}});
    return result;
}

Json home_layout(Context& ctx) {
    const auto& id = config(ctx).at("sceneId");
    if (ctx.in.contains("scene_id_list") && ctx.in.at("scene_id_list") != Json::array({id}))
        throw Error("UNKNOWN_HOME_SCENE");
    return {{"scene_arrangement_info_list", Json::array({layout(id, home(ctx))})}};
}

Json blueprint_list(Context& ctx) {
    Json result = Json::object();
    for (const auto& [slot, plan] : home(ctx).at("blueprints").items())
        result["slot_info_list"].push_back(slot_info(identifier(slot), plan));
    return result;
}

Json blueprint_preview(Context& ctx) {
    fields(ctx.in, {"slot_id"});
    const auto slot = std::to_string(id(ctx.in, "slot_id"));
    const auto& plans = home(ctx).at("blueprints");
    if (!plans.contains(slot)) throw Error("UNKNOWN_BLUEPRINT");
    const auto& plan = plans.at(slot);
    return {{"scene_arrangement_info", layout(plan.at("sceneId"), plan)}};
}

Json blueprint_save(Context& ctx) {
    fields(ctx.in, {"slot_id"}, {"scene_arrangement_info"});
    const auto slot = id(ctx.in, "slot_id");
    if (ctx.in.contains("scene_arrangement_info") &&
        placements(ctx, ctx.in.at("scene_arrangement_info")) != home(ctx).at("placements"))
        throw Error("LAYOUT_MISMATCH");
    const auto& state = ctx.change("home.blueprint.save", {{"slotId", slot}});
    return {{"slot_info", slot_info(slot, state.at("housing").at("blueprints").at(std::to_string(slot)))}};
}

Json blueprint_delete(Context& ctx) {
    const auto slot = id(ctx.in, "slot_id");
    ctx.change("home.blueprint.delete", {{"slotId", slot}});
    return {{"slot_id", slot}};
}
} // namespace io::xiaohua::protocol::handlers
