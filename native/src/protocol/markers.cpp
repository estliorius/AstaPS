#include "handlers.hpp"
#include <array>

namespace io::xiaohua::protocol::handlers {
namespace {
constexpr std::array<string_view, 7> point_types = {
    "MapMarkPointType_NPC", "MapMarkPointType_QUEST", "MapMarkPointType_SPECIAL",
    "MapMarkPointType_MINE", "MapMarkPointType_COLLECTION", "MapMarkPointType_MONSTER",
    "MapMarkPointType_FISH_POOL"};
constexpr std::array<string_view, 3> sources = {
    "MapMarkFromType_NOE", "MapMarkFromType_MONSTER", "MapMarkFromType_QUEST"};

template <std::size_t N>
std::size_t index(const Json& value, string_view key, const std::array<string_view, N>& names) {
    if (!value.contains(key)) return 0;
    if (value.at(key).is_string()) {
        const auto& item = value.at(key).get_ref<const std::string&>();
        for (std::size_t i = 0; i < N; ++i) if (item == names[i]) return i;
    }
    throw Error("INVALID_MARK_TYPE");
}

Json mark(const Json& data) {
    const auto& pos = data.at("pos");
    const auto zero = Json(0);
    return {{"sceneId", id(data, "scene_id")}, {"layerId", data.value("_map_layer_id", zero)},
            {"position", {pos.value("x", zero), pos.value("y", zero), pos.value("z", zero)}},
            {"type", index(data, "point_type", point_types)}, {"source", index(data, "from_type", sources)},
            {"name", data.value("name", "")}, {"monsterId", data.value("monster_id", zero)},
            {"questId", data.value("quest_id", zero)}};
}
} // namespace

bool read_markers(const Json& input) {
    return input.contains("op") && input.at("op") == "Operation_GET";
}

Json markers(Context& ctx) {
    if (!read_markers(ctx.in)) {
        const auto operation = ctx.in.value("op", Json("Operation_ADD"));
        if (operation == "Operation_MOD") {
            ctx.change("map.move", {{"mark", mark(ctx.in.at("mark"))}, {"from", mark(ctx.in.at("old"))}});
        } else if (operation == "Operation_DEL" || operation == "Operation_ADD") {
            ctx.change(operation == "Operation_DEL" ? "map.remove" : "map.add", {{"mark", mark(ctx.in.at("mark"))}});
        } else throw Error("INVALID_MARK_OPERATION");
    }
    Json reply = Json::object();
    for (const auto& record : section(ctx.read(), "markers")) {
        const auto& pos = record.at("position");
        reply["mark_list"].push_back({
            {"scene_id", record.at("sceneId")}, {"_map_layer_id", record.at("layerId")},
            {"pos", {{"x", pos.at(0)}, {"y", pos.at(1)}, {"z", pos.at(2)}}},
            {"name", record.at("name")}, {"point_type", record.at("type")}, {"from_type", record.at("source")},
            {"monster_id", record.at("monsterId")}, {"quest_id", record.at("questId")}});
    }
    return reply;
}
} // namespace io::xiaohua::protocol::handlers
