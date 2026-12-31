#include <io/xiaohua/domain/combat.hpp>
#include "intent.hpp"
#include <io/xiaohua/domain/economy.hpp>
#include <io/xiaohua/domain/gear.hpp>
#include <io/xiaohua/domain/training.hpp>
#include <io/xiaohua/domain/rule_data.hpp>

#include <algorithm>
#include <map>
#include <set>
#include <utility>

namespace io::xiaohua::domain::combat {
namespace {
using rule_data::fields;
using rule_data::section;
constexpr std::int64_t max_time = 253402300799;
constexpr std::int64_t max_turns = 200;
constexpr std::size_t max_encounters = 512;
constexpr std::size_t max_waves = 8;
constexpr std::size_t max_enemies = 6;
constexpr std::size_t max_log = 32;
constexpr std::int64_t max_gear = 4096 * 255;

void check_time(std::int64_t now) {
    if (now < 0 || now > max_time) throw Error("INVALID_TIME");
}

void check_list(const Json& list, std::size_t limit) {
    if (!list.is_array() || list.empty() || list.size() > limit) throw Error("INVALID_COMBAT_LIST");
}

void check_waves(const Json& waves) {
    check_list(waves, max_waves);
    for (const auto& wave : waves) {
        check_list(wave, max_enemies);
        for (const auto& enemy : wave) {
            fields(enemy, {"name", "hp", "attack"}, {"defense", "chargeEvery", "pattern"});
            intent::validate(enemy);
            text(enemy.at("name"), 32);
            number(enemy.at("hp"), 1, 10000000);
            number(enemy.at("attack"), 1, 1000000);
            if (enemy.contains("defense")) number(enemy.at("defense"), 0, 1000000);
            if (enemy.contains("chargeEvery")) number(enemy.at("chargeEvery"), 2, max_turns);
        }
    }
}

// Both portions of a first win must be deliverable in one grant, including
// when the same item occurs in both portions.
Json loot(const Json& encounter, bool first) {
    auto items = section(encounter, "rewards");
    if (first) {
        for (const auto& [id, amount] : section(encounter, "firstRewards").items()) {
            auto total = number(amount, 1);
            if (items.contains(id)) total += positive(items.at(id));
            if (total > INT32_MAX) throw Error("STACK_LIMIT");
            items[id] = total;
        }
    }
    return items;
}

Json enemies_for(const Json& wave) {
    Json result = Json::array();
    for (const auto& enemy : wave) {
        result.push_back({{"name", enemy.at("name")}, {"hp", enemy.at("hp")}, {"maxHp", enemy.at("hp")},
                          {"attack", enemy.at("attack")}, {"defense", enemy.value("defense", 0)},
                          {"chargeEvery", enemy.value("chargeEvery", 0)}, {"burn", 0}});
    }
    return result;
}

// Aggregate only earned increments. A level-one skill and a plain item carry
// no bonus. These caps are per participant, independent of bag or team size.
struct Growth {
    static constexpr std::int64_t max_skills = 32;
    static constexpr std::int64_t max_talents = 16;
    std::int64_t promotion = 0, refinement = 0, skills = 0, talents = 0;

    void equip(const Json& metadata) {
        const auto ranks = gear::ranks(metadata);
        promotion = std::min(gear::max_rank, promotion + ranks.promotion);
        refinement = std::min(gear::max_rank, refinement + ranks.refinement);
    }

    void learn(const Json& avatar) {
        const auto& learned = section(avatar, "skillLevelMap");
        if (learned.size() > training::max_skills) throw Error("INVALID_TRAINING_HISTORY");
        for (const auto& [id, rank] : learned.items()) {
            identifier(id);
            skills = std::min(max_skills, skills + number(rank, 1, 255) - 1);
        }
        if (!avatar.contains("talentIdList")) return;
        const auto& list = avatar.at("talentIdList");
        if (!list.is_array() || list.size() > training::max_talents) throw Error("INVALID_TRAINING_HISTORY");
        std::set<std::int32_t> seen;
        for (const auto& id : list) {
            if (!seen.insert(positive(id)).second) throw Error("INVALID_TRAINING_HISTORY");
        }
        talents = std::min(max_talents, static_cast<std::int64_t>(seen.size()));
    }

    static Growth snapshot(const Json& member) {
        if (!member.contains("growth")) return {};
        const auto& value = member.at("growth");
        fields(value, {"promotion", "refinement", "skills", "talents"});
        const auto rank_limit = member.at("gear") == 0 ? 0 : gear::max_rank;
        return {number(value.at("promotion"), 0, rank_limit), number(value.at("refinement"), 0, rank_limit),
                number(value.at("skills"), 0, max_skills), number(value.at("talents"), 0, max_talents)};
    }
};

Json member_for(std::int32_t avatar, std::int64_t level, std::int64_t gear, const Growth& growth) {
    const auto hp = 100 + 8 * (level - 1) + 3 * gear + 4 * growth.promotion + 6 * growth.talents;
    const auto attack = 18 + 2 * (level - 1) + gear + growth.promotion + 2 * growth.refinement + growth.skills;
    const auto defense = (level - 1) / 2 + gear / 2 + growth.promotion + growth.talents;
    Json member{{"avatarId", avatar}, {"level", level}, {"gear", gear}, {"hp", hp}, {"maxHp", hp},
                {"attack", attack}, {"defense", defense}, {"cooldowns", {{"flare", 0}, {"mend", 0}}}};
    if (growth.promotion || growth.refinement || growth.skills || growth.talents)
        member["growth"] = {{"promotion", growth.promotion}, {"refinement", growth.refinement},
                            {"skills", growth.skills}, {"talents", growth.talents}};
    return member;
}

Json make_team(const Json& state, const Json& args) {
    const auto& world = section(state, "world");
    const auto& avatars = section(world, "avatars");
    Json ids;
    if (args.contains("avatarId")) {
        ids = Json::array({positive(args.at("avatarId"))});
    } else {
        if (!world.contains("activeTeamId")) throw Error("EMPTY_TEAM");
        const auto key = std::to_string(number(world.at("activeTeamId"), 1, 20));
        const auto& team = section(section(world, "teams"), key);
        if (!team.contains("avatarIds")) throw Error("EMPTY_TEAM");
        check_list(team.at("avatarIds"), 4);
        ids = team.at("avatarIds");
    }

    std::map<std::int32_t, std::int64_t> gear;
    std::map<std::int32_t, Growth> growth;
    std::set<std::pair<std::int32_t, std::int32_t>> slots;
    const auto& items = section(section(state, "equipment"), "items");
    const auto& metadata = section(section(state, "gear"), "items");
    if (items.size() > 4096 || metadata.size() > 4096) throw Error("INVALID_EQUIPMENT");
    for (const auto& [instance, item] : items.items()) {
        const auto owner = static_cast<std::int32_t>(number(item.at("avatarId")));
        if (owner == 0) continue;
        if (!slots.emplace(owner, positive(item.at("slot"))).second) throw Error("DUPLICATE_EQUIPMENT_SLOT");
        gear[owner] += number(item.at("level"), 1, 255);
        if (metadata.contains(instance)) {
            identifier(instance);
            growth[owner].equip(metadata.at(instance));
        }
    }
    Json members = Json::array();
    std::set<std::int32_t> seen;
    for (const auto& value : ids) {
        const auto id = positive(value);
        if (!seen.insert(id).second) throw Error("DUPLICATE_AVATAR");
        const auto it = avatars.find(std::to_string(id));
        if (it == avatars.end() || !it->is_object()) throw Error("AVATAR_NOT_OWNED");
        const auto level = it->contains("level") ? number(it->at("level"), 1, 255) : 1;
        auto& bonus = growth[id];
        bonus.learn(*it);
        members.push_back(member_for(id, level, gear[id], bonus));
    }
    return members;
}

bool alive(const Json& unit) { return number(unit.at("hp")) > 0; }

// Check integer types explicitly. JSON equality alone treats 1 and 1.0 as equal.
void check_stats(const Json& unit, const Json& expected) {
    number(unit.at("hp"), 0, positive(expected.at("maxHp")));
    for (auto key : {"maxHp", "attack", "defense"}) {
        if (number(unit.at(key)) != number(expected.at(key))) throw Error("INVALID_COMBAT_STATE");
    }
}

void check_active(const Json& fight, std::int64_t now) {
    fields(fight, {"encounterId", "turn", "wave", "turnLimit", "members", "enemies", "waves",
                   "rewards", "startedAt", "updatedAt", "log"});
    positive(fight.at("encounterId"));
    const auto start = number(fight.at("startedAt"), 0, max_time);
    if (now < number(fight.at("updatedAt"), start, max_time)) throw Error("CLOCK_ROLLBACK");
    const auto& waves = fight.at("waves");
    check_waves(waves);
    const auto limit = number(fight.at("turnLimit"), waves.size(), max_turns);
    const auto turn = number(fight.at("turn"), 0, limit - 1);
    const auto wave = number(fight.at("wave"), 1, std::min<std::int64_t>(waves.size(), turn + 1));
    // Economy limits may have changed during a restart. Check the shape here
    // and enforce the current inventory capacity at delivery time.
    economy::validate_bundle(fight.at("rewards"), Json::object(), true);
    const auto& members = fight.at("members");
    check_list(members, 4);
    std::set<std::int32_t> ids;
    for (const auto& member : members) {
        fields(member, {"avatarId", "hp", "maxHp", "level", "gear", "attack", "defense", "cooldowns"},
               {"growth"});
        const auto id = positive(member.at("avatarId"));
        if (!ids.insert(id).second) throw Error("DUPLICATE_AVATAR");
        check_stats(member, member_for(id, number(member.at("level"), 1, 255),
                                       number(member.at("gear"), 0, max_gear), Growth::snapshot(member)));
        const auto& cooldowns = member.at("cooldowns");
        fields(cooldowns, {"flare", "mend"});
        number(cooldowns.at("flare"), 0, 2);
        number(cooldowns.at("mend"), 0, 3);
        if (turn == 0 && (member.at("hp") != member.at("maxHp") ||
                          cooldowns.at("flare") != 0 || cooldowns.at("mend") != 0))
            throw Error("INVALID_COMBAT_STATE");
    }
    const auto& enemies = fight.at("enemies");
    const auto expected = enemies_for(waves.at(wave - 1));
    if (!enemies.is_array() || enemies.size() != expected.size()) throw Error("INVALID_COMBAT_STATE");
    for (std::size_t i = 0; i < enemies.size(); ++i) {
        const auto& enemy = enemies.at(i);
        const auto& base = expected.at(i);
        fields(enemy, {"name", "hp", "maxHp", "attack", "defense", "chargeEvery", "burn"}, {"intent"});
        intent::verify(fight, i);
        check_stats(enemy, base);
        number(enemy.at("burn"), 0, 1);
        if (enemy.at("name") != base.at("name") || number(enemy.at("chargeEvery")) != number(base.at("chargeEvery")))
            throw Error("INVALID_COMBAT_STATE");
        if (turn == 0 && (number(enemy.at("burn")) || enemy.at("hp") != base.at("hp")))
            throw Error("INVALID_COMBAT_STATE");
    }
    if (std::none_of(members.begin(), members.end(), alive) || std::none_of(enemies.begin(), enemies.end(), alive))
        throw Error("INVALID_COMBAT_STATE");
    const auto& log = fight.at("log");
    if (!log.is_array() || log.size() > max_log) throw Error("INVALID_COMBAT_STATE");
    for (const auto& entry : log) {
        fields(entry, {"turn", "wave", "kind", "avatarId", "enemy", "amount"});
        number(entry.at("turn"), 1, turn);
        number(entry.at("wave"), 1, wave);
        text(entry.at("kind"), 8);
        number(entry.at("avatarId"));
        number(entry.at("enemy"), 0, max_enemies);
        number(entry.at("amount"));
    }
}

Json make_fight(const Json& encounter, std::int32_t id, Json members, Json rewards, std::int64_t now) {
    const auto& waves = encounter.at("waves");
    check_waves(waves);
    Json fight{{"encounterId", id}, {"turn", 0}, {"wave", 1}, {"turnLimit", encounter.at("turnLimit")},
            {"startedAt", now}, {"updatedAt", now}, {"members", std::move(members)},
            {"waves", waves}, {"enemies", enemies_for(waves.front())},
            {"rewards", std::move(rewards)}, {"log", Json::array()}};
    intent::announce(fight);
    return fight;
}

void start(Json& combat, const Json& state, const Json& args, const Json& rules, std::int64_t now) {
    fields(args, {"encounterId"}, {"avatarId"});
    if (combat.contains("active")) throw Error("COMBAT_ACTIVE");
    const auto id = positive(args.at("encounterId"));
    const auto key = std::to_string(id);
    const auto& encounters = section(section(rules, "combat"), "encounters");
    if (!encounters.contains(key)) throw Error("UNKNOWN_ENCOUNTER");
    const auto& encounter = encounters.at(key);
    if (number(state.at("profile").at("level"), 1, 255) < encounter.value("minLevel", 1))
        throw Error("LEVEL_REQUIRED");
    const auto& records = section(combat, "records");
    if (!records.contains(key) && records.size() >= max_encounters) throw Error("HISTORY_FULL");
    const auto& record = section(records, key);
    if (record.contains("pendingRewards")) throw Error("COMBAT_CLAIM_REQUIRED");
    const bool first = record.empty() || number(record.at("wins")) == 0;
    combat["active"] = make_fight(encounter, id, make_team(state, args), loot(encounter, first), now);
}

void log_event(Json& fight, std::string_view kind, std::int32_t avatar, std::size_t enemy, std::int64_t amount) {
    auto& log = fight.at("log");
    if (log.size() == max_log) log.erase(log.begin());
    log.push_back({{"turn", fight.at("turn")}, {"wave", fight.at("wave")}, {"kind", kind},
                   {"avatarId", avatar}, {"enemy", enemy}, {"amount", amount}});
}

std::int64_t damage(Json& unit, std::int64_t power) {
    const auto hp = number(unit.at("hp"));
    const auto loss = std::min(hp, std::max<std::int64_t>(1, power));
    unit.at("hp") = hp - loss;
    return loss;
}

Json& choose_actor(Json& members, const Json& args) {
    const auto requested = args.contains("avatarId") ? positive(args.at("avatarId")) : 0;
    for (auto& member : members) {
        if (alive(member) && (!requested || member.at("avatarId") == requested)) return member;
    }
    throw Error("INVALID_COMBAT_ACTOR");
}

std::size_t choose_enemy(const Json& enemies, const Json& args) {
    if (args.contains("target")) {
        const auto index = number(args.at("target"), 1, enemies.size()) - 1;
        if (!alive(enemies.at(index))) throw Error("INVALID_COMBAT_TARGET");
        return index;
    }
    return std::find_if(enemies.begin(), enemies.end(), alive) - enemies.begin();
}

void act(Json& fight, Json& actor, std::size_t target, const std::string& skill, Tempo tempo) {
    auto& members = fight.at("members");
    auto& enemies = fight.at("enemies");
    auto& cooldowns = actor.at("cooldowns");
    if (cooldowns.contains(skill) && number(cooldowns.at(skill)) > 0) throw Error("SKILL_COOLDOWN");
    for (auto& member : members) {
        for (auto& counter : member.at("cooldowns")) {
            if (number(counter) > 0) counter = number(counter) - 1;
        }
    }
    const auto avatar = positive(actor.at("avatarId"));
    const auto power = number(actor.at("attack"));
    if (skill == "guard") {
        log_event(fight, skill, avatar, 0, 0);
        for (std::size_t i = 0; i < enemies.size(); ++i) {
            auto& enemy = enemies.at(i);
            if (alive(enemy) && intent::kind(enemy) == "slam")
                log_event(fight, "parry", avatar, i + 1, damage(enemy, power / 2));
        }
    } else if (skill == "mend") {
        for (auto& member : members) {
            if (!alive(member)) continue;
            const auto hp = number(member.at("hp"));
            const auto restored = std::min(power, number(member.at("maxHp")) - hp);
            member.at("hp") = hp + restored;
            log_event(fight, skill, positive(member.at("avatarId")), 0, restored);
        }
        cooldowns.at("mend") = 3;
    } else {
        auto& enemy = enemies.at(target);
        const auto hit = skill == "flare" ? power * 3 / 2 : power;
        const auto raw = hit - number(enemy.at("defense"));
        auto impact = tempo == Tempo::exposed ? raw * 3 / 2 : raw;
        if (intent::kind(enemy) == "shell" && skill != "basic") impact /= 4;
        log_event(fight, skill, avatar, target + 1, damage(enemy, impact));
        if (skill == "flare") {
            if (alive(enemy)) enemy.at("burn") = 2;
            cooldowns.at("flare") = 2;
        }
    }
    for (std::size_t i = 0; i < enemies.size(); ++i) {
        auto& enemy = enemies.at(i);
        const auto burn = number(enemy.at("burn"));
        if (!burn) continue;
        if (!alive(enemy)) {
            enemy.at("burn") = 0;
            continue;
        }
        enemy.at("burn") = burn - 1;
        log_event(fight, "burn", 0, i + 1, damage(enemy, 4));
        if (!alive(enemy)) enemy.at("burn") = 0;
    }
}

// The intent announced before the player's action stays in force even when
// the hit crosses an HP threshold. Only the next turn can use the new phase.
void counterattack(Json& fight, Json& actor, std::size_t target, std::string_view skill, Tempo tempo) {
    auto& enemies = fight.at("enemies");
    auto& members = fight.at("members");
    const auto turn = positive(fight.at("turn"));
    for (std::size_t i = 0; i < enemies.size(); ++i) {
        auto& enemy = enemies.at(i);
        if (!alive(enemy)) continue;
        const auto first = std::find_if(members.begin(), members.end(), alive);
        if (first == members.end()) break;
        const auto move = intent::kind(enemy);
        if (move == "slam" && skill == "guard") continue; // Parried during act().
        if ((move == "sweep" && skill == "flare" && i == target) ||
            (move == "shell" && skill == "basic" && i == target) ||
            (move == "siphon" && skill == "mend")) {
            log_event(fight, "stop", positive(actor.at("avatarId")), i + 1, 0);
            continue;
        }

        const auto every = number(enemy.at("chargeEvery"));
        const bool charge = every && turn % every == 0;
        const auto power = number(enemy.at("attack")) * ((charge || move == "slam") ? 2 : 1);
        auto strike = [&](Json& victim) {
            auto hit = power - number(victim.at("defense"));
            if (skill == "guard" && &victim == &actor) hit /= 2;
            if (tempo == Tempo::pressure) hit = hit * 3 / 2;
            if (tempo == Tempo::exposed) hit = hit * 3 / 4;
            const auto loss = damage(victim, hit);
            const auto kind = !move.empty() ? move : (charge ? "charge" : "counter");
            log_event(fight, kind, positive(victim.at("avatarId")), i + 1, loss);
            return loss;
        };
        if (move == "sweep") {
            for (auto& member : members) if (alive(member)) strike(member);
        } else if (move == "siphon") {
            const auto loss = strike(intent::weakest(members));
            const auto hp = number(enemy.at("hp"));
            const auto gain = std::min(loss, number(enemy.at("maxHp")) - hp);
            enemy.at("hp") = hp + gain;
            if (gain) log_event(fight, "restore", 0, i + 1, gain);
        } else {
            strike(alive(actor) ? actor : *first);
        }
    }
}

std::string_view advance(Json& fight, const Json& args, std::int64_t now, Tempo tempo = Tempo::normal) {
    fields(args, {"skill"}, {"avatarId", "target"});
    const auto skill = text(args.at("skill"), 16);
    if (skill != "basic" && skill != "flare" && skill != "guard" && skill != "mend")
        throw Error("UNKNOWN_COMBAT_SKILL");
    if ((skill == "mend" || skill == "guard") && args.contains("target")) throw Error("INVALID_COMBAT_TARGET");
    auto& members = fight.at("members");
    auto& actor = choose_actor(members, args);
    fight.at("turn") = number(fight.at("turn")) + 1;
    fight.at("updatedAt") = now;
    auto& enemies = fight.at("enemies");
    const auto target = skill == "basic" || skill == "flare" ? choose_enemy(enemies, args) : enemies.size();
    act(fight, actor, target, skill, tempo);
    auto terminal = [&](std::string_view result) {
        for (auto& enemy : enemies) enemy.erase("intent");
        return result;
    };
    if (std::none_of(enemies.begin(), enemies.end(), alive)) {
        const auto wave = static_cast<std::size_t>(positive(fight.at("wave")));
        const auto& waves = fight.at("waves");
        if (wave == waves.size()) return terminal("win");
        if (fight.at("turn") == fight.at("turnLimit")) return terminal("defeat");
        enemies = enemies_for(waves.at(wave));
        fight.at("wave") = wave + 1;
    } else {
        counterattack(fight, actor, target, skill, tempo);
        if (std::none_of(members.begin(), members.end(), alive) || fight.at("turn") == fight.at("turnLimit"))
            return terminal("defeat");
    }
    intent::announce(fight);
    return {};
}

void claim(Json& state, Json& combat, const Json& args, const Json& rules) {
    fields(args, {"encounterId"});
    const auto key = std::to_string(positive(args.at("encounterId")));
    const auto& record = section(section(combat, "records"), key);
    if (!record.contains("pendingRewards")) throw Error("REWARD_NOT_READY");
    positive(record.at("wins"));
    economy::grant(state, record.at("pendingRewards"), rules);
    combat.at("records").at(key).erase("pendingRewards");
}

void finish(Json& state, Json& combat, std::string_view result, const Json& rules,
            std::int64_t now, Signals& signals) {
    const auto& fight = combat.at("active");
    const auto id = positive(fight.at("encounterId"));
    const auto key = std::to_string(id);
    const auto turn = number(fight.at("turn"));
    combat["last"] = {{"encounterId", id}, {"result", result}, {"turn", turn}, {"wave", fight.at("wave")},
                      {"startedAt", fight.at("startedAt")}, {"endedAt", now}, {"log", fight.at("log")}};
    if (result != "retreat") {
        const auto& records = section(combat, "records");
        if (!records.contains(key)) {
            if (records.size() >= max_encounters) throw Error("HISTORY_FULL");
            combat["records"][key] = {{"wins", 0}, {"defeats", 0}};
        }
        auto& record = combat.at("records").at(key);
        if (record.contains("pendingRewards")) throw Error("COMBAT_CLAIM_REQUIRED");
        auto& count = record.at(result == "win" ? "wins" : "defeats");
        count = std::min<std::int64_t>(INT32_MAX, number(count) + 1);
        if (result == "win") {
            if (!record.contains("bestTurns") || turn < positive(record.at("bestTurns"))) record["bestTurns"] = turn;
            const auto& rewards = fight.at("rewards");
            combat.at("last")["rewards"] = rewards;
            // Preserve the identities in the frozen waves. A rule change
            // during a fight cannot grant credit for a replacement enemy.
            Json defeated = Json::array();
            for (const auto& wave : fight.at("waves")) {
                auto names = Json::array();
                for (const auto& enemy : wave) names.push_back(enemy.at("name"));
                defeated.push_back(std::move(names));
            }
            combat.at("last")["defeatedNames"] = std::move(defeated);
            try {
                economy::grant(state, rewards, rules);
            } catch (const Error& error) {
                const std::string_view code = error.what();
                if (code != "INVENTORY_FULL" && code != "STACK_LIMIT") throw;
                record["pendingRewards"] = rewards;
            }
        }
        signals.push_back({result == "win" ? "combat.win" : "combat.defeat", id});
    }
    combat.erase("active");
}
} // namespace

void validate(const Json& rules) {
    if (!rules.is_object()) throw Error("INVALID_RULES");
    if (!rules.contains("combat")) return;
    const auto& config = rules.at("combat");
    fields(config, {"encounters"});
    const auto& encounters = section(config, "encounters");
    if (encounters.empty() || encounters.size() > max_encounters) throw Error("INVALID_ENCOUNTERS");
    for (const auto& [id, encounter] : encounters.items()) {
        identifier(id);
        fields(encounter, {"name", "turnLimit", "waves"}, {"minLevel", "rewards", "firstRewards"});
        text(encounter.at("name"), 48);
        const auto& waves = encounter.at("waves");
        check_waves(waves);
        number(encounter.at("turnLimit"), waves.size(), max_turns);
        if (encounter.contains("minLevel")) number(encounter.at("minLevel"), 1, 255);
        for (auto key : {"rewards", "firstRewards"}) {
            if (encounter.contains(key)) economy::validate_bundle(encounter.at(key), rules);
        }
        economy::validate_bundle(loot(encounter, true), rules, true);
    }
}

Json catalog(const Json& rules) { return section(rules, "combat"); }

Json party_member(const Json& player, std::int32_t uid, std::int32_t avatar_id) {
    if (uid < 1 || avatar_id < 1) throw Error("INVALID_ID");
    try {
        auto team = make_team(player, {{"avatarId", avatar_id}});
        auto& member = team.front();
        member.at("avatarId") = uid;
        return std::move(member);
    } catch (const Json::exception&) {
        throw Error("INVALID_COMBAT_STATE");
    }
}

Json party_start(const Json& encounter, std::int32_t encounter_id, const Json& members, std::int64_t now) {
    check_time(now);
    check_list(members, 4);
    try {
        auto fight = make_fight(encounter, encounter_id, members, Json::object(), now);
        check_active(fight, now);
        return fight;
    } catch (const Json::exception&) {
        throw Error("INVALID_COMBAT_STATE");
    }
}

std::string_view party_turn(Json& fight, std::int32_t uid, const Json& args, std::int64_t now, Tempo tempo) {
    check_time(now);
    fields(args, {"skill"}, {"target"});
    try {
        check_active(fight, now);
        auto command = args;
        command["avatarId"] = uid;
        auto next = fight;
        const auto result = advance(next, command, now, tempo);
        fight.swap(next);
        return result;
    } catch (const Json::exception&) {
        throw Error("INVALID_COMBAT_STATE");
    }
}

bool apply(Json& state, std::string_view action, const Json& args, const Json& rules,
           std::int64_t now, bool /*admin*/, Signals& signals) {
    if (action != "combat.start" && action != "combat.turn" &&
        action != "combat.retreat" && action != "combat.claim") return false;
    check_time(now);
    if (!state.is_object()) throw Error("INVALID_COMBAT_STATE");
    try {
        // Stage the combat section so an invalid target or a failed settlement
        // cannot advance the turn or spend a cooldown. Grants are atomic.
        auto combat = section(state, "combat");
        fields(combat, {}, {"active", "last", "records"});
        if (section(combat, "records").size() > max_encounters) throw Error("INVALID_COMBAT_STATE");
        if (action == "combat.start") {
            start(combat, state, args, rules, now);
        } else if (action == "combat.claim") {
            claim(state, combat, args, rules);
        } else {
            if (!combat.contains("active")) throw Error("NO_ACTIVE_COMBAT");
            auto& fight = combat.at("active");
            check_active(fight, now);
            std::string_view result = "retreat";
            if (action == "combat.turn") result = advance(fight, args, now);
            else fields(args, {});
            if (!result.empty()) finish(state, combat, result, rules, now, signals);
        }
        state["combat"] = std::move(combat);
    } catch (const Json::exception&) {
        throw Error("INVALID_COMBAT_STATE");
    }
    return true;
}
} // namespace io::xiaohua::domain::combat
