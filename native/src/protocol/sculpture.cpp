#include "sculpture.hpp"
#include "vector.hpp"
#include <io/xiaohua/domain/rule_data.hpp>

#include <charconv>

namespace io::xiaohua::protocol::handlers {
namespace {
using domain::rule_data::fields;
constexpr auto automatic = "ICE_CREATURE_AUTO_REPLACE_AUTO_REPLACE";
constexpr auto manual = "ICE_CREATURE_AUTO_REPLACE_NOT_AUTO_REPLACE";
constexpr auto area = "ICE_CREATURE_LIMIT_TYPE_AREA_LIMIT";

// An entity handle is local to a player. Wire references must also bind its
// owner so two people's first works cannot be confused.
std::string guid(int uid, int handle) {
    const auto prefix = static_cast<std::uint64_t>(uid) << 32;
    return std::to_string(prefix | static_cast<std::uint32_t>(handle));
}

int local_id(int uid, const Json& value) {
    if (!value.is_string()) throw Error("INVALID_ID");
    const auto& input = value.get_ref<const std::string&>();
    std::uint64_t raw{};
    const auto end = input.data() + input.size();
    const auto [ptr, ec] = std::from_chars(input.data(), end, raw);
    if (ec != std::errc{} || ptr != end || !raw || input.front() == '0') throw Error("INVALID_ID");
    if ((raw >> 32) != static_cast<std::uint32_t>(uid)) throw Error("UID_MISMATCH");
    return positive(static_cast<std::uint32_t>(raw));
}

Json choose(Context& ctx) {
    fields(ctx.in, {"type", "gadget_id", "auto_replace"});
    const auto& mode = ctx.in.at("auto_replace");
    if (mode != automatic && mode != manual) throw Error("INVALID_SCULPTURE");
    const auto type = id(ctx.in, "type");
    const auto& state = ctx.change("sculpture.select", {{"type", type}, {"modelId", id(ctx.in, "gadget_id")},
                                                        {"autoReplace", mode == automatic}});
    const auto& choice = state.at("sculpture").at("selected").at(std::to_string(type));
    const Json entry{{"type", type}, {"gadget_id", choice.at("modelId")},
                     {"auto_replace", choice.at("autoReplace").get<bool>() ? automatic : manual}};
    return {{"type_gadget_list", Json::array({entry})}};
}

Json build(Context& ctx) {
    fields(ctx.in, {"gadget_id", "map_layer_id", "pos", "build_detail"}, {"rot", "replace_guid_list", "limit_type"});
    if (ctx.in.contains("limit_type") && ctx.in.at("limit_type") != area) throw Error("SCULPTURE_SITE");
    const auto& detail = ctx.in.at("build_detail");
    fields(detail, {"beacon"});
    fields(detail.at("beacon"), {"icon_id"});
    const auto rotation = grid_point(section(ctx.in, "rot"));
    if (rotation.at(0) != 0 || rotation.at(2) != 0) throw Error("INVALID_SCULPTURE");
    Json args{{"modelId", id(ctx.in, "gadget_id")}, {"position", grid_point(ctx.in.at("pos"))},
              {"layerId", id(ctx.in, "map_layer_id")}, {"iconId", id(detail.at("beacon"), "icon_id")},
              {"direction", rotation.at(1)}};
    if (ctx.in.contains("replace_guid_list")) {
        const auto& ids = batch(ctx.in, "replace_guid_list");
        if (ids.size() != 1) throw Error("INVALID_BATCH");
        args["replaceId"] = local_id(ctx.uid, ids.front());
    }
    const auto& state = ctx.change("sculpture.build", args);
    const auto& data = state.at("sculpture");
    for (const auto& work : data.at("works")) {
        if (work.at("entityId") != data.at("lastEntityId")) continue;
        const auto& pos = work.at("position");
        const Json info{{"guid", guid(ctx.uid, positive(work.at("entityId")))}, {"entity_id", work.at("entityId")},
                        {"gadget_id", work.at("modelId")}, {"scene_id", work.at("sceneId")}, {"area_id", work.at("siteId")},
                        {"map_layer_id", work.at("layerId")}, {"create_time", work.at("createdAt")}, {"creator_uid", ctx.uid},
                        {"creator_nickname", state.at("profile").at("nickname")},
                        {"pos", {{"x", pos.at(0)}, {"y", pos.at(1)}, {"z", pos.at(2)}}},
                        {"detail", {{"build_detail", {{"beacon", {{"icon_id", work.at("iconId")}}}}}}}};
        return {{"ice_creature_gadget_info", info}, {"limit_type", area}};
    }
    throw Error("UNKNOWN_SCULPTURE");
}
} // namespace

Json sculpture_packet(Context& ctx) {
    if (ctx.request == "IceCreatureSetTypeGadgetReq") return choose(ctx);
    if (ctx.request == "IceCreatureBuildReq") return build(ctx);
    if (ctx.request == "IceCreatureGadgetRemoveReq") {
        fields(ctx.in, {"scene_id", "entity_id_list"});
        const auto& ids = batch(ctx.in, "entity_id_list");
        if (ids.size() != 1) throw Error("INVALID_BATCH");
        const auto handle = positive(ids.front());
        ctx.change("sculpture.remove", {{"sceneId", id(ctx.in, "scene_id")}, {"entityId", handle}});
        return {{"entity_id", handle}};
    }
    if (ctx.request != "IceCreatureLikeReq") throw Error("UNSUPPORTED_PACKET");
    fields(ctx.in, {"guid"});
    const auto handle = local_id(ctx.uid, ctx.in.at("guid"));
    ctx.change("sculpture.like", {{"entityId", handle}});
    return {{"guid", guid(ctx.uid, handle)}, {"like_num", 1}};
}
} // namespace io::xiaohua::protocol::handlers
