#include "objectives.hpp"
#include <io/xiaohua/domain/rule_data.hpp>
#include <set>

namespace io::xiaohua::protocol::handlers {
namespace {
using domain::rule_data::fields;

Json content(const Json& row) {
    fields(row, {"content_type", "param", "add_progress"});
    return {{"type", id(row, "content_type")}, {"watcherId", id(row, "param")}, {"count", id(row, "add_progress")}};
}

Json report(const Context& ctx) {
    const auto& input = ctx.in;
    if (ctx.request == "WatcherEventTypeNotify") {
        fields(input, {"watcher_trigger_type", "param_list", "add_progress"});
        const auto& ids = batch(input, "param_list");
        if (ids.size() != 2) throw Error("INVALID_OBJECTIVE_PARAMETERS");
        return {{"type", id(input, "watcher_trigger_type")}, {"watcherId", positive(ids[0])},
                {"stage", positive(ids[1])}, {"count", id(input, "add_progress")}};
    }
    const bool staged = ctx.request == "WatcherEventStageNotify";
    if (staged) fields(input, {"watcher_id", "add_progress", "stage"});
    else fields(input, {"watcher_id", "add_progress"});
    Json item{{"watcherId", id(input, "watcher_id")}, {"count", id(input, "add_progress")}};
    if (staged) item["stage"] = id(input, "stage");
    return item;
}
} // namespace

Json objectives_packet(Context& ctx) {
    if (ctx.request == "AddQuestContentProgressReq") {
        ctx.change("objective.submit", content(ctx.in));
        return {{"content_type", ctx.in.at("content_type")}};
    }
    if (ctx.request == "_AddQuestContentProgressBatchReq") {
        fields(ctx.in, {"progress_info_list"});
        Json actions = Json::array();
        std::set<int> seen;
        for (const auto& item : batch(ctx.in, "progress_info_list")) {
            auto args = content(item);
            if (!seen.insert(positive(args.at("watcherId"))).second) throw Error("DUPLICATE_WATCHER");
            actions.push_back(std::move(args));
        }
        ctx.change("objective.submit", actions);
        return Json::object();
    }
    if (ctx.request == "CancelCoopTaskReq") {
        fields(ctx.in, {"chapter_id"});
        ctx.change("objective.cancel", {{"questId", id(ctx.in, "chapter_id")}});
        return {{"chapter_id", ctx.in.at("chapter_id")}};
    }
    if (ctx.request == "WatcherEventNotify" || ctx.request == "WatcherEventTypeNotify" ||
        ctx.request == "WatcherEventStageNotify") {
        ctx.change("objective.submit", report(ctx));
        return ctx.in;
    }
    throw Error("UNSUPPORTED_PACKET");
}
} // namespace io::xiaohua::protocol::handlers
