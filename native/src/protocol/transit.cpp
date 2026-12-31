#include "transit.hpp"
#include <io/xiaohua/domain/rule_data.hpp>

namespace io::xiaohua::protocol::handlers {
Json transit_packet(Context& ctx) {
    using domain::rule_data::fields;
    if (ctx.request == "_EnterMapLayerReq") {
        fields(ctx.in, {"_map_layer_id"});
        ctx.change("transit.layer", {{"layerId", id(ctx.in, "_map_layer_id")}});
        return Json::object();
    }
    if (ctx.request == "SnezhnayaTrainCallReq") {
        fields(ctx.in, {"vine_man_run_platform"});
        const auto& platform = ctx.in.at("vine_man_run_platform");
        fields(platform, {"track_id"}, {"start_index"});
        Json args{{"trackId", id(platform, "track_id")}};
        if (platform.contains("start_index")) args["startIndex"] = platform.at("start_index");
        ctx.change("transit.call", args);
        return Json::object();
    }
    if (ctx.request != "SnezhnayaTrainSetDestReq") throw Error("UNKNOWN_REQUEST");
    fields(ctx.in, {"source_id", "dest_id"}, {"station_id_list", "curve_group_list"});
    Json args{{"sourceId", id(ctx.in, "source_id")}, {"destId", id(ctx.in, "dest_id")}};
    if (ctx.in.contains("station_id_list")) args["stations"] = batch(ctx.in, "station_id_list");
    if (ctx.in.contains("curve_group_list")) {
        for (const auto& group : batch(ctx.in, "curve_group_list")) {
            fields(group, {"curve_id_list"});
            const auto& leg = batch(group, "curve_id_list");
            if (leg.size() != 1) throw Error("INVALID_TRANSIT_PATH");
            args["curves"].push_back(leg.front());
        }
    }
    const auto& trip = ctx.change("transit.ride", args).at("transit").at("lastTrip");
    Json result{{"source_id", trip.at("sourceId")}, {"dest_id", trip.at("destId")},
                {"station_id_list", trip.at("stations")}};
    for (const auto& curve : trip.at("curves"))
        result["curve_group_list"].push_back({{"curve_id_list", Json::array({curve})}});
    return result;
}
} // namespace io::xiaohua::protocol::handlers
