#include "story.hpp"
#include <io/xiaohua/domain/stories.hpp>

#include <set>

namespace io::xiaohua::protocol::handlers {
namespace {
using domain::rule_data::fields;
namespace stories = domain::stories;

const Json& active(Context& ctx, std::int32_t story) {
    const auto& records = section(ctx.read(), "stories");
    const auto it = records.find(std::to_string(story));
    if (it == records.end()) throw Error("STORY_NOT_STARTED");
    if (it->contains("completedAt")) throw Error("STALE_STORY_STAGE");
    return *it;
}

Json lines(Context& ctx) {
    fields(ctx.in, {});
    const auto& state = ctx.read();
    const auto& records = section(state, "stories");
    auto reply = Json::object();
    const auto& scripts = ctx.players.catalog().at("stories");
    std::set<std::int32_t> ordered;
    for (const auto& [key, unused] : scripts.items()) ordered.insert(identifier(key));
    for (auto id : ordered) {
        const auto key = std::to_string(id);
        const auto& script = scripts.at(key);
        if (records.contains(key)) continue;
        const auto missing = stories::missing_prerequisites(state, script);
        if (missing.empty()) continue;
        // The lock has one reason. The resource query exposes the full list.
        reply["locked_personal_line_list"].push_back({
            {"personal_line_id", identifier(key)}, {"lock_reason", "LockReason_QUEST"},
            {"quest_param", {{"quest_id", missing.front()}}}
        });
    }
    return reply;
}

Json lacking(Context& ctx) {
    fields(ctx.in, {"quest_id"});
    const auto story = id(ctx.in, "quest_id");
    const auto key = std::to_string(story);
    const auto& state = ctx.read();
    const auto& records = section(state, "stories");
    const auto& catalog = ctx.players.catalog();
    auto info = Json::object();
    if (!records.contains(key)) {
        const auto& scripts = catalog.at("stories");
        if (!scripts.contains(key)) throw Error("UNKNOWN_STORY");
        info["_focused_parent_quest_id_list"] = stories::missing_prerequisites(state, scripts.at(key));
    } else if (!records.at(key).contains("completedAt")) {
        const auto& stage = stories::current_stage(records.at(key));
        if (stage.contains("regionId") && !stories::in_region(state, catalog, positive(stage.at("regionId"))))
            info["lacked_place_list"].push_back(stage.at("regionId"));
    }
    return {{"quest_id", story}, {"_lacking_resource_info", std::move(info)}};
}

Json anecdotes(Context& ctx) {
    fields(ctx.in, {});
    const auto& state = ctx.read();
    const auto& records = section(state, "stories");
    const auto& scripts = ctx.players.catalog().at("stories");
    // A retired script remains visible until its saved branch and reward are settled.
    std::set<std::int32_t> ids;
    for (const auto* table : {&scripts, &records})
        for (const auto& [key, unused] : table->items()) ids.insert(identifier(key));
    auto reply = Json::object();
    auto completed = Json::array();
    for (const auto story : ids) {
        const auto key = std::to_string(story);
        const auto& record = section(records, key);
        const bool finished = record.contains("completedAt");
        int status;
        if (finished) {
            status = record.contains("claimedAt") ? 4 : 3;
            completed.push_back(story);
        } else if (!record.empty()) {
            status = 2;
        } else {
            status = stories::missing_prerequisites(state, scripts.at(key)).empty() ? 1 : 0;
        }
        reply["_anecdote_info_list"].push_back({{"id", story}, {"state", status}, {"finish_count", finished ? 1 : 0}});
    }
    reply["_anecdote_reward_info"] = {{"progress", completed.size()},
        {"is_finished", !ids.empty() && completed.size() == ids.size()}, {"_completed_anecdote_id_list", completed}};
    return reply;
}

Json choose(Context& ctx) {
    fields(ctx.in, {"parent_quest_id", "quest_id", "parent_quest_var_seq", "quest_var_op_list"});
    const auto story = id(ctx.in, "parent_quest_id");
    const auto stage = id(ctx.in, "quest_id");
    const auto seq = id(ctx.in, "parent_quest_var_seq");
    const auto& ops = batch(ctx.in, "quest_var_op_list");
    if (ops.size() != 1) throw Error("INVALID_STORY_OPERATION");
    const auto& op = ops.front();
    fields(op, {"index", "value"}, {"is_add"});
    if (op.value("is_add", false) || id(op, "index") != stage) throw Error("INVALID_STORY_OPERATION");
    const auto& record = active(ctx, story);
    if (record.at("choices").size() + 1 != static_cast<std::size_t>(seq)) throw Error("STALE_STORY_SEQUENCE");
    ctx.change("story.choose", {{"storyId", story}, {"stageId", stage}, {"choiceId", id(op, "value")}});
    return {{"parent_quest_id", story}, {"quest_id", stage}, {"parent_quest_var_seq", seq}};
}

Json give(Context& ctx) {
    fields(ctx.in, {"giving_id"}, {"item_param_list", "item_guid_count_map"});
    const auto story = id(ctx.in, "giving_id");
    auto items = Json::object();
    if (ctx.in.contains("item_param_list")) {
        const auto& list = ctx.in.at("item_param_list");
        if (!list.is_array() || list.empty() || list.size() > 128) throw Error("INVALID_ITEMS");
        for (const auto& item : list) {
            fields(item, {"item_id", "count"});
            const auto key = std::to_string(id(item, "item_id"));
            if (items.contains(key)) throw Error("DUPLICATE_ID");
            items[key] = id(item, "count");
        }
    }
    if (ctx.in.contains("item_guid_count_map")) {
        // The local inventory snapshot uses the decimal item ID as its stack GUID.
        const auto& stacks = ctx.in.at("item_guid_count_map");
        if (!items.empty() && items != stacks) throw Error("STORY_COST_MISMATCH");
        items = stacks;
    }
    if (items.empty()) throw Error("INVALID_ITEMS");
    const auto stage = positive(active(ctx, story).at("stageId"));
    ctx.change("story.deliver", {{"storyId", story}, {"stageId", stage}, {"items", std::move(items)}});
    return {{"giving_id", story}};
}
} // namespace

Json story_packet(Context& ctx) {
    if (ctx.request == "PersonalLineAllDataReq") return lines(ctx);
    if (ctx.request == "GetQuestLackingResourceReq") return lacking(ctx);
    if (ctx.request == "_AnecdoteGetDataReq") return anecdotes(ctx);
    if (ctx.request == "QuestUpdateQuestVarReq") return choose(ctx);
    if (ctx.request == "ItemGivingReq") return give(ctx);
    if (ctx.request == "UnlockPersonalLineReq") {
        fields(ctx.in, {"personal_line_id"});
        const auto story = id(ctx.in, "personal_line_id");
        if (section(ctx.read(), "stories").contains(std::to_string(story))) throw Error("STORY_ALREADY_STARTED");
        ctx.change("story.start", {{"storyId", story}});
        return ctx.in;
    }
    if (ctx.request == "_AnecdoteFinishReq") {
        fields(ctx.in, {"_anecdote_id"});
        // Completion is a consequence of trusted objectives. Only take a pending reward.
        ctx.change("story.claim", {{"storyId", id(ctx.in, "_anecdote_id")}});
        return ctx.in;
    }
    throw Error("UNKNOWN_REQUEST");
}
} // namespace io::xiaohua::protocol::handlers
