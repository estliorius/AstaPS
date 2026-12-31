#include "bargains.hpp"
#include <io/xiaohua/domain/bargains.hpp>

namespace io::xiaohua::protocol::handlers {
namespace {
Json snapshot(const Json& quote) {
    // The wire schema also has a lowest_price field. The local market
    // publishes only the current asking price, never the seller's reserve.
    return {{"bargain_id", quote.at("bargainId")}, {"expected_price", quote.at("quote")},
            {"cur_mood", quote.at("mood")}};
}
} // namespace

Json bargains_packet(Context& ctx) {
    using domain::rule_data::fields;
    if (ctx.request == "GetAllActivatedBargainDataReq") {
        fields(ctx.in, {});
        auto list = Json::array();
        for (const auto& quote : domain::bargains::available(ctx.read(), ctx.players.catalog(), ctx.now()))
            list.push_back(snapshot(quote));
        return {{"snapshot_list", list}};
    }
    if (ctx.request == "GetBargainDataReq") {
        fields(ctx.in, {"bargain_id"});
        const auto key = id(ctx.in, "bargain_id");
        const auto quotes = domain::bargains::available(ctx.read(), ctx.players.catalog(), ctx.now(), key);
        return {{"bargain_id", key}, {"snapshot", snapshot(quotes.at(0))}};
    }
    if (ctx.request != "BargainOfferPriceReq") throw Error("UNSUPPORTED_PACKET");
    fields(ctx.in, {"bargain_id", "price"});
    const auto key = id(ctx.in, "bargain_id");
    const auto& state = ctx.change("bargains.offer", {{"bargainId", key}, {"price", id(ctx.in, "price")}});
    const auto& outcome = state.at("bargains").at("records").at(std::to_string(key));
    const bool complete = outcome.at("status") == "complete", retry = outcome.at("status") == "counter";
    const auto result = complete ? "BargainResultType_BARGAIN_COMPLETE_SUCC" :
                        retry ? "BargainResultType_BARGAIN_SINGLE_FAIL" : "BargainResultType_BARGAIN_COMPLETE_FAIL";
    return {{"bargain_result", result}, {"cur_mood", outcome.at("mood")},
            {"result_param", complete ? outcome.at("paid") : retry ? outcome.at("quote") :
                            Json(outcome.at("readyAt").get<std::int64_t>() - ctx.now())}};
}
} // namespace io::xiaohua::protocol::handlers
