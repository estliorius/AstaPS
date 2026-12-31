#include "navigation.hpp"
#include <io/xiaohua/domain/navigation.hpp>
#include <io/xiaohua/domain/rule_data.hpp>

#include <cmath>

namespace io::xiaohua::protocol::handlers {
namespace {
using domain::rule_data::fields;

Json point(const Json& vector) {
    Json result = Json::array();
    for (const auto* field : {"x", "y", "z"}) {
        const auto value = vector.value(field, Json(0));
        if (!value.is_number()) throw Error("INVALID_POSITION");
        const auto coordinate = value.get<double>();
        if (!std::isfinite(coordinate) || std::abs(coordinate) > 1'000'000 || std::trunc(coordinate) != coordinate)
            throw Error("INVALID_POSITION");
        result.push_back(static_cast<std::int64_t>(coordinate));
    }
    return result;
}
} // namespace

Json change_game_time(Context& ctx) {
    // Non-default force flags are deliberately outside the supported subset.
    fields(ctx.in, {}, {"game_time", "extra_days"});
    const auto days = ctx.in.value("extra_days", 0U);
    const auto& state = ctx.change("clock.set", {{"minute", ctx.in.value("game_time", 0U)}, {"extraDays", days}});
    return {{"cur_game_time", state.at("navigation").at("minute")}, {"extra_days", days}};
}

Json set_game_time(Context& ctx) {
    fields(ctx.in, {}, {"game_time", "client_game_time"});
    const auto& state = ctx.change("clock.set", {{"minute", ctx.in.value("game_time", 0U)}});
    return {{"game_time", state.at("navigation").at("minute")},
            {"client_game_time", ctx.in.value("client_game_time", 0U)}};
}

Json lock_game_time(Context& ctx) {
    const auto& state = ctx.change("clock.pause", {{"paused", ctx.in.value("is_lock", false)}});
    return {{"uid", ctx.uid}, {"game_time", state.at("navigation").at("minute")}};
}

Json navigation_ready(Context& ctx) {
    fields(ctx.in, {"scene_id"}, {"version"});
    const auto scene_id = id(ctx.in, "scene_id");
    const auto& catalog = ctx.players.catalog();
    const auto& scenes = catalog.at("scenes");
    const auto key = std::to_string(scene_id);
    if (!scenes.contains(key)) throw Error("UNKNOWN_SCENE");
    const auto& scene = scenes.at(key);
    if (ctx.in.contains("version") && ctx.in.at("version") != scene.value("navVersion", 1))
        throw Error("NAV_VERSION_MISMATCH");
    // Check that the saved position can return to spawn on this version of the
    // authoritative map. The request never creates geometry or moves the actor.
    domain::navigation::path(ctx.read(), catalog, scene_id, scene.at("spawn"));
    return Json::object();
}

Json query_path(Context& ctx) {
    fields(ctx.in, {"scene_id", "destination_pos"}, {"query_id", "query_type", "source_pos"});
    if (ctx.in.contains("query_type") && ctx.in.at("query_type") != "OptionType_OPTION_NORMAL")
        throw Error("UNSUPPORTED_PATH_QUERY");
    const auto& destination = ctx.in.at("destination_pos");
    const bool repeated = ctx.request == "QueryPathReq";
    if (repeated && (!destination.is_array() || destination.size() != 1)) throw Error("INVALID_DESTINATION");
    const auto target = point(repeated ? destination.front() : destination);
    const auto& state = ctx.read();
    if (ctx.in.contains("source_pos") && section(section(state, "scene"), "position") != point(ctx.in.at("source_pos")))
        throw Error("POSITION_MISMATCH");
    const auto route = domain::navigation::path(state, ctx.players.catalog(), id(ctx.in, "scene_id"), target);
    Json out{{"query_id", ctx.in.value("query_id", 0)}, {"query_status", "PathStatusType_STATUS_SUCC"}};
    for (const auto& pos : route) {
        out["corners"].push_back({{"x", pos[0]}, {"y", pos[1]}, {"z", pos[2]}});
    }
    return out;
}
} // namespace io::xiaohua::protocol::handlers
