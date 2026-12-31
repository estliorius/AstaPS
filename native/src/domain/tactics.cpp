#include "tactics.hpp"
#include <set>

namespace io::xiaohua::domain::field::tactics {
using rule_data::fields;
using rule_data::section;
using collision::Point;
using collision::point;

void bind(Json& run, const Json& args, std::int64_t now, bool initial) {
    fields(args, {"abilities"});
    const auto& ids = args.at("abilities");
    if (!ids.is_array() || ids.empty() || ids.size() > 4) throw Error("INVALID_LOADOUT");
    if (initial && run.contains("abilities")) throw Error("ABILITIES_ALREADY_BOUND");
    if (!initial && !run.contains("abilities")) throw Error("ABILITIES_NOT_BOUND");
    if (!initial && number(run.at("rebindAt"), 0, 253402300799) > now) throw Error("REBIND_COOLDOWN");
    std::set<std::int32_t> seen;
    for (const auto& value : ids) {
        const auto id = positive(value);
        if (!run.at("cooldowns").contains(ability_name(id))) throw Error("UNKNOWN_FIELD_SKILL");
        if (!seen.insert(id).second) throw Error("DUPLICATE_ABILITY");
    }
    if (!initial && run.at("abilities") == ids) throw Error("UNCHANGED_ABILITIES");
    run["abilities"] = ids;
    run["rebindAt"] = now + 3;
    if (initial) run["nextCast"] = 1;
    // Swapping slots does not reset cooldowns, cast sequence or a flying shot.
}

Json command(Json& run, const Json& args) {
    fields(args, {"abilityId", "sequence"}, {"target"});
    if (!run.contains("abilities")) throw Error("ABILITIES_NOT_BOUND");
    const auto seq = positive(args.at("sequence"));
    if (number(run.at("nextCast"), 1) != seq || seq == INT32_MAX) throw Error("INVALID_CAST_SEQUENCE");
    Json result{{"skill", ability_name(positive(args.at("abilityId")))}};
    if (args.contains("target")) result["target"] = positive(args.at("target"));
    run.at("nextCast") = seq + 1;
    return result;
}

void require_equipped(const Json& run, std::string_view name) {
    if (!run.contains("abilities")) return;
    const auto& ids = run.at("abilities");
    for (const auto& id : ids)
        if (ability_name(positive(id)) == name) return;
    throw Error("ABILITY_NOT_EQUIPPED");
}

Point heading(const Json& run) {
    if (!run.contains("focus")) throw Error("DIRECTION_REQUIRED");
    const auto p = point(run.at("focus"));
    if (p[1] || ((p[0] == 0) == (p[2] == 0))) throw Error("CARDINAL_DIRECTION_REQUIRED");
    const auto sign = [](std::int64_t n) { return (n > 0) - (n < 0); };
    return {sign(p[0]), 0, sign(p[2])};
}

void fire(Json& field, const Point& direction) {
    auto& run = field.at("active");
    if (run.contains("projectile")) throw Error("PROJECTILE_IN_FLIGHT");
    const auto count = number(field.value("shotsFired", Json(0)));
    if (count == INT32_MAX) throw Error("PROJECTILE_LIMIT");
    field["shotsFired"] = count + 1;
    const auto power = number(run.at("member").at("attack"), 1, 1000000) * 3;
    run["projectile"] = {{"id", count + 1}, {"position", run.at("position")}, {"direction", direction},
                         {"remaining", 6}, {"power", power}};
}

void hit(Json& run, Json& enemy, std::int64_t damage) {
    const auto hp = std::max<std::int64_t>(0, number(enemy.at("hp")) - damage);
    enemy.at("hp") = hp;
    if (!hp) {
        if (run.contains("lock") && run.at("lock") == enemy.at("entityId")) run.erase("lock");
        enemy.erase("aim");
        enemy.erase("strikeAt");
    }
}

bool cleared(const Json& run) {
    return std::ranges::all_of(run.at("enemies"), [](const auto& foe) { return foe.at("hp") == 0; });
}

void stop(Json& run, std::string_view reason, std::int64_t now) {
    const auto& shot = run.at("projectile");
    run["lastProjectile"] = {{"id", shot.at("id")}, {"position", shot.at("position")},
                             {"outcome", reason}, {"endedAt", now}};
    run.erase("projectile");
}

bool contact(Json& run, std::int64_t now) {
    if (!run.contains("projectile")) return false;
    const auto& shot = run.at("projectile");
    for (auto& enemy : run.at("enemies")) {
        if (enemy.at("position") != shot.at("position") || number(enemy.at("hp")) == 0) continue;
        const auto amount = std::min(number(shot.at("power"), 1, 3000000), number(enemy.at("hp")));
        hit(run, enemy, amount);
        stop(run, "hit", now);
        auto& result = run.at("lastProjectile");
        result["entityId"] = enemy.at("entityId");
        result["damage"] = amount;
        return true;
    }
    return false;
}

// Client reports are receipts only. Store at most one receipt of each kind
// for the currently flying or most recently resolved projectile. A lethal
// hit can be acknowledged after the encounter has moved into history.
void report(Json& field, const Json& args) {
    fields(args, {"phase", "projectileId", "position"}, {"entityId"});
    const auto phase = text(args.at("phase"), 8);
    if (phase != "move" && phase != "hit" && phase != "stop") throw Error("INVALID_PROJECTILE_PHASE");
    if ((phase == "hit") != args.contains("entityId")) throw Error("INVALID_FIELDS");
    const auto id = positive(args.at("projectileId"));
    const auto position = point(args.at("position"));
    const auto* key = field.contains("active") ? "active" : "last";
    const auto* slot = phase == "move" ? "projectile" : "lastProjectile";
    const auto& shot = section(section(field, key), slot);
    if (!shot.contains("id") || shot.at("id") != id || point(shot.at("position")) != position)
        throw Error("PROJECTILE_MISMATCH");
    if (phase == "hit" && (shot.at("outcome") != "hit" || shot.at("entityId") != positive(args.at("entityId"))))
        throw Error("PROJECTILE_MISMATCH");
    if (section(shot, "receipts").value(phase, Json(nullptr)) == args.at("position"))
        throw Error("PROJECTILE_ALREADY_REPORTED");
    field.at(key).at(slot)["receipts"][phase] = position;
}
} // namespace io::xiaohua::domain::field::tactics
