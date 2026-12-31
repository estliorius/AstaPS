#include <io/xiaohua/domain/tower.hpp>
#include <io/xiaohua/domain/combat.hpp>
#include <io/xiaohua/domain/economy.hpp>

#include <algorithm>
#include <set>

namespace io::xiaohua::domain::tower {
namespace {
using rule_data::fields;
using rule_data::section;
constexpr std::int64_t last_second = 253402300799;
constexpr std::size_t max_floors = 32;
constexpr std::size_t max_levels = 8;

std::string key(const Json& value) { return std::to_string(positive(value)); }

// Only tower loot is payable. Never grant the source encounter's standalone
// rewards or count an assisted victory as an ordinary combat win.
Json payout(const Json& floor, bool stars) {
    auto result = section(floor, "repeatRewards");
    if (stars) {
        for (const auto& [id, amount] : floor.at("starRewards").items()) {
            const auto total = number(result.value(id, Json(0))) + positive(amount);
            if (total > INT32_MAX) throw Error("STACK_LIMIT");
            result[id] = total;
        }
    }
    return result;
}

Json freeze(const Json& definition, const Json& rules) {
    auto copy = definition;
    auto& encounters = copy["encounters"];
    for (const auto& floor : copy.at("floors")) {
        for (const auto& level : floor.at("levels")) {
            const auto id = key(level.at("encounterId"));
            if (encounters.contains(id)) continue;
            auto fight = rules.at("combat").at("encounters").at(id);
            fight.erase("rewards");
            fight.erase("firstRewards");
            encounters[id] = std::move(fight);
        }
    }
    return copy;
}

void check_floor(const Json& floor, const Json& buffs, const Json& rules) {
    fields(floor, {"title", "levels", "requiredStars", "starRewards"}, {"repeatRewards"});
    text(floor.at("title"), 64);
    const auto& levels = floor.at("levels");
    if (!levels.is_array() || levels.empty() || levels.size() > max_levels) throw Error("INVALID_TOWER_LEVELS");
    number(floor.at("requiredStars"), 1, 3 * levels.size());
    economy::validate_bundle(floor.at("starRewards"), rules);
    if (floor.contains("repeatRewards")) economy::validate_bundle(floor.at("repeatRewards"), rules);
    economy::validate_bundle(payout(floor, true), rules);

    const auto& encounters = section(section(rules, "combat"), "encounters");
    for (const auto& level : levels) {
        fields(level, {"encounterId", "parTurns", "minHpPercent", "buffIds"});
        const auto id = key(level.at("encounterId"));
        if (!encounters.contains(id)) throw Error("UNKNOWN_ENCOUNTER");
        const auto& fight = encounters.at(id);
        std::size_t enemy_count = 0;
        for (const auto& wave : fight.at("waves")) enemy_count += wave.size();
        // Every offensive action can hit one target. Burns can finish that
        // target later but cannot defeat an enemy that was never attacked.
        number(level.at("parTurns"), enemy_count, positive(fight.at("turnLimit")));
        number(level.at("minHpPercent"), 1, 100);
        const auto& choices = level.at("buffIds");
        if (!choices.is_array() || choices.empty() || choices.size() > 8) throw Error("INVALID_TOWER_BUFFS");
        std::set<int> ids;
        for (const auto& choice : choices) {
            if (!buffs.contains(key(choice))) throw Error("UNKNOWN_TOWER_BUFF");
            if (!ids.insert(positive(choice)).second) throw Error("DUPLICATE_ID");
        }
    }
}

const Json& floor_of(const Json& tower) {
    const auto& floors = tower.at("definition").at("floors");
    return floors.at(key(tower.at("active").at("floorId")));
}

const Json& level_of(const Json& tower) {
    const auto& levels = floor_of(tower).at("levels");
    const auto index = number(tower.at("active").at("levelIndex"), 1, levels.size());
    return levels.at(index - 1);
}

void select(Json& tower, const Json& state, const Json& args) {
    fields(args, {"floorId"}, {"avatarIds"});
    if (tower.contains("active")) throw Error("TOWER_ACTIVE");
    const auto id = positive(args.at("floorId"));
    const auto floor = std::to_string(id);
    const auto& config = tower.at("definition");
    if (!config.at("floors").contains(floor)) throw Error("UNKNOWN_TOWER_FLOOR");
    if (id > 1 && !tower.at("floors").contains(std::to_string(id - 1))) throw Error("TOWER_FLOOR_LOCKED");
    if (tower.at("pending").contains(floor)) throw Error("TOWER_CLAIM_REQUIRED");
    for (const auto& level : config.at("floors").at(floor).at("levels")) {
        const auto& fight = config.at("encounters").at(key(level.at("encounterId")));
        if (number(state.at("profile").at("level"), 1, 255) < fight.value("minLevel", 1))
            throw Error("LEVEL_REQUIRED");
    }
    if (!args.contains("avatarIds") && !tower.contains("team")) throw Error("EMPTY_TEAM");
    const auto& ids = args.contains("avatarIds") ? args.at("avatarIds") : tower.at("team");
    if (!ids.is_array() || ids.empty() || ids.size() > 4) throw Error("INVALID_TEAM_SIZE");
    auto members = Json::array();
    std::set<int> unique;
    for (const auto& value : ids) {
        const auto avatar = positive(value);
        if (!unique.insert(avatar).second) throw Error("DUPLICATE_AVATAR");
        // Here the party actor is the avatar ID of an owned, local character.
        members.push_back(combat::party_member(state, avatar, avatar));
    }
    if (args.contains("avatarIds")) tower["team"] = ids;
    tower["active"] = {{"floorId", id}, {"levelIndex", 1}, {"phase", "selected"},
                       {"members", std::move(members)}, {"levels", Json::array()}};
}

void enter(Json& tower, const Json& args) {
    fields(args, {}, {"restart", "entryId"});
    auto& active = tower.at("active");
    if (args.contains("entryId") && positive(args.at("entryId")) != active.at("floorId"))
        throw Error("INVALID_TOWER_ENTRY");
    if (args.contains("restart") && !args.at("restart").is_boolean()) throw Error("INVALID_FIELDS");
    if (args.value("restart", false)) {
        active.erase("fight");
        active.erase("buffId");
        active.at("levels").clear();
        active["levelIndex"] = 1;
    } else if (active.at("phase") != "selected") {
        throw Error("INVALID_TOWER_PHASE");
    }
    active["phase"] = "choice";
    active["buffIds"] = level_of(tower).at("buffIds");
}

void choose(Json& tower, const Json& args, std::int64_t now) {
    fields(args, {"buffId"});
    auto& active = tower.at("active");
    if (active.at("phase") != "choice") throw Error("INVALID_TOWER_PHASE");
    const auto id = positive(args.at("buffId"));
    const auto& level = level_of(tower);
    const auto& choices = level.at("buffIds");
    if (std::find(choices.begin(), choices.end(), id) == choices.end()) throw Error("UNKNOWN_TOWER_BUFF");
    const auto& config = tower.at("definition");
    const auto& buff = config.at("buffs").at(std::to_string(id));
    const auto encounter = positive(level.at("encounterId"));
    auto fight = config.at("encounters").at(std::to_string(encounter));
    const auto stat = buff.at("effect") == "reduceHp" ? "hp" : "attack";
    const auto factor = 100 - number(buff.at("percent"), 1, 75);
    for (auto& wave : fight.at("waves")) {
        for (auto& enemy : wave) {
            const auto base = number(enemy.at(stat), 1);
            enemy.at(stat) = (base * factor + 99) / 100;
        }
    }
    active["fight"] = combat::party_start(fight, encounter, active.at("members"), now);
    active["phase"] = "fighting";
    active["buffId"] = id;
    active.erase("buffIds");
}

void finish(Json& tower, std::string_view result, std::int64_t now) {
    const auto& active = tower.at("active");
    tower["last"] = {{"floorId", active.at("floorId")}, {"result", result}, {"endedAt", now},
                     {"levelIndex", active.at("levelIndex")}, {"levels", active.at("levels")}};
    tower.erase("active");
}

void settle(Json& tower, std::int64_t now, Signals& signals) {
    const auto& run = tower.at("active");
    const auto& floor = floor_of(tower);
    const auto id = positive(run.at("floorId"));
    const auto index = std::to_string(id);
    const auto& levels = run.at("levels");
    if (levels.size() != floor.at("levels").size() || tower.at("pending").contains(index))
        throw Error("INVALID_TOWER_STATE");
    std::int64_t total = 0, turns = 0;
    for (const auto& level : levels) {
        total += number(level.at("stars"), 1, 3);
        turns += number(level.at("turns"), 1, 200);
    }
    // Keep a single best run. Stars earned on different runs cannot be pooled.
    auto& record = tower.at("floors")[index];
    if (record.is_null()) record = {{"clears", 0}, {"bestStars", 0}};
    record["clears"] = number(record.at("clears"), 0, INT32_MAX - 1) + 1;
    if (total > record.at("bestStars") || (total == record.at("bestStars") && turns < record.at("bestTurns"))) {
        record["bestStars"] = total;
        record["bestTurns"] = turns;
        record["levels"] = levels;
    }
    const bool stars = !record.contains("starEarnedAt") && total >= floor.at("requiredStars");
    if (stars) record["starEarnedAt"] = now;
    const auto items = payout(floor, stars);
    if (!items.empty()) {
        tower.at("pending")[index] = {{"items", items}, {"includesStars", stars},
                                       {"startsAt", tower.at("startsAt")}, {"earnedAt", now}};
    }
    finish(tower, "win", now);
    tower.at("last")["stars"] = total;
    signals.push_back({"tower.clear", id});
}

void turn(Json& tower, const Json& args, std::int64_t now, Signals& signals) {
    fields(args, {"skill"}, {"target", "avatarId"});
    auto& run = tower.at("active");
    if (run.at("phase") != "fighting") throw Error("INVALID_TOWER_PHASE");
    auto& fight = run.at("fight");
    int actor = 0;
    if (args.contains("avatarId")) actor = positive(args.at("avatarId"));
    else {
        for (const auto& member : fight.at("members")) {
            if (member.at("hp") > 0) {
                actor = positive(member.at("avatarId"));
                break;
            }
        }
    }
    auto command = args;
    command.erase("avatarId");
    const auto result = combat::party_turn(fight, actor, command, now);
    if (result.empty()) return;
    if (result == "defeat") return finish(tower, result, now);
    if (result != "win") throw Error("INVALID_TOWER_STATE");

    const auto& level = level_of(tower);
    std::int64_t hp = 0, capacity = 0;
    for (const auto& member : fight.at("members")) {
        hp += number(member.at("hp"));
        capacity += positive(member.at("maxHp"));
    }
    Json conditions = Json::array({1});
    if (fight.at("turn") <= level.at("parTurns")) conditions.push_back(2);
    if (hp * 100 >= capacity * positive(level.at("minHpPercent"))) conditions.push_back(3);
    run.at("levels").push_back({{"encounterId", fight.at("encounterId")}, {"buffId", run.at("buffId")},
        {"turns", fight.at("turn")}, {"stars", conditions.size()}, {"conditions", conditions}});
    if (run.at("levels").size() == floor_of(tower).at("levels").size()) return settle(tower, now, signals);
    run.erase("fight");
    run.erase("buffId");
    run["levelIndex"] = run.at("levels").size() + 1;
    run["phase"] = "selected";
}

void claim(Json& state, const Json& args, const Json& rules, std::int64_t now) {
    fields(args, {"floorId"});
    const auto id = key(args.at("floorId"));
    if (!section(section(state, "tower"), "pending").contains(id)) throw Error("REWARD_NOT_READY");
    auto& tower = state.at("tower");
    if (now < number(tower.at("lastAt"), 0, last_second)) throw Error("CLOCK_ROLLBACK");
    const auto& grant = tower.at("pending").at(id);
    const auto same = grant.at("startsAt") == tower.at("startsAt");
    const auto stars = grant.at("includesStars").get<bool>();
    if (same && !tower.at("floors").contains(id)) throw Error("INVALID_TOWER_STATE");
    economy::grant(state, grant.at("items"), rules);
    if (same && stars) tower.at("floors").at(id)["starClaimedAt"] = now;
    tower.at("pending").erase(id);
    tower["lastAt"] = now;
}
} // namespace

void validate(const Json& rules) {
    if (!rules.is_object()) throw Error("INVALID_RULES");
    if (!rules.contains("tower")) return;
    const auto& tower = section(rules, "tower");
    fields(tower, {"title", "startsAt", "endsAt", "cycleSeconds", "buffs", "floors"});
    text(tower.at("title"), 64);
    const auto start = number(tower.at("startsAt"), 0, UINT32_MAX - 1);
    number(tower.at("endsAt"), start + 1, UINT32_MAX);
    number(tower.at("cycleSeconds"), 3600, 366 * 86400);
    const auto& buffs = section(tower, "buffs");
    if (buffs.empty() || buffs.size() > 64) throw Error("INVALID_TOWER_BUFFS");
    for (const auto& [id, buff] : buffs.items()) {
        identifier(id);
        fields(buff, {"title", "effect", "percent"});
        text(buff.at("title"), 64);
        if (buff.at("effect") != "reduceHp" && buff.at("effect") != "reduceAttack") throw Error("INVALID_TOWER_EFFECT");
        number(buff.at("percent"), 1, 75);
    }
    const auto& floors = section(tower, "floors");
    if (floors.empty() || floors.size() > max_floors) throw Error("INVALID_TOWER_FLOORS");
    combat::validate(rules);
    for (std::size_t i = 1; i <= floors.size(); ++i) {
        const auto key = std::to_string(i);
        if (!floors.contains(key)) throw Error("INVALID_TOWER_FLOORS");
        check_floor(floors.at(key), buffs, rules);
    }
    if (freeze(tower, rules).dump().size() > 128 * 1024) throw Error("TOWER_TOO_LARGE");
}

Json catalog(const Json& rules) { return section(rules, "tower"); }

Json snapshot(const Json& state, const Json& rules, std::int64_t now) {
    if (now < 0 || now > last_second) throw Error("INVALID_TIME");
    const auto& prior = section(state, "tower");
    if (!prior.empty()) {
        if (now < number(prior.at("lastAt"), 0, last_second)) throw Error("CLOCK_ROLLBACK");
        if (now < number(prior.at("endsAt"), 1, UINT32_MAX)) return prior;
    }
    const auto& definition = section(rules, "tower");
    if (definition.empty() || now < definition.at("startsAt") || now >= definition.at("endsAt"))
        throw Error("TOWER_CLOSED");
    const auto anchor = number(definition.at("startsAt"), 0, UINT32_MAX);
    const auto duration = positive(definition.at("cycleSeconds"));
    const auto elapsed = (now - anchor) / duration;
    const auto start = anchor + elapsed * duration;
    if (!prior.empty() && start < prior.at("endsAt")) throw Error("TOWER_SCHEDULE_OVERLAP");
    const auto end = std::min(start + duration, number(definition.at("endsAt"), 1, UINT32_MAX));
    return {{"scheduleId", elapsed + 1}, {"startsAt", start}, {"endsAt", end},
            {"definition", freeze(definition, rules)}, {"floors", Json::object()},
            {"pending", section(prior, "pending")}};
}

bool apply(Json& state, std::string_view action, const Json& args, const Json& rules,
           std::int64_t now, bool admin, Signals& signals) {
    if (action != "tower.select" && action != "tower.enter" && action != "tower.buff" &&
        action != "tower.turn" && action != "tower.retreat" && action != "tower.claim") return false;
    if (now < 0 || now > last_second) throw Error("INVALID_TIME");
    try {
        if (action == "tower.claim") {
            claim(state, args, rules, now);
            return true;
        }
        // Keep an in-flight challenge finishable after removal, but disallow
        // opening or restarting another attempt on a retired schedule.
        if (action == "tower.select" || (action == "tower.enter" && args.contains("restart") && args.at("restart") == true)) {
            const auto& live = section(rules, "tower");
            if (live.empty() || now < live.at("startsAt") || now >= live.at("endsAt")) throw Error("TOWER_CLOSED");
        }
        auto next = snapshot(state, rules, now);
        Signals earned;
        if (action == "tower.select") {
            select(next, state, args);
        } else {
            if (!next.contains("active")) throw Error("NO_ACTIVE_TOWER");
            if (action == "tower.enter") enter(next, args);
            else if (action == "tower.buff") choose(next, args, now);
            else if (action == "tower.turn") turn(next, args, now, earned);
            else {
                fields(args, {}, {"reconfigure"});
                if (args.contains("reconfigure") && !args.at("reconfigure").is_boolean()) throw Error("INVALID_FIELDS");
                if (args.value("reconfigure", false)) next.erase("team");
                finish(next, "retreat", now);
            }
        }
        next["lastAt"] = now;
        state["tower"] = std::move(next);
        if (!admin) signals.insert(signals.end(), earned.begin(), earned.end());
        return true;
    } catch (const Json::exception&) {
        throw Error("INVALID_TOWER_STATE");
    }
}
} // namespace io::xiaohua::domain::tower
