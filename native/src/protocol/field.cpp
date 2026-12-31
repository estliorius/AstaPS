#include "field.hpp"
#include "vector.hpp"
#include <io/xiaohua/domain/rule_data.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <openssl/evp.h>
#include <set>

namespace io::xiaohua::protocol::handlers {
namespace {
using domain::rule_data::fields;

void own(const Context& ctx, const Json& source, string_view key = "entity_id") {
    if (id(source, key) != ctx.uid) throw Error("UID_MISMATCH");
}

void move(Context& ctx, const Json& data, bool field_only) {
    fields(data, {"entity_id", "motion_info"});
    own(ctx, data);
    const auto& motion = data.at("motion_info");
    fields(motion, {"pos"});
    const bool field = section(ctx.read(), "field").contains("active");
    if (field_only && !field) throw Error("NO_ACTIVE_FIELD");
    ctx.change(field ? "field.move" : "scene.move", {{"position", grid_point(motion.at("pos"))}});
}

void lock(Context& ctx, const Json& data) {
    fields(data, {"entity_id"}, {"attack_target_id"});
    own(ctx, data);
    ctx.change("field.lock", {{"target", data.value("attack_target_id", Json(0))}});
}

Json heading(const Json& vector) {
    fields(vector, {}, {"x", "y", "z"});
    const auto component = [&](const char* key) {
        const auto n = vector.value(key, Json(0));
        if (!n.is_number()) throw Error("INVALID_FOCUS");
        const auto v = n.get<double>();
        if (!std::isfinite(v) || std::abs(v) > 1.0) throw Error("INVALID_FOCUS");
        return static_cast<std::int64_t>(std::round(v * 1000000.0));
    };
    if (vector.value("y", Json(0)) != 0) throw Error("INVALID_FOCUS");
    return Json::array({component("x"), 0, component("z")});
}

void focus(Context& ctx) {
    const bool end = ctx.request == "EvtAvatarExitFocusNotify";
    if (end) fields(ctx.in, {"entity_id"});
    else fields(ctx.in, {"entity_id", "focus_forward"});
    own(ctx, ctx.in);
    Json args{{"mode", end ? "exit" : ctx.request == "EvtAvatarEnterFocusNotify" ? "enter" : "update"}};
    if (!end) args["forward"] = heading(ctx.in.at("focus_forward"));
    ctx.change("field.focus", args);
}

void report(Context& ctx) {
    fields(ctx.in, {"avatar_entity_id", "monster_entity_list"}, {"is_alert"});
    own(ctx, ctx.in, "avatar_entity_id");
    const auto alert = domain::number(ctx.in.value("is_alert", Json(0)), 0, 1) == 1;
    const auto& list = batch(ctx.in, "monster_entity_list");
    if (list.size() > 8) throw Error("INVALID_BATCH");
    std::set<std::int32_t> checked;
    for (const auto& entity : list) {
        if (!checked.insert(positive(entity)).second) throw Error("DUPLICATE_ENTITY");
        ctx.change("field.observe", {{"entityId", entity}, {"alert", alert}});
    }
}

// Registry::decode uses the protobuf JSON mapping. Only the two published
// input records below have a binary submessage. Never interpret arbitrary
// hit, heal or movement-result records, or dispatch embedded opcodes.
Json submessage(const Registry& schema, string_view type, const Json& data) {
    const auto& encoded = data.get_ref<const std::string&>();
    if (encoded.empty() || encoded.size() > 512 || encoded.size() % 4) throw Error("INVALID_INVOCATION");
    std::array<unsigned char, 384> raw{};
    const auto n = EVP_DecodeBlock(raw.data(), reinterpret_cast<const unsigned char*>(encoded.data()),
                                   static_cast<int>(encoded.size()));
    const int padding = encoded.ends_with("==") ? 2 : encoded.ends_with('=') ? 1 : 0;
    if (n <= padding) throw Error("INVALID_INVOCATION");
    const string_view wire(reinterpret_cast<const char*>(raw.data()), static_cast<std::size_t>(n - padding));
    try {
        auto object = schema.decode(type, wire);
        // Reject hidden fields, duplicate tags and non-canonical encodings.
        if (schema.encode(type, object) != wire) throw Error("INVALID_INVOCATION");
        return object;
    } catch (const std::invalid_argument&) {
        throw Error("INVALID_INVOCATION");
    }
}

Json commands(Context& ctx) {
    fields(ctx.in, {"invoke_list"}, {"client_sequence_id"});
    const auto& list = batch(ctx.in, "invoke_list");
    if (list.size() > 2) throw Error("INVALID_BATCH");
    bool moved = false, locked = false;
    for (const auto& entry : list) {
        fields(entry, {"argument_type", "combat_data"});
        const auto& type = entry.at("argument_type");
        if (type == "CombatTypeArgument_ENTITY_MOVE" && !moved) {
            move(ctx, submessage(ctx.registry, "EntityMoveInfo", entry.at("combat_data")), true);
            moved = true;
        } else if (type == "CombatTypeArgument_COMBAT_SET_ATTACK_TARGET" && !locked) {
            lock(ctx, submessage(ctx.registry, "EvtSetAttackTargetInfo", entry.at("combat_data")));
            locked = true;
        } else throw Error("UNSUPPORTED_INVOCATION");
    }
    // Acknowledge only the caller's sequence, never forward input bytes.
    return {{"client_sequence_id", ctx.in.value("client_sequence_id", Json(0))}};
}
} // namespace

Json field_packet(Context& ctx) {
    const auto name = ctx.request;
    if (name == "EntityForceSyncReq") {
        move(ctx, ctx.in, false);
        return {{"entity_id", ctx.uid}};
    }
    if (name == "CombatInvocationsNotify") return commands(ctx);
    if (name == "SeeMonsterReq") {
        fields(ctx.in, {"monster_id"});
        ctx.change("field.observe", {{"entityId", id(ctx.in, "monster_id")}});
        return Json::object();
    }
    if (name == "EvtDoSkillSuccNotify") {
        fields(ctx.in, {"caster_id", "skill_id"});
        own(ctx, ctx.in, "caster_id");
        static constexpr const char* abilities[] = {"strike", "burst", "guard", "mend"};
        const auto index = domain::number(ctx.in.at("skill_id"), 1, 4) - 1;
        ctx.change("field.skill", {{"skill", abilities[static_cast<std::size_t>(index)]}});
    } else if (name == "MonsterAlertChangeNotify") report(ctx);
    else if (name == "EvtSetAttackTargetNotify") {
        fields(ctx.in, {"evt_set_attack_target_info"});
        lock(ctx, ctx.in.at("evt_set_attack_target_info"));
    } else if (name == "EvtAvatarEnterFocusNotify" || name == "EvtAvatarUpdateFocusNotify" ||
               name == "EvtAvatarExitFocusNotify") focus(ctx);
    else throw Error("UNSUPPORTED_PACKET");
    return ctx.in;
}
} // namespace io::xiaohua::protocol::handlers
