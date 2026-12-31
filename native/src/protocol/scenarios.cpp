#include "scenarios.hpp"
#include <io/xiaohua/domain/rule_data.hpp>
#include <io/xiaohua/domain/stories.hpp>

namespace io::xiaohua::protocol::handlers {
namespace {
using domain::rule_data::fields;

const Json& actor(Context& ctx, int entity_id) {
    const auto& scene = section(ctx.read(), "scene");
    if (!scene.contains("sceneId")) throw Error("NO_ACTIVE_SCENE");
    const auto& map = section(ctx.players.catalog().at("scenes"), std::to_string(positive(scene.at("sceneId"))));
    const auto& definition = section(section(map, "entities"), std::to_string(entity_id));
    if (!definition.contains("storyRole")) throw Error("ACTOR_MISMATCH");
    return definition;
}

void require_scene(Context& ctx, const Json& request) {
    if (section(ctx.read(), "scene").value("sceneId", 0) != id(request, "scene_id")) throw Error("WRONG_SCENE");
}

Json args(int entity_id, const Json& definition) {
    Json values = definition.at("storyRole");
    values["entityId"] = entity_id;
    return values;
}

Json create(Context& ctx) {
    const auto& in = ctx.in;
    fields(in, {"parent_quest_id", "quest_id", "entity"});
    const auto& entity = in.at("entity");
    const bool npc = entity.contains("npc_id");
    const char* key = npc ? "npc_id" : "gadget_id";
    // Never accept a position, reward-bearing chest, item, arbitrary actor,
    // rewind, or ownership assignment from a client.
    fields(entity, {"scene_id", key});
    require_scene(ctx, entity);
    const auto target = id(entity, key);
    const auto& spec = actor(ctx, target);
    if ((spec.at("kind") == "npc") != npc) throw Error("ACTOR_MISMATCH");
    const auto& pos = spec.at("position");
    auto reply = in;
    reply["entity_id"] = target;
    reply["entity"]["pos"] = {{"x", pos[0]}, {"y", pos[1]}, {"z", pos[2]}};
    ctx.change("scene.spawn", {{"entityId", target}, {"storyId", id(in, "parent_quest_id")},
                               {"stageId", id(in, "quest_id")}});
    return reply;
}

Json destroy(Context& ctx) {
    const auto& in = ctx.in;
    const bool npc = ctx.request == "QuestDestroyNpcReq";
    if (npc) fields(in, {"parent_quest_id", "npc_id"});
    else {
        fields(in, {"scene_id", "entity_id", "quest_id"});
        require_scene(ctx, in);
    }
    const auto target = id(in, npc ? "npc_id" : "entity_id");
    const auto& spec = actor(ctx, target);
    const auto command = args(target, spec);
    if (npc) {
        if (spec.at("kind") != "npc" || command.at("storyId") != id(in, "parent_quest_id"))
            throw Error("ACTOR_MISMATCH");
    } else if (command.at("stageId") != id(in, "quest_id")) throw Error("ACTOR_MISMATCH");
    ctx.change("scene.despawn", command);
    return in;
}

Json finish(Context& ctx) {
    fields(ctx.in, {"cutscene_id"});
    const auto wanted = id(ctx.in, "cutscene_id");
    Json command = Json::object();
    for (const auto& [key, record] : section(ctx.read(), "stories").items()) {
        if (record.contains("completedAt")) continue;
        const auto& stage = domain::stories::current_stage(record);
        if (stage.at("type") != "interlude" || stage.at("cutsceneId") != wanted) continue;
        // New definitions may reuse a removed ID while another saved story
        // still has its old script. Never advance two stories for one receipt.
        if (!command.empty()) throw Error("AMBIGUOUS_INTERLUDE");
        command = {{"storyId", identifier(key)}, {"stageId", record.at("stageId")}};
    }
    if (command.empty()) throw Error("NOT_AN_INTERLUDE");
    ctx.change("story.continue", command);
    return ctx.in;
}

Json trigger(Context& ctx) {
    const auto& in = ctx.in;
    const bool gadget = ctx.request == "ExecuteGadgetLuaReq";
    if (gadget) fields(in, {"source_entity_id"}, {"param1"});
    else {
        fields(in, {"source_entity_id", "target_entity_id", "event_type"}, {"param_list"});
        ctx.self("source_entity_id");
    }
    const auto target = id(in, gadget ? "source_entity_id" : "target_entity_id");
    const auto& spec = actor(ctx, target);
    if (gadget && spec.at("kind") != "switch") throw Error("INVALID_ENTITY_KIND");
    Json params{{"entityId", target}};
    // This opcode selects an existing, bounded data script. The server does
    // not evaluate, load or relay any Lua supplied in a packet.
    if (gadget) {
        if (in.contains("param1")) params["optionId"] = id(in, "param1");
    } else if (id(in, "event_type") == 1) {
        if (in.contains("param_list")) throw Error("INVALID_FIELDS");
    } else if (id(in, "event_type") == 2 && in.contains("param_list") && in.at("param_list").size() == 1) {
        params["optionId"] = positive(in.at("param_list").front());
    } else throw Error("INVALID_SCENE_EVENT");
    ctx.change(params.contains("optionId") ? "scene.choose" : "scene.interact", params);
    return gadget ? Json::object() : in;
}
} // namespace

Json scenario_packet(Context& ctx) {
    if (ctx.request == "QuestCreateEntityReq") return create(ctx);
    if (ctx.request == "QuestDestroyEntityReq" || ctx.request == "QuestDestroyNpcReq") return destroy(ctx);
    if (ctx.request == "CutSceneFinishNotify") return finish(ctx);
    if (ctx.request == "ClientScriptEventNotify" || ctx.request == "ExecuteGadgetLuaReq") return trigger(ctx);
    throw Error("UNSUPPORTED_PACKET");
}
} // namespace io::xiaohua::protocol::handlers
