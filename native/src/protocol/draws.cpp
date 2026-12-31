#include "draws.hpp"
#include <io/xiaohua/domain/draws.hpp>
#include <io/xiaohua/domain/rule_data.hpp>

#include <algorithm>

namespace io::xiaohua::protocol::handlers {
namespace {
using domain::rule_data::fields;

Json info(Context& ctx) {
    fields(ctx.in, {});
    const auto& catalog = ctx.players.catalog();
    const auto view = domain::draws::snapshot(ctx.read(), catalog, ctx.now());
    auto pages = Json::array();
    for (const auto& [id, stats] : view.at("available").items()) {
        const auto& spec = catalog.at("draws").at("schedules").at(id);
        auto choices = Json::array();
        for (const auto& [key, card] : spec.at("cards").items()) choices.push_back(identifier(key));
        pages.push_back({{"schedule_id", identifier(id)}, {"gacha_type", spec.at("type")},
                         {"title_textmap", spec.at("name")}, {"begin_time", spec.at("startsAt")},
                         {"end_time", spec.at("endsAt")}, {"gacha_times_limit", spec.at("dailyLimit")},
                         {"cur_schedule_daily_gacha_times", stats.at("today")}, {"left_gacha_times", stats.at("left")},
                         {"is_wish_item_enabled", true}, {"is_new_wish", !stats.at("opened").get<bool>()},
                         {"wish_item_id_list", choices}, {"wish_item_id", stats.at("wishId")},
                         {"wish_max_progress", spec.at("guarantee")}, {"wish_progress", stats.at("progress")}});
    }
    return {{"gacha_info_list", pages}, {"daily_gacha_times", view.at("daily")}, {"gacha_random", view.at("sequence")}};
}

Json prize(const Json& entry) {
    Json result{{"gacha_item", {{"item_id", entry.at("itemId")}, {"count", 1}}},
                {"is_gacha_item_new", entry.at("isNew")}};
    const auto materials = item_list(entry.at("items"));
    if (entry.at("isNew").get<bool>()) {
        result["token_item_list"] = materials;
    } else {
        auto transfers = Json::array();
        const auto& fresh = entry.at("newMaterials");
        for (const auto& material : materials) {
            const auto unseen = std::find(fresh.begin(), fresh.end(), material.at("item_id")) != fresh.end();
            transfers.push_back({{"item", material}, {"is_transfer_item_new", unseen}});
        }
        result["transfer_items"] = transfers;
    }
    return result;
}
} // namespace

Json draws_packet(Context& ctx) {
    if (ctx.request == "GetGachaInfoReq") return info(ctx);
    const bool open = ctx.request == "GachaOpenWishNotify", wish = ctx.request == "GachaWishReq";
    if (open) fields(ctx.in, {"gacha_type", "gacha_schedule_id"});
    else if (wish) fields(ctx.in, {"gacha_type", "gacha_schedule_id"}, {"item_id"});
    else if (ctx.request == "DoGachaReq")
        fields(ctx.in, {"gacha_type", "gacha_schedule_id", "gacha_times", "gacha_random"});
    else throw Error("UNSUPPORTED_PACKET");
    const auto schedule = id(ctx.in, "gacha_schedule_id");
    const auto key = std::to_string(schedule);
    const auto type = id(ctx.in, "gacha_type");
    Json args{{"type", type}, {"scheduleId", schedule}};
    if (open) {
        ctx.change("draws.open", args);
        return ctx.in;
    }
    if (wish) args["itemId"] = domain::number(ctx.in.value("item_id", Json(0)));
    else {
        args["count"] = id(ctx.in, "gacha_times");
        args["sequence"] = id(ctx.in, "gacha_random");
    }
    const auto& state = ctx.change(wish ? "draws.wish" : "draws.pull", args);
    const auto& catalog = ctx.players.catalog();
    const auto view = domain::draws::snapshot(state, catalog, ctx.now());
    const auto& stats = view.at("available").at(key);
    const auto& spec = catalog.at("draws").at("schedules").at(key);
    Json reply{{"gacha_type", type}, {"gacha_schedule_id", schedule}, {"wish_item_id", stats.at("wishId")},
               {"wish_progress", stats.at("progress")}, {"wish_max_progress", spec.at("guarantee")}};
    if (!wish) {
        auto results = Json::array();
        for (const auto& entry : state.at("draws").at("history"))
            if (entry.at("sequence") == args.at("sequence")) results.push_back(prize(entry));
        reply["gacha_item_list"] = std::move(results);
        reply["gacha_times"] = args.at("count");
        reply["gacha_times_limit"] = spec.at("dailyLimit");
        reply["left_gacha_times"] = stats.at("left");
        reply["cur_schedule_daily_gacha_times"] = stats.at("today");
        reply["daily_gacha_times"] = view.at("daily");
        reply["new_gacha_random"] = view.at("sequence");
    }
    return reply;
}
} // namespace io::xiaohua::protocol::handlers
