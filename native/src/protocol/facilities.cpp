#include "facilities.hpp"
#include "vector.hpp"
#include <io/xiaohua/domain/facilities.hpp>
#include <io/xiaohua/domain/economy.hpp>

namespace io::xiaohua::protocol::handlers {
namespace {
using domain::rule_data::fields;

Json coordinates(const Json& point) {
    return {{"x", point.at(0)}, {"y", point.at(1)}, {"z", point.at(2)}};
}

void position(const Json& input, const char* field, const Json& expected) {
    if (input.contains(field) && grid_point(input.at(field)) != expected) throw Error("INVALID_POSITION");
}

Json seat(Context& ctx) {
    const bool reserve = ctx.request == "EvtAvatarLockChairReq";
    const bool stand = ctx.request == "EvtAvatarStandUpNotify";
    if (reserve) fields(ctx.in, {"chair_id"}, {"position", "direction"});
    else if (stand) fields(ctx.in, {"chair_id", "entity_id"}, {"direction"});
    else fields(ctx.in, {"chair_id", "entity_id"}, {"position", "direction"});
    if (!reserve && id(ctx.in, "entity_id") != ctx.uid) throw Error("UID_MISMATCH");
    const auto key = ctx.in.at("chair_id").get<std::string>();
    const Json args{{"chairId", identifier(key)}};
    Json chair;
    if (stand) {
        chair = section(section(ctx.read(), "facilities"), "chair");
        ctx.change("facilities.stand", args);
    } else {
        chair = ctx.change(reserve ? "facilities.reserve" : "facilities.sit", args).at("facilities").at("chair");
    }
    position(ctx.in, "position", chair.at("position"));
    if (ctx.in.contains("direction") && ctx.in.at("direction") != chair.at("direction")) throw Error("INVALID_DIRECTION");
    Json result{{"chair_id", key}, {"entity_id", ctx.uid}, {"direction", chair.at("direction")}};
    if (!stand) result["position"] = coordinates(chair.at("position"));
    return result;
}

Json harvest(Context& ctx) {
    fields(ctx.in, {"tree_type", "tree_pos"}, {"drop_pos"});
    const auto tree = id(ctx.in, "tree_type");
    const auto& trees = section(section(ctx.players.catalog(), "facilities"), "trees");
    const auto key = std::to_string(tree);
    if (!trees.contains(key)) throw Error("UNKNOWN_FACILITY");
    const auto& point = trees.at(key).at("position");
    position(ctx.in, "tree_pos", point);
    position(ctx.in, "drop_pos", point);
    ctx.change("facilities.harvest", {{"treeId", tree}});
    const auto target = coordinates(point);
    return {{"tree_type", tree}, {"tree_pos", target}, {"drop_pos", target}};
}

Json wood_info(Context& ctx) {
    fields(ctx.in, {});
    const auto& state = ctx.read();
    const auto& offers = section(section(ctx.players.catalog(), "facilities"), "wood");
    auto list = Json::array();
    const auto now = ctx.now();
    const auto next = (domain::economy::period(now, "daily") + 1) * 86400 - 14400;
    if (next > UINT32_MAX) throw Error("INVALID_TIME");
    for (const auto& [key, offer] : offers.items()) {
        const auto used = domain::facilities::wood_used(state, key, now);
        list.push_back({{"MHGBBALLLOG", identifier(key)}, {"FJEFLFODENL", used},
                        {"exchange_limit", offer.at("dailyLimit")}, {"next_refresh_time", next}});
    }
    return {{"wood_info_list", std::move(list)}};
}

Json create(Context& ctx) {
    fields(ctx.in, {"vehicle_id", "scene_point_id"}, {"pos", "rot"});
    const Json args{{"vehicleId", id(ctx.in, "vehicle_id")}, {"stationId", id(ctx.in, "scene_point_id")}};
    const auto& car = ctx.change("facilities.create", args).at("facilities").at("vehicle");
    position(ctx.in, "pos", car.at("position"));
    position(ctx.in, "rot", Json::array({0, 0, 0}));
    return {{"vehicle_id", car.at("vehicleId")}, {"entity_id", car.at("entityId")}};
}

Json interact(Context& ctx) {
    fields(ctx.in, {"interact_type", "entity_id"}, {"pos", "_is_need_destroy"});
    const auto& type = ctx.in.at("interact_type");
    const bool board = type == "VehicleInteractType_VEHICLE_INTERACT_IN";
    const bool destroy = ctx.in.value("_is_need_destroy", false);
    if ((!board && type != "VehicleInteractType_VEHICLE_INTERACT_OUT") ||
        (board && destroy) || ctx.in.value("pos", Json(1)) != 1) throw Error("INVALID_VEHICLE_ACTION");
    const auto entity = id(ctx.in, "entity_id");
    const Json args{{"entityId", entity}};
    auto car = section(section(ctx.read(), "facilities"), "vehicle");
    if (car.value("entityId", 0) != entity) throw Error("UNKNOWN_VEHICLE");
    if (!board && car.at("aboard") != true) throw Error("NOT_ABOARD");
    if (board) car = ctx.change("facilities.board", args).at("facilities").at("vehicle");
    else ctx.change(destroy ? "facilities.dismiss" : "facilities.leave", args);
    Json member{{"uid", ctx.uid}, {"avatar_guid", std::to_string(positive(car.at("avatarId")))}, {"pos", 1}};
    return {{"interact_type", type}, {"entity_id", entity}, {"_vehicle_type", car.at("vehicleId")},
            {"_vehicle_pos", coordinates(car.at("position"))}, {"member", std::move(member)}};
}
} // namespace

Json facilities_packet(Context& ctx) {
    if (ctx.request == "EvtAvatarLockChairReq" || ctx.request == "EvtAvatarSitDownNotify" ||
        ctx.request == "EvtAvatarStandUpNotify") return seat(ctx);
    if (ctx.request == "HitTreeNotify") return harvest(ctx);
    if (ctx.request == "GetHomeExchangeWoodInfoReq") return wood_info(ctx);
    if (ctx.request == "CreateVehicleReq") return create(ctx);
    if (ctx.request == "VehicleInteractReq") return interact(ctx);
    throw Error("UNKNOWN_REQUEST");
}
} // namespace io::xiaohua::protocol::handlers
