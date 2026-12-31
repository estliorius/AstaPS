#include <io/xiaohua/domain/field.hpp>
#include <io/xiaohua/domain/combat.hpp>
#include <io/xiaohua/domain/economy.hpp>
#include "tactics.hpp"
#include "field_party.hpp"

#include <array>
#include <cstdlib>
#include <set>

namespace io::xiaohua::domain::field {
namespace {
using rule_data::fields;
using rule_data::section;
using collision::Point;
using collision::point;
using std::string_view;
constexpr std::int64_t latest = 253401696000;
constexpr std::size_t max_fields = 256;
constexpr std::int64_t max_radius = 12;
constexpr std::size_t grid_width = max_radius * 2 + 1;
constexpr std::size_t cells = grid_width * grid_width;
constexpr std::array<Point, 4> shifts{{{1, 0, 0}, {0, 0, 1}, {-1, 0, 0}, {0, 0, -1}}};

Point translate(Point pos, const Point& delta) {
    pos[0] += delta[0];
    pos[2] += delta[2];
    return pos;
}

std::int64_t distance(const Point& a, const Point& b) {
    return std::abs(a[0] - b[0]) + std::abs(a[2] - b[2]);
}

// A breadth-first map to the player's current cell is shared by every
// pursuer throughout catch-up. Movement commands are processed afterwards.
// No time gap can expand the graph beyond a single 25 by 25 grid.
class Grid {
    std::int64_t radius_;
    collision::Obstacles walls_;
    std::array<int, cells> distances_{};
    static std::size_t index(const Point& p) {
        return static_cast<std::size_t>(p[2] + max_radius) * grid_width + static_cast<std::size_t>(p[0] + max_radius);
    }
    bool inside(const Point& p) const {
        return p[1] == 0 && std::abs(p[0]) <= radius_ && std::abs(p[2]) <= radius_;
    }
public:
    explicit Grid(const Json& spec, const Point& source = {}) :
        radius_(number(spec.at("radius"), 2, max_radius)), walls_(spec) {
        for (const auto& box : walls_.boxes())
            if (!inside(box.low) || !inside(box.high)) throw Error("INVALID_FIELD_WALL");
        if (!inside(source) || walls_.blocked(source, source)) throw Error("INVALID_FIELD_ORIGIN");
        distances_.fill(-1);
        distances_[index(source)] = 0;
        std::array<Point, cells> queue{};
        queue[0] = source;
        std::size_t size = 1;
        for (std::size_t i = 0; i < size; ++i) {
            const auto& pos = queue[i];
            for (const auto& shift : shifts) {
                const auto next = translate(pos, shift);
                if (!inside(next) || distances_[index(next)] >= 0 || walls_.blocked(pos, next)) continue;
                distances_[index(next)] = distances_[index(pos)] + 1;
                queue[size++] = next;
            }
        }
    }
    int steps(const Point& p) const { return inside(p) ? distances_[index(p)] : -1; }
    bool visible(const Point& a, const Point& b) const { return !walls_.blocked(a, b); }
};

Json loot(const Json& def, bool first) {
    auto bundle = section(def, "rewards");
    if (first) {
        for (const auto& [key, n] : section(def, "firstRewards").items()) {
            auto total = number(bundle.value(key, Json(0))) + positive(n);
            if (total > INT32_MAX) throw Error("STACK_LIMIT");
            bundle[key] = total;
        }
    }
    return bundle;
}

void check_enemies(const Json& enemies, const Grid& grid) {
    if (!enemies.is_array() || enemies.empty() || enemies.size() > 8) throw Error("INVALID_FIELD_ENEMIES");
    std::set<Point> occupied;
    std::set<std::int32_t> ids;
    for (const auto& enemy : enemies) {
        fields(enemy, {"entityId", "name", "position", "hp", "attack", "reach", "windup", "attackEvery", "moveEvery"});
        if (!ids.insert(positive(enemy.at("entityId"))).second) throw Error("DUPLICATE_ENTITY");
        const auto spawn = point(enemy.at("position"));
        if (grid.steps(spawn) <= 0 || !occupied.insert(spawn).second) throw Error("INVALID_ENEMY_POSITION");
        text(enemy.at("name"), 32);
        number(enemy.at("hp"), 1, 1000000);
        number(enemy.at("attack"), 1, 100000);
        number(enemy.at("reach"), 1, 8);
        number(enemy.at("windup"), 1, 10);
        number(enemy.at("attackEvery"), 1, 20);
        number(enemy.at("moveEvery"), 1, 10);
    }
}

void start(Json& state, const Json& args, const Json& rules, std::int64_t now) {
    fields(args, {"fieldId", "avatarId"}, {"party"});
    if (args.contains("party") && !args.at("party").is_boolean()) throw Error("INVALID_FIELD_PARTY");
    const auto id = positive(args.at("fieldId"));
    const auto key = std::to_string(id);
    const auto& definitions = section(rules, "field");
    if (!definitions.contains(key)) throw Error("UNKNOWN_FIELD");
    const auto& def = definitions.at(key);
    const auto& scene = section(state, "scene");
    if (!scene.contains("sceneId") || scene.at("sceneId") != def.at("sceneId")) throw Error("WRONG_FIELD_SCENE");
    const auto& region = section(rules, "scenes").at(std::to_string(positive(def.at("sceneId"))));
    const auto pos = point(scene.at("position"));
    const auto anchor = point(def.at("anchor"));
    if (collision::distance_squared(pos, anchor) > collision::square(positive(def.at("enterRange"))) ||
        collision::Obstacles(region).blocked(pos, anchor)) throw Error("FIELD_TOO_FAR");
    if (positive(state.at("profile").at("level")) < def.value("minLevel", 1)) throw Error("LEVEL_REQUIRED");
    if (section(state, "combat").contains("active") || section(state, "tower").contains("active") ||
        section(state, "field").contains("active")) throw Error("BATTLE_IN_PROGRESS");
    const auto& records = section(section(state, "field"), "records");
    if (!records.contains(key) && records.size() >= max_fields) throw Error("HISTORY_FULL");
    const auto& record = section(records, key);
    if (record.contains("pendingRewards")) throw Error("FIELD_CLAIM_REQUIRED");
    if (number(record.value("availableAt", Json(0)), 0, 253402300799) > now) throw Error("FIELD_COOLDOWN");
    const auto avatar = positive(args.at("avatarId"));
    auto run = def;
    run["id"] = id;
    run["startedAt"] = now;
    run["lastAt"] = now;
    run["deadline"] = now + positive(def.at("durationSeconds"));
    run["position"] = Point{};
    run["member"] = combat::party_member(state, avatar, avatar);
    party::prepare(state, run, rules, args.value("party", false));
    run["skillAt"] = now;
    run["moveAt"] = now;
    run["guardUntil"] = 0;
    for (const auto name : abilities) run["cooldowns"][std::string(name)] = 0;
    for (auto& enemy : run.at("enemies")) {
        enemy["maxHp"] = enemy.at("hp");
        enemy["moveAt"] = now + positive(enemy.at("moveEvery"));
        enemy["attackAt"] = now + 1;
    }
    state["field"]["active"] = std::move(run);
}

void finish(Json& state, const Json& rules, string_view result, std::int64_t now, Signals& signals) {
    auto& data = state.at("field");
    const auto& run = data.at("active");
    const auto id = positive(run.at("id"));
    const auto key = std::to_string(id);
    Json last{{"id", id}, {"name", run.at("name")}, {"result", result}, {"endedAt", now},
              {"seconds", now - number(run.at("startedAt"), 0, now)}};
    for (const auto* field : {"lastProjectile", "lastPulse", "reactions"})
        if (run.contains(field)) last[field] = run.at(field);
    if (run.contains("party")) {
        last["members"] = run.at("party").at("order");
        last["finisher"] = run.at("member").at("avatarId");
    }
    if (result != "retreat") {
        Json record = section(section(data, "records"), key);
        auto wins = number(record.value("wins", Json(0)));
        auto losses = number(record.value("defeats", Json(0)));
        if (result == "win") {
            const auto items = loot(run, !wins);
            last["rewards"] = items;
            try {
                economy::grant(state, items, rules);
            } catch (const Error& error) {
                const string_view code = error.what();
                if (code != "INVENTORY_FULL" && code != "STACK_LIMIT") throw;
                record["pendingRewards"] = items;
            }
            ++wins;
            record["availableAt"] = now + number(run.value("cooldownSeconds", Json(0)), 0, 604800);
            signals.push_back({"field.clear", id});
            if (run.value("reactions", 0) > 0) signals.push_back({"field.chain", id});
        } else ++losses;
        record["wins"] = std::min<std::int64_t>(wins, INT32_MAX);
        record["defeats"] = std::min<std::int64_t>(losses, INT32_MAX);
        data["records"][key] = std::move(record);
    }
    data["last"] = std::move(last);
    data.erase("active");
}

bool occupied(const Json& enemies, const Point& cell) {
    return std::ranges::any_of(enemies, [&](const auto& enemy) {
        return number(enemy.at("hp")) > 0 && point(enemy.at("position")) == cell;
    });
}

void advance_enemy(Json& run, Json& enemy, const Grid& grid, const Point& pos, std::int64_t tick) {
    auto& hero = run.at("member");
    const auto from = point(enemy.at("position"));
    if (enemy.contains("strikeAt")) {
        if (tick < number(enemy.at("strikeAt"), 0, 253402300799)) return;
        // A telegraphed strike is locked to one cell. A moving player can
        // deliberately dodge it and an attacker cannot re-target mid-swing.
        if (point(enemy.at("aim")) == pos) {
            auto amount = std::max<std::int64_t>(1, number(enemy.at("attack")) - number(hero.at("defense")));
            if (tick < number(run.at("guardUntil"), 0, 253402300799)) amount /= 4;
            amount = party::absorb(run, amount, tick);
            hero.at("hp") = std::max<std::int64_t>(0, number(hero.at("hp")) - amount);
        }
        enemy.erase("strikeAt");
        enemy.erase("aim");
        enemy.at("attackAt") = tick + positive(enemy.at("attackEvery"));
        return;
    }
    if (distance(from, pos) <= positive(enemy.at("reach")) && grid.visible(from, pos)) {
        if (tick >= number(enemy.at("attackAt"), 0, 253402300799)) {
            enemy["strikeAt"] = tick + positive(enemy.at("windup"));
            enemy["aim"] = pos;
        }
        return;
    }
    if (tick < number(enemy.at("moveAt"), 0, 253402300799)) return;
    enemy.at("moveAt") = tick + positive(enemy.at("moveEvery"));
    const auto steps = grid.steps(from);
    for (const auto& shift : shifts) {
        const auto cell = translate(from, shift);
        if (cell != pos && steps > 0 && grid.steps(cell) == steps - 1 &&
            !occupied(run.at("enemies"), cell)) {
            enemy.at("position") = cell;
            return;
        }
    }
}

// Each server second resolves the projectile before an enemy can attack.
// Check contacts again after pursuit so an enemy cannot pass through it.
void advance_shot(Json& run, const Grid& grid, std::int64_t tick) {
    if (!run.contains("projectile")) return;
    auto& shot = run.at("projectile");
    const auto pos = point(shot.at("position"));
    const auto step = point(shot.at("direction"));
    if (step[1] || distance(step, Point{}) != 1) throw Error("INVALID_FIELD_STATE");
    const auto next = translate(pos, step);
    if (grid.steps(next) < 0 || !grid.visible(pos, next)) {
        tactics::stop(run, "blocked", tick);
        return;
    }
    shot.at("position") = next;
    shot.at("remaining") = number(shot.at("remaining"), 1, 6) - 1;
    tactics::contact(run, tick);
}

bool advance(Json& state, const Json& rules, std::int64_t now, Signals& signals, const Grid& grid) {
    auto& run = state.at("field").at("active");
    const auto pos = point(run.at("position"));
    const auto start_at = number(run.at("startedAt"), 0, latest);
    const auto deadline = number(run.at("deadline"), start_at + 1, start_at + 180);
    const auto last = number(run.at("lastAt"), start_at, deadline - 1);
    if (now < last) throw Error("CLOCK_ROLLBACK");
    const auto& enemies = run.at("enemies");
    if (!enemies.is_array() || enemies.empty() || enemies.size() > 8) throw Error("INVALID_FIELD_STATE");
    for (auto tick = last + 1; tick <= now && tick < deadline; ++tick) {
        advance_shot(run, grid, tick);
        for (auto& enemy : run.at("enemies")) {
            if (number(enemy.at("hp")) == 0) continue;
            advance_enemy(run, enemy, grid, pos, tick);
            tactics::contact(run, tick);
            if (run.at("member").at("hp") == 0 && !party::substitute(run, tick)) {
                finish(state, rules, "defeat", tick, signals);
                return false;
            }
        }
        if (run.contains("projectile") && run.at("projectile").at("remaining") == 0)
            tactics::stop(run, "expired", tick);
        if (tactics::cleared(run)) {
            finish(state, rules, "win", tick, signals);
            return false;
        }
    }
    if (now >= deadline) {
        finish(state, rules, "timeout", deadline, signals);
        return false;
    }
    run.at("lastAt") = now;
    return true;
}

void move(Json& run, const Json& args, std::int64_t now, const Grid& grid) {
    if (now < number(run.at("moveAt"), 0, 253402300799)) throw Error("FIELD_MOVE_COOLDOWN");
    const auto to = point(args.at("position"));
    if (grid.steps(to) != 1 || occupied(run.at("enemies"), to)) throw Error("INVALID_FIELD_STEP");
    run.at("position") = to;
    run.at("moveAt") = now + 1;
}

// A focus is a 90 degree cone in the x/z plane. Integer products fit in
// int64_t even for the largest configured coordinate. A selected lock never
// redirects a missed attack to a bystander.
bool faces(const Point& from, const Point& to, const Point& heading) {
    const auto dx = to[0] - from[0], dz = to[2] - from[2];
    return heading[0] * dx + heading[2] * dz >= std::abs(heading[0] * dz - heading[2] * dx);
}

void validate_command(string_view action, const Json& args) {
    if (action == "field.move") {
        fields(args, {"position"});
        point(args.at("position"));
    } else if (action == "field.switch") {
        fields(args, {"avatarId"});
        positive(args.at("avatarId"));
    } else if (action == "field.skill") {
        fields(args, {"skill"}, {"target"});
        const auto name = text(args.at("skill"), 12);
        if (std::ranges::find(abilities, name) == abilities.end())
            throw Error("UNKNOWN_FIELD_SKILL");
        if (args.contains("target")) {
            if (name == "guard" || name == "mend" || name == "dash") throw Error("INVALID_FIELD_TARGET");
            positive(args.at("target"));
        }
    } else if (action == "field.prepare" || action == "field.change") {
        fields(args, {"abilities"});
    } else if (action == "field.invoke") {
        fields(args, {"abilityId", "sequence"}, {"target"});
    } else if (action == "field.report") {
        fields(args, {"projectileId", "phase", "position"}, {"entityId"});
    } else if (action == "field.focus") {
        fields(args, {"mode"}, {"forward"});
        const auto mode = text(args.at("mode"), 8);
        if (mode == "exit") {
            if (args.contains("forward")) throw Error("INVALID_FOCUS");
            return;
        }
        if ((mode != "enter" && mode != "update") || !args.contains("forward")) throw Error("INVALID_FOCUS");
        const auto dir = point(args.at("forward"));
        if (dir[1] || (dir[0] == 0 && dir[2] == 0)) throw Error("INVALID_FOCUS");
    } else if (action == "field.lock") {
        fields(args, {"target"});
        number(args.at("target"));
    } else if (action == "field.observe") {
        fields(args, {"entityId"}, {"alert"});
        positive(args.at("entityId"));
        if (args.contains("alert") && !args.at("alert").is_boolean()) throw Error("INVALID_ALERT");
    } else fields(args, {});
}

void focus(Json& run, const Json& args) {
    const auto& mode = args.at("mode");
    if (mode == "enter" && run.contains("focus")) throw Error("ALREADY_FOCUSED");
    if (mode != "enter" && !run.contains("focus")) throw Error("NOT_FOCUSED");
    if (mode == "exit") run.erase("focus");
    else run["focus"] = args.at("forward");
}

void track(Json& run, const Json& args, const Grid& grid, std::int64_t now, bool lock) {
    const auto id = number(args.at(lock ? "target" : "entityId"));
    if (!id && lock) {
        run.erase("lock");
        return;
    }
    const auto pos = point(run.at("position"));
    for (const auto& enemy : run.at("enemies")) {
        if (enemy.at("entityId") != id || !number(enemy.at("hp"))) continue;
        const auto enemy_pos = point(enemy.at("position"));
        if (!grid.visible(pos, enemy_pos)) break;
        if (lock) run["lock"] = id;
        else {
            // A receipt records what this player saw. A client cannot enable
            // or disable pursuit by changing its report.
            const bool alert = enemy.contains("strikeAt") || distance(pos, enemy_pos) <= positive(enemy.at("reach"));
            if (args.contains("alert") && args.at("alert") != alert) throw Error("ALERT_MISMATCH");
            run["observed"][std::to_string(id)] = {{"position", enemy_pos}, {"hp", enemy.at("hp")},
                                                  {"alert", alert}, {"seenAt", now}};
        }
        return;
    }
    throw Error("NO_FIELD_TARGET");
}

Json& target(Json& run, const Json& args, const Grid& grid, int reach) {
    const auto requested = args.contains("target") ? positive(args.at("target")) : run.value("lock", 0);
    const auto heading = run.contains("focus") ? point(run.at("focus")) : Point{};
    const auto pos = point(run.at("position"));
    Json* selected = nullptr;
    std::int64_t nearest = reach + 1;
    for (auto& enemy : run.at("enemies")) {
        if (requested && enemy.at("entityId") != requested) continue;
        if (!number(enemy.at("hp"))) continue;
        const auto center = point(enemy.at("position"));
        auto length = distance(pos, center);
        if (length < nearest && grid.visible(pos, center) && faces(pos, center, heading)) {
            nearest = length;
            selected = &enemy;
        }
    }
    if (!selected) throw Error("NO_FIELD_TARGET");
    return *selected;
}

Point aim(Json& run, const Json& args, const Grid& grid) {
    if (!args.contains("target") && !run.contains("lock") && run.contains("focus"))
        return tactics::heading(run);
    const auto pos = point(run.at("position"));
    const auto to = point(target(run, args, grid, 6).at("position"));
    if ((to[0] == pos[0]) == (to[2] == pos[2])) throw Error("CARDINAL_DIRECTION_REQUIRED");
    const auto dir = [](auto delta) { return (delta > 0) - (delta < 0); };
    return {dir(to[0] - pos[0]), 0, dir(to[2] - pos[2])};
}

void dash(Json& run, std::int64_t now, const Grid& grid) {
    const auto direction = tactics::heading(run);
    if (now < number(run.at("moveAt"), 0, 253402300799)) throw Error("FIELD_MOVE_COOLDOWN");
    auto pos = point(run.at("position"));
    for (int i = 0; i < 2; ++i) {
        const auto next = translate(pos, direction);
        if (grid.steps(next) < 0 || !grid.visible(pos, next) || occupied(run.at("enemies"), next))
            throw Error("INVALID_FIELD_STEP");
        pos = next;
    }
    run.at("position") = pos;
    run.at("moveAt") = now + 1;
}

bool skill(Json& field, const Json& args, std::int64_t now, const Grid& grid) {
    auto& run = field.at("active");
    const auto ability = text(args.at("skill"), 12);
    tactics::require_equipped(run, ability);
    auto& cooldowns = run.at("cooldowns");
    if (!cooldowns.contains(ability)) throw Error("UNKNOWN_FIELD_SKILL");
    if (now < number(run.at("skillAt"), 0, 253402300799) ||
        now < number(cooldowns.at(ability), 0, 253402300799)) throw Error("FIELD_SKILL_COOLDOWN");
    auto& member = run.at("member");
    if (ability == "bolt") {
        tactics::fire(field, aim(run, args, grid));
        cooldowns.at(ability) = now + 4;
    } else if (ability == "dash") {
        dash(run, now, grid);
        cooldowns.at(ability) = now + 5;
    } else if (ability == "guard" || ability == "mend") {
        if (ability == "guard") {
            run.at("guardUntil") = now + 4;
            cooldowns.at(ability) = now + 6;
        } else {
            const auto hp = positive(member.at("hp"));
            const auto cap = positive(member.at("maxHp"));
            if (hp == cap) throw Error("FULL_HEALTH");
            member.at("hp") = std::min<std::int64_t>(cap, static_cast<std::int64_t>(hp) + cap / 3);
            cooldowns.at(ability) = now + 8;
        }
    } else {
        const auto burst = ability == "burst";
        auto& foe = target(run, args, grid, burst ? 4 : 2);
        const auto power = number(member.at("attack"), 1, 1000000) * (burst ? 2 : 1);
        tactics::hit(run, foe, power);
        cooldowns.at(ability) = now + (burst ? 5 : 1);
    }
    run.at("skillAt") = now + 1;
    return tactics::cleared(run);
}
} // namespace

void validate(const Json& rules) {
    const auto& table = section(rules, "field");
    if (table.size() > max_fields) throw Error("TOO_MANY_FIELDS");
    for (const auto& [id, def] : table.items()) {
        identifier(id);
        fields(def, {"name", "sceneId", "anchor", "enterRange", "radius", "durationSeconds", "obstacles", "enemies"},
                    {"minLevel", "cooldownSeconds", "rewards", "firstRewards"});
        text(def.at("name"), 48);
        const auto& scenes = section(rules, "scenes");
        const auto scene = std::to_string(positive(def.at("sceneId")));
        if (!scenes.contains(scene)) throw Error("UNKNOWN_SCENE");
        const auto& source = scenes.at(scene);
        const auto anchor = point(def.at("anchor"));
        if (collision::distance_squared(anchor, point(source.at("spawn"))) >
            collision::square(positive(source.at("radius")))) throw Error("OUTSIDE_SCENE");
        collision::Obstacles(source).require_free(def.at("anchor"));
        number(def.at("enterRange"), 1, 100);
        number(def.at("durationSeconds"), 5, 180);
        number(def.value("minLevel", Json(1)), 1, 255);
        number(def.value("cooldownSeconds", Json(0)), 0, 604800);
        for (const auto* name : {"rewards", "firstRewards"})
            if (def.contains(name)) economy::validate_bundle(def.at(name), rules);
        economy::validate_bundle(loot(def, true), rules, true);
        check_enemies(def.at("enemies"), Grid(def));
    }
}

Json catalog(const Json& rules) { return section(rules, "field"); }

Json perception(const Json& state) {
    const auto& run = section(section(state, "field"), "active");
    if (run.empty()) throw Error("NO_ACTIVE_FIELD");
    const auto here = point(run.at("position"));
    const auto last = number(run.at("lastAt"), 0, 253402300799);
    const Grid grid(run, here);
    const auto& enemies = run.at("enemies");
    if (!enemies.is_array() || enemies.empty() || enemies.size() > 8) throw Error("INVALID_FIELD_STATE");
    auto result = Json::array();
    for (const auto& foe : enemies) {
        if (number(foe.at("hp")) == 0) continue;
        const auto from = point(foe.at("position"));
        const auto remaining = [&](const char* timer) {
            return std::max<std::int64_t>(0, number(foe.at(timer), 0, 253402300799) - last);
        };
        const auto warning = foe.contains("strikeAt") ? remaining("strikeAt") : 0;
        const auto attack = warning > 0 ? warning + positive(foe.at("attackEvery")) : remaining("attackAt");
        const bool alert = warning > 0 || (distance(from, here) <= positive(foe.at("reach")) && grid.visible(from, here));
        result.push_back({{"id", foe.at("entityId")}, {"name", foe.at("name")}, {"position", from},
                          {"hp", foe.at("hp")}, {"maxHp", foe.at("maxHp")}, {"path", grid.steps(from) >= 0},
                          {"alert", alert}, {"strikeIn", warning}, {"attackIn", attack}, {"moveIn", remaining("moveAt")}});
    }
    return result;
}

bool apply(Json& state, string_view action, const Json& args, const Json& rules, std::int64_t now,
           bool /*admin*/, Signals& signals) {
    if (action != "field.start" && action != "field.move" && action != "field.tick" &&
        action != "field.skill" && action != "field.retreat" && action != "field.claim" &&
        action != "field.focus" && action != "field.lock" && action != "field.observe" &&
        action != "field.prepare" && action != "field.change" && action != "field.invoke" &&
        action != "field.switch" && action != "field.pulse" && action != "field.report") return false;
    if (now < 0 || now > latest) throw Error("INVALID_TIME");
    if (action == "field.start") {
        start(state, args, rules, now);
        return true;
    }
    if (action == "field.claim") {
        fields(args, {"fieldId"});
        const auto key = std::to_string(positive(args.at("fieldId")));
        const auto& record = section(section(section(state, "field"), "records"), key);
        if (!record.contains("pendingRewards")) throw Error("REWARD_NOT_READY");
        economy::grant(state, record.at("pendingRewards"), rules);
        state.at("field").at("records").at(key).erase("pendingRewards");
        return true;
    }
    if (action == "field.report" && state.contains("field") && !state.at("field").contains("active")) {
        tactics::report(state.at("field"), args);
        return true;
    }
    if (!section(state, "field").contains("active")) throw Error("NO_ACTIVE_FIELD");
    auto& run = state.at("field").at("active");
    validate_command(action, args);
    const Grid grid(run, point(run.at("position")));
    const auto actor = positive(run.at("member").at("avatarId"));
    if (!advance(state, rules, now, signals, grid)) {
        if (action == "field.report") tactics::report(state.at("field"), args);
        return true;
    }
    // A late input intended for a fallen actor must not spend the
    // replacement's cooldown. Keep the completed catch-up and drop it.
    if (run.at("member").at("avatarId") != actor) return true;
    if (action == "field.switch") party::switch_member(run, positive(args.at("avatarId")), now);
    else if (action == "field.pulse") {
        if (party::pulse(run, now, signals)) finish(state, rules, "win", now, signals);
    }
    else if (action == "field.move") move(run, args, now, grid);
    else if (action == "field.focus") focus(run, args);
    else if (action == "field.lock" || action == "field.observe")
        track(run, args, grid, now, action == "field.lock");
    else if (action == "field.retreat") finish(state, rules, "retreat", now, signals);
    else if (action == "field.prepare" || action == "field.change")
        tactics::bind(run, args, now, action == "field.prepare");
    else if (action == "field.report") tactics::report(state.at("field"), args);
    else if (action == "field.skill" || action == "field.invoke") {
        const auto cast = action == "field.skill" ? args : tactics::command(run, args);
        if (action == "field.invoke") validate_command("field.skill", cast);
        if (skill(state.at("field"), cast, now, grid)) finish(state, rules, "win", now, signals);
    }
    return true;
}
} // namespace io::xiaohua::domain::field
