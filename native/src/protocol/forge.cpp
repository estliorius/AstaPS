#include "handlers.hpp"
#include <io/xiaohua/domain/production.hpp>
#include <io/xiaohua/domain/compounds.hpp>
#include <algorithm>

namespace io::xiaohua::protocol::handlers {

namespace {
Json compound_order(const Json& order) {
    if (order.at("outputTime") > UINT32_MAX) throw Error("TIMESTAMP_OUT_OF_RANGE");
    return {{"compound_id", order.at("id")}, {"output_count", order.at("outputCount")},
            {"wait_count", order.at("waitCount")}, {"output_time", order.at("outputTime")}};
}
} // namespace

Json get_compounds(Context& ctx) {
    const auto& state = ctx.read();
    const auto& table = section(ctx.players.catalog().at("production"), "compounds");
    Json output = Json::object();
    for (const auto& [key, recipe] : table.items()) {
        if (domain::compounds::eligible(state, recipe)) output["unlock_compound_list"].push_back(identifier(key));
    }
    for (const auto& order : domain::compounds::orders(state, ctx.now()))
        output["compound_que_data_list"].push_back(compound_order(order));
    return output;
}

Json start_compound(Context& ctx) {
    const auto recipe = id(ctx.in, "compound_id");
    const auto& state = ctx.change("compound.start", {{"id", recipe}, {"count", id(ctx.in, "count")}});
    for (const auto& order : domain::compounds::orders(state, ctx.now())) {
        if (order.at("id") == recipe) return {{"compound_que_data", compound_order(order)}};
    }
    throw Error("INVALID_COMPOUND_QUEUE");
}

Json take_compound(Context& ctx) {
    Json args = Json::object();
    if (ctx.in.contains("compound_id")) args["id"] = id(ctx.in, "compound_id");
    if (ctx.in.contains("compound_group_id")) args["groupId"] = id(ctx.in, "compound_group_id");
    if (ctx.in.value("_is_claim_all", false)) args["all"] = true;
    const auto items = domain::compounds::rewards(ctx.read(), args, ctx.now());
    ctx.change("compound.claim", args);
    return {{"item_list", item_list(items)}};
}

Json start_forge(Context& ctx) {
    Json args{{"id", id(ctx.in, "forge_id")}, {"count", id(ctx.in, "forge_count")}};
    if (ctx.in.contains("avatar_id")) args["avatarId"] = id(ctx.in, "avatar_id");
    ctx.change("forge.start", args);
    return Json::object();
}

Json forge_queue(Context& ctx) {
    const auto& state = ctx.read();
    const auto& levels = ctx.players.catalog().at("production").at("queueLevels");
    const auto level = positive(state.at("profile").at("level"));
    const auto available = std::count_if(levels.begin(), levels.end(), [&](const auto& minimum) {
        return level >= positive(minimum);
    });
    Json reply{{"max_queue_num", available}};
    for (const auto& order : domain::production::orders(state, ctx.now())) {
        const auto job = id(order, "jobId");
        const auto start = domain::number(order.at("startedAt"), 0, UINT32_MAX);
        const auto seconds = domain::number(order.at("seconds"), 1);
        const auto count = id(order, "count");
        const auto ready = domain::number(order.at("ready"), 0, count);
        const auto end = start + count * seconds;
        if (end > UINT32_MAX) throw Error("TIMESTAMP_OUT_OF_RANGE");
        Json record{{"queue_id", job}, {"forge_id", order.at("id")},
                    {"finish_count", ready}, {"unfinish_count", count - ready},
                    {"total_finish_timestamp", end},
                    {"next_finish_timestamp", std::min(end, start + (ready + 1) * seconds)}};
        if (order.contains("avatarId")) record["avatar_id"] = order.at("avatarId");
        reply["forge_queue_map"][std::to_string(job)] = std::move(record);
    }
    return reply;
}

Json settle_forge(Context& ctx) {
    constexpr auto receive = "ForgeQueueManipulateType_RECEIVE_OUTPUT";
    constexpr auto cancel = "ForgeQueueManipulateType_STOP_FORGE";
    const bool all = ctx.request == "_TakeAllForgeOutputReq";
    const auto action = ctx.in.value("manipulate_type", Json(receive));
    if (action != receive && action != cancel) throw Error("INVALID_FORGE_OPERATION");
    const auto job = all ? 0 : id(ctx.in, "forge_queue_id");
    const bool refund = action == cancel;
    Json reply = Json::object();
    if (!all) reply["manipulate_type"] = action;
    // Use the same frozen prices, pending counts and second as settlement.
    for (const auto& order : domain::production::orders(ctx.read(), ctx.now())) {
        if (job != 0 && order.at("jobId") != job) continue;
        const auto units = domain::number(order.at(refund ? "count" : "ready"));
        if (!units) continue;
        for (auto& item : item_list(order.at(refund ? "cost" : "items"), units))
            reply[refund ? "return_item_list" : "output_item_list"].push_back(std::move(item));
    }
    if (all) ctx.change("forge.claimAll", Json::object());
    else ctx.change(refund ? "forge.cancel" : "forge.claim", {{"jobId", job}});
    return reply;
}

} // namespace io::xiaohua::protocol::handlers
