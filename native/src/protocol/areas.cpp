#include "areas.hpp"
#include <io/xiaohua/domain/rule_data.hpp>

#include <algorithm>
#include <cmath>
#include <set>

namespace io::xiaohua::protocol::handlers {
namespace {
using domain::rule_data::fields;

const Json& lookup(Context& ctx, const std::string& key) {
    const auto& scenes = ctx.players.catalog().at("scenes");
    if (!scenes.contains(key)) throw Error("UNKNOWN_SCENE");
    return scenes.at(key);
}

bool visited(const Json& record, const std::string& key) {
    return section(record, "visited").contains(key) ||
           (record.contains("sceneId") && record.at("sceneId") == identifier(key));
}

const Json& entity(const Json& scene, int entity_id, bool npc) {
    const auto& entries = scene.at("entities");
    const auto key = std::to_string(entity_id);
    if (!entries.contains(key)) throw Error("UNKNOWN_SCENE_ENTITY");
    const auto& entry = entries.at(key);
    if ((entry.at("kind") == "npc") != npc) throw Error("INVALID_ENTITY_KIND");
    return entry;
}

const Json& current(Context& ctx) {
    const auto& record = section(ctx.read(), "scene");
    if (!record.contains("sceneId")) throw Error("NO_ACTIVE_SCENE");
    return lookup(ctx, std::to_string(positive(record.at("sceneId"))));
}

void match(const Json& input, string_view field, int expected) {
    if (input.contains(field) && input.at(field) != expected) throw Error("INVALID_INTERACTION");
}

std::int64_t coordinate(const Json& pos, string_view field) {
    if (!pos.contains(field)) return 0;
    const auto& value = pos.at(field);
    if (!value.is_number()) throw Error("INVALID_POSITION");
    const auto axis = value.get<double>();
    if (!std::isfinite(axis) || std::abs(axis) > 1'000'000 || std::trunc(axis) != axis)
        throw Error("INVALID_POSITION");
    return static_cast<std::int64_t>(axis);
}
} // namespace

Json scene_area(Context& ctx) {
    ctx.self("belong_uid");
    const auto scene = id(ctx.in, "scene_id");
    const auto key = std::to_string(scene);
    lookup(ctx, key);
    Json reply{{"scene_id", scene}};
    if (visited(section(ctx.read(), "scene"), key)) reply["area_id_list"] = Json::array({scene});
    return reply;
}

Json map_areas(Context& ctx) {
    const auto& record = section(ctx.read(), "scene");
    auto reply = Json::object();
    for (const auto& [key, scene] : ctx.players.catalog().at("scenes").items()) {
        reply["map_area_info_list"].push_back({{"map_area_id", identifier(key)}, {"is_open", visited(record, key)}});
    }
    return reply;
}

Json area_exploration(Context& ctx) {
    const auto& ids = section(ctx.in, "area_id_list");
    if (!ids.is_array() || ids.empty() || ids.size() > 128) throw Error("INVALID_BATCH");
    const auto& record = section(ctx.read(), "scene");
    const auto& history = section(record, "entities");
    std::set<int> unique;
    Json points = Json::array();
    std::size_t total = 0, earned = 0;
    for (const auto& item : ids) {
        const auto area = positive(item);
        if (!unique.insert(area).second) throw Error("DUPLICATE_ID");
        const auto key = std::to_string(area);
        const auto& entities = lookup(ctx, key).at("entities");
        std::size_t count = visited(record, key) ? 1 : 0;
        for (const auto& [entity_id, info] : entities.items()) {
            if (section(history, entity_id).contains("usedAt")) ++count;
        }
        points.push_back(count);
        earned += count;
        total += 1 + entities.size();
    }
    Json reply{{"area_id_list", ids}};
    if (ctx.request == "GetAreaExplorePointReq") reply["explore_point_list"] = std::move(points);
    else reply["_area_explore_percent"] = earned * 100 / total;
    return reply;
}

Json npc_positions(Context& ctx) {
    const auto scene_id = id(ctx.in, "scene_id");
    const auto key = std::to_string(scene_id);
    const auto& scene = lookup(ctx, key);
    if (!visited(section(ctx.read(), "scene"), key)) throw Error("SCENE_NOT_VISITED");
    Json reply{{"scene_id", scene_id}};
    auto append = [&](int npc, const Json& entry) {
        const auto& p = entry.at("position");
        reply["npc_info_list"].push_back({{"npc_id", npc}, {"pos", {{"x", p[0]}, {"y", p[1]}, {"z", p[2]}}}});
    };
    if (!ctx.in.contains("npc_id_list")) {
        for (const auto& [id, entry] : scene.at("entities").items()) {
            if (entry.at("kind") == "npc") append(identifier(id), entry);
        }
    } else {
        std::set<int> unique;
        for (const auto& value : batch(ctx.in, "npc_id_list")) {
            const auto npc = positive(value);
            if (!unique.insert(npc).second) throw Error("DUPLICATE_ID");
            append(npc, entity(scene, npc, true));
        }
    }
    return reply;
}

Json enter_area(Context& ctx) {
    const auto area = id(ctx.in, "area_id");
    if (ctx.in.contains("area_type") && ctx.in.at("area_type") != 1) throw Error("UNKNOWN_AREA_TYPE");
    ctx.change("scene.enter", {{"sceneId", area}});
    return {{"area_id", area}, {"area_type", 1}};
}

Json gadget_interact(Context& ctx) {
    // Proto3 omits the default FINISH operation. Do not accept START as a second
    // way to claim the same interaction, or silently ignore a payment request.
    fields(ctx.in, {"gadget_entity_id"}, {"gadget_id", "interact_count"});
    const auto gadget = id(ctx.in, "gadget_entity_id");
    match(ctx.in, "gadget_id", gadget);
    match(ctx.in, "interact_count", 1);
    const auto& entry = entity(current(ctx), gadget, false);
    ctx.change("scene.interact", {{"entityId", gadget}});
    return {{"gadget_id", gadget}, {"gadget_entity_id", gadget},
            {"interact_type", entry.at("kind") == "chest" ? "InteractType_INTERACT_OPEN_CHEST"
                                                          : "InteractType_INTERACT_QUEST_GADGET"}};
}

Json npc_talk(Context& ctx) {
    ctx.self("entity_id");
    const auto npc = id(ctx.in, "npc_entity_id");
    match(ctx.in, "talk_id", npc);
    entity(current(ctx), npc, true);
    ctx.change("scene.interact", {{"entityId", npc}});
    return {{"npc_entity_id", npc}, {"cur_talk_id", npc}, {"entity_id", ctx.uid}};
}

Json move_self(Context& ctx) {
    if (id(ctx.in, "entity_id") != ctx.uid) throw Error("UID_MISMATCH");
    const auto& motion = section(ctx.in, "motion_info");
    fields(motion, {"pos"});
    const auto& pos = motion.at("pos");
    Json target = Json::array({coordinate(pos, "x"), coordinate(pos, "y"), coordinate(pos, "z")});
    ctx.change("scene.move", {{"position", std::move(target)}});
    // Echo sequence metadata only. Neither field is a server clock or revision.
    return {{"entity_id", ctx.uid}, {"scene_time", ctx.in.value("scene_time", 0U)},
            {"reliable_seq", ctx.in.value("reliable_seq", 0U)}};
}

Json discover_waypoint(Context& ctx) {
    ctx.change("waypoint.discover", {{"sceneId", id(ctx.in, "scene_id")}, {"pointId", id(ctx.in, "point_id")}});
    return Json::object();
}

Json select_worktop(Context& ctx) {
    fields(ctx.in, {"gadget_entity_id", "option_id"});
    const auto target = id(ctx.in, "gadget_entity_id");
    if (entity(current(ctx), target, false).at("kind") != "switch") throw Error("INVALID_ENTITY_KIND");
    ctx.change("scene.choose", {{"entityId", target}, {"optionId", id(ctx.in, "option_id")}});
    return ctx.in;
}

Json group_interaction(Context& ctx) {
    // This adapter can only invoke the same two verified entity actions as
    // ordinary interaction. It never resolves a client-supplied script name.
    const auto event = id(ctx.in, "event_type");
    if (event == 1) fields(ctx.in, {"group_id", "source_entity_id", "target_entity_id", "event_type"}, {"token"});
    else if (event == 2)
        fields(ctx.in, {"group_id", "source_entity_id", "target_entity_id", "event_type", "param1"}, {"token"});
    else throw Error("UNSUPPORTED_GROUP_EVENT");
    ctx.self("source_entity_id");
    if (section(ctx.read(), "scene").value("sceneId", 0) != id(ctx.in, "group_id")) throw Error("NO_ACTIVE_SCENE");
    Json args{{"entityId", id(ctx.in, "target_entity_id")}};
    if (event == 2) args["optionId"] = id(ctx.in, "param1");
    ctx.change(event == 1 ? "scene.interact" : "scene.choose", args);
    return {{"token", ctx.in.value("token", 0U)}};
}

Json enter_waypoint_region(Context& ctx) {
    discover_waypoint(ctx);
    return {{"scene_id", id(ctx.in, "scene_id")}, {"point_list", Json::array({id(ctx.in, "point_id")})}};
}

Json quest_transmit(Context& ctx) {
    fields(ctx.in, {"quest_id", "point_id"});
    const auto quest = id(ctx.in, "quest_id");
    const auto point = id(ctx.in, "point_id");
    const auto& record = section(ctx.read(), "scene");
    if (!record.contains("sceneId")) throw Error("NO_ACTIVE_SCENE");
    const auto scene = positive(record.at("sceneId"));
    const auto key = std::to_string(scene);
    lookup(ctx, key);
    const auto& world = ctx.players.catalog().at("world");
    const auto& points = section(section(section(world, "scenes"), key), "points");
    const auto& definition = section(points, std::to_string(point));
    const auto& required = section(definition, "requiresQuests");
    if (std::find(required.begin(), required.end(), quest) == required.end()) throw Error("QUEST_POINT_MISMATCH");
    // The domain also checks all prerequisites and the player's unlock history.
    ctx.change("waypoint.teleport", {{"sceneId", scene}, {"pointId", point}});
    return ctx.in;
}

Json region_search(Context& ctx) {
    const auto& record = section(ctx.read(), "scene");
    const auto& regions = section(record, "regions");
    Json reply{{"uid", ctx.uid}};
    for (const auto& [key, scene] : ctx.players.catalog().at("scenes").items()) {
        if (!scene.contains("zones")) continue;
        Json info{{"id", identifier(key)}, {"is_entered", visited(record, key)}};
        for (const auto& zone : scene.at("zones")) {
            if (!zone.contains("regionId")) continue;
            const auto region = positive(zone.at("regionId"));
            const auto& data = section(regions, std::to_string(region));
            const auto state = data.contains("completedAt") ? "RegionSearchState_REGION_SEARCH_FINISHED" :
                               data.empty() ? "RegionSearchState_REGION_SEARCH_UNSTARTED" :
                                              "RegionSearchState_REGION_SEARCH_STARTED";
            info["region_search_list"].push_back({{"region_search_id", region}, {"state", state},
                {"is_entered", data.value("inside", false)}, {"progress", data.value("visits", 0)}});
        }
        if (info.contains("region_search_list")) reply["region_search_list"].push_back(std::move(info));
    }
    return reply;
}
} // namespace io::xiaohua::protocol::handlers
