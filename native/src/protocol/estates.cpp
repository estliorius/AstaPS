#include "estates.hpp"
#include <io/xiaohua/domain/rule_data.hpp>

namespace io::xiaohua::protocol::handlers {
namespace {
using domain::rule_data::fields;

Json location(Context& ctx, const Json& state) {
    const auto& place = state.at("estates").at("location");
    const auto& pos = place.at("position");
    const Json player{{"uid", ctx.uid}, {"pos", {{"x", pos.at(0)}, {"z", pos.at(2)}}}};
    return {{"scene_id", place.at("sceneId")}, {"player_loc_list", Json::array({player})}};
}

Json points(const Json& state) {
    const auto& data = state.at("estates");
    const auto& place = data.at("location");
    const auto& pos = place.at("position");
    Json mark{{"scene_id", place.at("sceneId")}, {"module_id", data.at("moduleId")},
              {"safe_point_pos", {{"x", pos.at(0)}, {"z", pos.at(2)}}}};
    int index = 0;
    for (const auto& item : state.at("housing").at("placements")) {
        mark["furniture_list"].push_back({{"guid", ++index}, {"furniture_id", item.at("furnitureId")},
                                          {"pos", {{"x", item.at("x")}, {"z", item.at("z")}}}});
    }
    return {{"mark_point_data_list", Json::array({mark})}};
}

Json transfer(Context& ctx) {
    fields(ctx.in, {}, {"guid", "_is_transfer_to_main_house_point", "is_transfer_to_safe_point"});
    const bool door = ctx.in.value("_is_transfer_to_main_house_point", false);
    const bool safe = ctx.in.value("is_transfer_to_safe_point", false);
    if (door + safe + ctx.in.contains("guid") != 1) throw Error("UNKNOWN_HOME_POINT");
    Json args{{"target", safe ? "safe" : door ? "door" : "furniture"}};
    if (ctx.in.contains("guid")) args["guid"] = id(ctx.in, "guid");
    return location(ctx, ctx.change("estates.transfer", args));
}
} // namespace

Json estates_packet(Context& ctx) {
    if (ctx.request == "HomeChooseModuleReq") {
        fields(ctx.in, {"module_id"});
        ctx.change("estates.choose", {{"moduleId", id(ctx.in, "module_id")}});
    } else if (ctx.request == "HomeChangeModuleReq") {
        fields(ctx.in, {"target_module_id"});
        ctx.change("estates.change", {{"moduleId", id(ctx.in, "target_module_id")}});
    } else if (ctx.request == "HomeModuleSeenReq") {
        fields(ctx.in, {}, {"seen_module_id_list"});
        ctx.change("estates.seen", {{"moduleIds", batch(ctx.in, "seen_module_id_list")}});
    } else if (ctx.request == "HomeSaveArrangementNoChangeReq") {
        fields(ctx.in, {"scene_id"});
        ctx.change("estates.noChange", {{"sceneId", id(ctx.in, "scene_id")}});
    } else if (ctx.request == "HomeSceneInitFinishReq") {
        fields(ctx.in, {});
        return points(ctx.change("estates.init", Json::object()));
    } else if (ctx.request == "HomeTransferReq") {
        return transfer(ctx);
    } else if (ctx.request == "HomeSceneJumpReq") {
        fields(ctx.in, {}, {"is_enter_room_scene"});
        return location(ctx, ctx.change("estates.jump", {{"indoor", ctx.in.value("is_enter_room_scene", false)}}));
    } else throw Error("UNKNOWN_REQUEST");
    return ctx.in;
}
} // namespace io::xiaohua::protocol::handlers
