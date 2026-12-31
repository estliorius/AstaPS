#include "journal.hpp"
#include <io/xiaohua/domain/journal.hpp>
#include <io/xiaohua/domain/rule_data.hpp>

namespace io::xiaohua::protocol::handlers {
Json journal_packet(Context& ctx) {
    using domain::rule_data::fields;
    if (ctx.request == "GetMapMarkTipsReq") {
        fields(ctx.in, {});
        const auto points = domain::journal::marks(ctx.read(), ctx.players.catalog(), ctx.now());
        if (points.empty()) return Json::object();
        const Json mark{{"tips_type", "MapMarkTipsType_MARK_TIPS_DUNGEON_ELEMENT_TRIAL"},
                        {"point_id_list", points}};
        return {{"mark_tips_list", Json::array({mark})}};
    }
    if (ctx.request == "GetPushTipsRewardReq") {
        fields(ctx.in, {}, {"push_tips_id_list"});
        ctx.change("journal.claim", {{"tutorialIds", batch(ctx.in, "push_tips_id_list")}});
    } else if (ctx.request == "SetCodexPushtipsReadReq") {
        fields(ctx.in, {"type_id", "codex_id"});
        ctx.change("journal.read", {{"typeId", id(ctx.in, "type_id")}, {"codexId", id(ctx.in, "codex_id")}});
    } else if (ctx.request == "SetOpenStateReq") {
        fields(ctx.in, {"key"}, {"value"});
        // A missing proto3 scalar denotes zero, including the off setting.
        ctx.change("journal.set", {{"key", id(ctx.in, "key")}, {"value", ctx.in.value("value", Json(0))}});
    } else throw Error("UNKNOWN_REQUEST");
    return ctx.in;
}
} // namespace io::xiaohua::protocol::handlers
