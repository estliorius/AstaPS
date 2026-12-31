#include "exchange.hpp"
#include <io/xiaohua/domain/exchange.hpp>

namespace io::xiaohua::protocol::handlers {
Json exchange_packet(Context& ctx) {
    using domain::rule_data::fields;
    if (ctx.request == "BuyResinReq") {
        fields(ctx.in, {});
        const auto& state = ctx.change("exchange.refill", Json::object());
        return {{"cur_value", state.at("exchange").at("energy")}};
    }
    const auto& catalog = ctx.players.catalog();
    if (ctx.request == "GetShopmallDataReq") {
        // Local filters: all open stalls, or one explicitly selected stall.
        fields(ctx.in, {}, {"request_type", "param"});
        const auto mode = domain::number(ctx.in.value("request_type", Json(0)), 0, 1);
        const auto shop = mode ? id(ctx.in, "param") : 0;
        if (!mode && ctx.in.value("param", Json(0)) != 0) throw Error("INVALID_FIELDS");
        const auto open = domain::exchange::sheets(ctx.read(), catalog, ctx.now(), shop);
        auto list = Json::array();
        for (const auto& [key, pages] : open.items()) list.push_back(identifier(key));
        return {{"param", shop}, {"shop_type_list", list}};
    }
    if (ctx.request == "GetActivityShopSheetInfoReq") {
        fields(ctx.in, {"shop_type"});
        const auto shop = id(ctx.in, "shop_type");
        const auto open = domain::exchange::sheets(ctx.read(), catalog, ctx.now(), shop);
        auto list = Json::array();
        for (const auto& [key, sheet] : section(open, std::to_string(shop)).items()) {
            list.push_back({{"sheet_id", identifier(key)}, {"begin_time", sheet.at("startsAt")},
                            {"end_time", sheet.at("endsAt")}});
        }
        return {{"shop_type", shop}, {"sheet_info_list", list}};
    }
    if (ctx.request != "ReunionBriefInfoReq") throw Error("UNSUPPORTED_PACKET");
    fields(ctx.in, {});
    const auto task = domain::exchange::mission(ctx.read(), catalog, ctx.now());
    if (task.empty()) return {{"is_activate", false}};
    return {{"is_activate", true}, {"reunion_brief_info",
            {{"mission_id", task.at("missionId")}, {"start_time", task.at("startAt")},
             {"finish_time", task.at("endsAt")}, {"version", std::to_string(positive(task.at("version")))}}}};
}
} // namespace io::xiaohua::protocol::handlers
