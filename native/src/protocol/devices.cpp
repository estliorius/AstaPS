#include "devices.hpp"
#include "vector.hpp"
#include <io/xiaohua/domain/rule_data.hpp>
#include <set>

namespace io::xiaohua::protocol::handlers {
namespace {
using domain::rule_data::fields;

const Json& instance(const Json& state, int handle, const char* kind) {
    for (const auto& item : section(section(state, "devices"), "instances")) {
        if (item.at("entityId") == handle) {
            if (item.at("kind") != kind) throw Error("INVALID_DEVICE_KIND");
            return item;
        }
    }
    throw Error("DEVICE_NOT_FOUND");
}

Json create(Context& ctx) {
    fields(ctx.in, {"config_id", "owner_entity_id"}, {"init_pos"});
    if (id(ctx.in, "owner_entity_id") != ctx.uid) throw Error("UID_MISMATCH");
    const auto config = id(ctx.in, "config_id");
    const auto& state = ctx.change("devices.place", {{"deviceId", config}});
    const auto& item = state.at("devices").at("instances").at(std::to_string(config));
    const auto& pos = item.at("position");
    if (ctx.in.contains("init_pos") && grid_point(ctx.in.at("init_pos")) != pos) throw Error("INVALID_POSITION");
    return {{"owner_entity_id", ctx.uid}, {"config_id", config}, {"entity_id", item.at("entityId")},
            {"init_pos", {{"x", pos.at(0)}, {"y", pos.at(1)}, {"z", pos.at(2)}}}};
}

Json platform(Context& ctx) {
    fields(ctx.in, {"entity_id", "op_type"});
    const auto handle = id(ctx.in, "entity_id");
    instance(ctx.read(), handle, "platform");
    const auto& type = ctx.in.at("op_type");
    const bool enable = type == "OpType_OP_ACTIVATE";
    if (!enable && type != "OpType_OP_DEACTIVATE") throw Error("INVALID_DEVICE_STATE");
    ctx.change("devices.set", {{"entityId", handle}, {"enabled", enable}});
    return ctx.in;
}

Json barriers(Context& ctx) {
    fields(ctx.in, {"scene_id"}, {"add_obstacles", "remove_obstacle_ids"});
    const auto& state = ctx.read();
    const auto scene = id(ctx.in, "scene_id");
    if (section(state, "scene").value("sceneId", 0) != scene) throw Error("WRONG_SCENE");
    std::set<int> seen;
    auto changes = Json::array();
    auto add = [&](int handle, bool enabled) -> const Json& {
        if (!seen.insert(handle).second) throw Error("DUPLICATE_ID");
        const auto& item = instance(state, handle, "barrier");
        if (item.at("sceneId") != scene) throw Error("WRONG_SCENE");
        changes.push_back({{"entityId", handle}, {"enabled", enabled}});
        return item.at("definition");
    };
    if (ctx.in.contains("add_obstacles")) {
        for (const auto& box : batch(ctx.in, "add_obstacles")) {
            fields(box, {"obstacle_id", "center", "extents", "shape"});
            const auto& spec = add(id(box, "obstacle_id"), true);
            // The packet describes a configured box. Only its server handle
            // is used by the state transition; no client geometry is installed.
            if (box.at("shape") != "ShapeType_OBSTACLE_SHAPE_BOX" ||
                grid_point(box.at("center")) != spec.at("position") || grid_point(box.at("extents")) != spec.at("extents"))
                throw Error("INVALID_DEVICE_BOX");
        }
    }
    if (ctx.in.contains("remove_obstacle_ids"))
        for (const auto& value : batch(ctx.in, "remove_obstacle_ids")) add(positive(value), false);
    if (changes.empty() || changes.size() > 16) throw Error("INVALID_BATCH");
    ctx.change("devices.set", changes);
    return ctx.in;
}
} // namespace

Json devices_packet(Context& ctx) {
    if (ctx.request == "EvtCreateGadgetNotify") return create(ctx);
    if (ctx.request == "EvtDestroyGadgetNotify") {
        fields(ctx.in, {"entity_id"});
        ctx.change("devices.remove", {{"entityId", id(ctx.in, "entity_id")}});
        return ctx.in;
    }
    if (ctx.request == "UpdateAbilityCreatedMovingPlatformNotify") return platform(ctx);
    if (ctx.request == "ObstacleModifyNotify") return barriers(ctx);
    throw Error("UNKNOWN_REQUEST");
}
} // namespace io::xiaohua::protocol::handlers
