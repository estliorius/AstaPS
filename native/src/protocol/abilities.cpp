#include "abilities.hpp"
#include "vector.hpp"
#include <io/xiaohua/domain/rule_data.hpp>

namespace io::xiaohua::protocol::handlers {
namespace {
using domain::rule_data::fields;

void require_owner(const Context& ctx, const Json& entry) {
    if (id(entry, "entity_id") != ctx.uid) throw Error("UID_MISMATCH");
}

// The local protocol binds a list of server-defined skill IDs. Modifiers,
// overrides, hashes, binary payloads and forwarding flags are not commands.
void bind(Context& ctx, const Json& data, bool initial) {
    fields(data, {"entity_id", "invokes"});
    require_owner(ctx, data);
    Json ids = Json::array();
    for (const auto& entry : batch(data, "invokes")) {
        fields(entry, {"argument_type", "head"}, {"entity_id"});
        if (entry.contains("entity_id")) require_owner(ctx, entry);
        if (entry.at("argument_type") != "AbilityInvokeArgument_ABILITY_META_ADD_NEW_ABILITY")
            throw Error("UNSUPPORTED_INVOCATION");
        const auto& head = entry.at("head");
        fields(head, {"instanced_ability_id"});
        ids.push_back(id(head, "instanced_ability_id"));
    }
    ctx.change(initial ? "field.prepare" : "field.change", {{"abilities", ids}});
}

void cast(Context& ctx) {
    fields(ctx.in, {"invokes"});
    const auto& list = batch(ctx.in, "invokes");
    if (list.size() != 1) throw Error("INVALID_BATCH");
    const auto& entry = list.front();
    fields(entry, {"argument_type", "head", "event_id", "entity_id"});
    require_owner(ctx, entry);
    if (entry.at("argument_type") != "AbilityInvokeArgument_ABILITY_ACTION_TRIGGER_ABILITY")
        throw Error("UNSUPPORTED_INVOCATION");
    const auto& head = entry.at("head");
    fields(head, {"instanced_ability_id"}, {"target_id"});
    Json args{{"abilityId", id(head, "instanced_ability_id")}, {"sequence", id(entry, "event_id")}};
    if (head.contains("target_id")) args["target"] = id(head, "target_id");
    ctx.change("field.invoke", args);
}

void report(Context& ctx) {
    const bool hit = ctx.request == "EvtBulletHitNotify";
    const bool stop = ctx.request == "EvtBulletDeactiveNotify";
    const auto* point = hit ? "hit_point" : (stop ? "disappear_pos" : "cur_pos");
    if (hit) fields(ctx.in, {"entity_id", point, "hit_entity_id"}, {"single_bullet_id"});
    else fields(ctx.in, {"entity_id", point});
    const auto projectile = id(ctx.in, "entity_id");
    if (ctx.in.contains("single_bullet_id") && id(ctx.in, "single_bullet_id") != projectile)
        throw Error("PROJECTILE_MISMATCH");
    Json input{{"projectileId", projectile}, {"position", grid_point(ctx.in.at(point))},
               {"phase", hit ? "hit" : stop ? "stop" : "move"}};
    if (hit) input["entityId"] = id(ctx.in, "hit_entity_id");
    ctx.change("field.report", input);
}
} // namespace

Json abilities_packet(Context& ctx) {
    if (ctx.request == "ClientAbilityInitFinishNotify" || ctx.request == "ClientAbilityChangeNotify") {
        bind(ctx, ctx.in, ctx.request == "ClientAbilityInitFinishNotify");
    } else if (ctx.request == "ClientAbilitiesInitFinishCombineNotify") {
        fields(ctx.in, {"entity_invoke_list"});
        const auto& entries = batch(ctx.in, "entity_invoke_list");
        if (entries.size() != 1) throw Error("INVALID_BATCH");
        bind(ctx, entries.front(), true);
    } else if (ctx.request == "AbilityInvocationsNotify") {
        cast(ctx);
    } else if (ctx.request == "EvtBulletMoveNotify" || ctx.request == "EvtBulletHitNotify" ||
               ctx.request == "EvtBulletDeactiveNotify") {
        report(ctx);
    } else throw Error("UNSUPPORTED_PACKET");
    return ctx.in;
}
} // namespace io::xiaohua::protocol::handlers
