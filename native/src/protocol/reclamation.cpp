#include "reclamation.hpp"
#include <io/xiaohua/domain/reclamation.hpp>
#include <io/xiaohua/domain/rule_data.hpp>

namespace io::xiaohua::protocol::handlers {
namespace {
using domain::rule_data::fields;

// The registry decodes uint64 as decimal strings. Only local instance IDs
// in the existing signed domain range are valid.
Json instances(const Json& input, string_view name) {
    auto ids = Json::array();
    for (const auto& value : batch(input, name)) ids.push_back(identifier(value.get_ref<const std::string&>()));
    return ids;
}

Json offering(Context& ctx) {
    fields(ctx.in, {"schedule_id"}, {"item_list", "reliquary_guid_list"});
    Json args{{"scheduleId", id(ctx.in, "schedule_id")}};
    if (ctx.in.contains("reliquary_guid_list")) args["ids"] = instances(ctx.in, "reliquary_guid_list");
    if (ctx.in.contains("item_list")) {
        auto items = Json::object();
        for (const auto& row : batch(ctx.in, "item_list")) {
            fields(row, {"item_id", "count"});
            const auto item = std::to_string(id(row, "item_id"));
            if (items.contains(item)) throw Error("DUPLICATE_ID");
            items[item] = id(row, "count");
        }
        args["items"] = std::move(items);
    }
    ctx.change("reclamation.offer", args);
    return ctx.in;
}

Json recommend(Context& ctx) {
    fields(ctx.in, {"avatar_id"}, {"element_type"});
    if (ctx.in.value("element_type", Json(0)) != 0) throw Error("UNSUPPORTED_RECOMMENDATION_ELEMENT");
    const auto avatar = id(ctx.in, "avatar_id");
    Json result{{"avatar_id", avatar}};
    const auto slots = domain::reclamation::recommend(ctx.read(), ctx.players.catalog(), avatar);
    for (const auto& slot : slots) {
        Json row{{"equip_type", slot.at("slot")}};
        for (const auto& weight : slot.at("weights"))
            row["main_prop_data_list"].push_back({{"main_prop_id", weight.at("main")},
                                                  {"permillage", weight.at("permillage")}});
        result["reliquary_list"].push_back(std::move(row));
    }
    return result;
}
} // namespace

Json reclamation_packet(Context& ctx) {
    if (ctx.request == "GetReliquaryRecommendationReq") return recommend(ctx);
    if (ctx.request == "GetReliquaryOfferingReq") return offering(ctx);
    if (ctx.request == "GetReliquaryTransferReq") {
        fields(ctx.in, {"guid_list"});
        const auto& state = ctx.change("reclamation.transfer", {{"ids", instances(ctx.in, "guid_list")}});
        const auto& paid = state.at("reclamation").at("lastTransfer");
        return {{"old_exp", paid.at("oldExp")}, {"add_exp", paid.at("addExp")},
                {"remain_exp", paid.at("remainExp")}, {"transfer_item_list", item_list(paid.at("items"))}};
    }
    if (ctx.request == "GetReliquaryPurchaseReq") {
        fields(ctx.in, {"schedule_id", "config_id", "reliquary_type", "main_prop_type", "append_prop_type_list"});
        const auto schedule = id(ctx.in, "schedule_id"), config = id(ctx.in, "config_id");
        ctx.change("reclamation.purchase", {{"scheduleId", schedule}, {"configId", config},
                    {"slot", id(ctx.in, "reliquary_type")}, {"main", id(ctx.in, "main_prop_type")},
                    {"append", ctx.in.at("append_prop_type_list")}});
        return {{"schedule_id", schedule}, {"config_id", config}};
    }
    if (ctx.request == "GetReliquaryDustReq") {
        fields(ctx.in, {"guid", "append_prop_type_list"});
        ctx.change("reclamation.dust", {{"id", identifier(ctx.in.at("guid").get_ref<const std::string&>())},
                                      {"append", ctx.in.at("append_prop_type_list")}});
        return {{"guid", ctx.in.at("guid")}};
    }
    if (ctx.request == "GetReliquaryDustSelectReq") {
        fields(ctx.in, {"guid"}, {"is_use_new"});
        ctx.change("reclamation.select", {{"id", identifier(ctx.in.at("guid").get_ref<const std::string&>())},
                                         {"useNew", ctx.in.value("is_use_new", false)}});
        return Json::object();
    }
    throw Error("UNKNOWN_REQUEST");
}
} // namespace io::xiaohua::protocol::handlers
