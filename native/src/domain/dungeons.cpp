#include <io/xiaohua/domain/dungeons.hpp>
#include <io/xiaohua/domain/combat.hpp>
#include <io/xiaohua/domain/economy.hpp>
#include <io/xiaohua/domain/rule_data.hpp>

#include <algorithm>
#include <set>

namespace io::xiaohua::domain::dungeons {
namespace {
using rule_data::section;
using rule_data::fields;

Json rewards(const Json& definition, bool first) {
    auto items = section(definition, "rewards");
    if (first) {
        for (const auto& [id, n] : section(definition, "firstRewards").items()) {
            auto count = number(n, 1) + number(items.value(id, Json(0)));
            if (count > INT32_MAX) throw Error("STACK_LIMIT");
            items[id] = count;
        }
    }
    return items;
}

void validate_stages(const Json& def, const Json& encounters) {
    std::set<std::int32_t> points;
    const auto add_point = [&](const Json& point) {
        if (!points.insert(positive(point)).second) throw Error("DUPLICATE_DUNGEON_POINT");
    };
    if (def.contains("revive")) {
        const auto& revive = def.at("revive");
        fields(revive, {"pointId", "perPlayer", "hpPercent"});
        add_point(revive.at("pointId"));
        number(revive.at("perPlayer"), 1, 3);
        number(revive.at("hpPercent"), 1, 100);
    }
    if (!def.contains("nextStages")) return;
    const auto& stages = def.at("nextStages");
    if (!stages.is_array() || stages.empty() || stages.size() > 3) throw Error("INVALID_DUNGEON_STAGES");
    std::int64_t turns = 0;
    std::size_t bytes = 0;
    const auto include = [&](const Json& stage) {
        const auto key = std::to_string(positive(stage.at("encounterId")));
        if (!encounters.contains(key)) throw Error("UNKNOWN_ENCOUNTER");
        const auto& encounter = encounters.at(key);
        turns += number(encounter.at("turnLimit"), 1, 200);
        bytes += encounter.at("waves").dump().size();
    };
    include(def);
    for (const auto& stage : stages) {
        fields(stage, {"encounterId"}, {"revivePointId", "relayPointId"});
        include(stage);
        if (stage.contains("revivePointId")) {
            if (!def.contains("revive")) throw Error("INVALID_DUNGEON_REVIVE");
            add_point(stage.at("revivePointId"));
        }
        if (stage.contains("relayPointId")) {
            if (!stage.contains("revivePointId")) throw Error("INVALID_DUNGEON_RELAY");
            add_point(stage.at("relayPointId"));
        }
    }
    // The durable clear record stores at most 200 turns. Leave room for the
    // active wave, team, chat and combat log in the 256 KiB room document.
    if (turns > 200 || bytes > (128U << 10)) throw Error("INVALID_DUNGEON_STAGES");
}

void enter_stage(Json& room, const Json& stage) {
    for (auto& member : room.at("members")) member.erase("reviveBound");
    room.erase("revive");
    const auto& def = room.at("definition");
    const bool first = room.at("stageIndex") == 1;
    if (!def.contains("revive") || (!first && !stage.contains("revivePointId"))) return;
    auto revive = def.at("revive");
    if (!first) revive["pointId"] = stage.at("revivePointId");
    if (stage.contains("relayPointId")) revive["relayPointId"] = stage.at("relayPointId");
    revive["relayActive"] = !stage.contains("relayPointId");
    for (auto& member : room.at("members")) {
        member["reviveBound"] = false;
        if (first) member["revivesLeft"] = revive.at("perPlayer");
    }
    room["revive"] = std::move(revive);
}

Json& participant(Json& entries, std::string_view field, std::int32_t uid) {
    for (auto& entry : entries)
        if (entry.at(field) == uid) return entry;
    throw Error("INVALID_ROOM_STATE");
}
} // namespace

void validate(const Json& rules) {
    const auto& dungeons = section(rules, "dungeons");
    if (dungeons.size() > 512) throw Error("TOO_MANY_DUNGEONS");
    const auto& encounters = section(section(rules, "combat"), "encounters");
    for (const auto& [key, def] : dungeons.items()) {
        identifier(key);
        fields(def, {"name", "encounterId", "minPlayers", "maxPlayers", "turnSeconds"},
                    {"minLevel", "cooldownSeconds", "rewards", "firstRewards", "requiresStory", "sceneId", "pointId",
                     "revive", "nextStages"});
        text(def.at("name"), 64);
        if (def.contains("sceneId") || def.contains("pointId")) {
            if (!def.contains("sceneId") || !def.contains("pointId")) throw Error("INVALID_DUNGEON_ENTRY");
            const auto& scenes = section(section(rules, "world"), "scenes");
            const auto scene = std::to_string(positive(def.at("sceneId")));
            const auto point = std::to_string(positive(def.at("pointId")));
            if (!section(section(scenes, scene), "points").contains(point)) throw Error("UNKNOWN_DUNGEON_ENTRY");
        }
        if (!encounters.contains(std::to_string(positive(def.at("encounterId"))))) throw Error("UNKNOWN_ENCOUNTER");
        validate_stages(def, encounters);
        const auto min = number(def.at("minPlayers"), 1, 4);
        number(def.at("maxPlayers"), min, 4);
        number(def.at("turnSeconds"), 5, 300);
        number(def.value("minLevel", Json(1)), 1, 255);
        number(def.value("cooldownSeconds", Json(0)), 0, 604800);
        if (def.contains("requiresStory") &&
            !section(rules, "stories").contains(std::to_string(positive(def.at("requiresStory")))))
            throw Error("UNKNOWN_STORY");
        for (const auto* field : {"rewards", "firstRewards"})
            if (def.contains(field)) economy::validate_bundle(def.at(field), rules);
        economy::validate_bundle(rewards(def, true), rules, true);
    }
}

Json catalog(const Json& rules) {
    auto result = section(rules, "dungeons");
    const auto& encounters = section(section(rules, "combat"), "encounters");
    for (auto& def : result) {
        if (!def.contains("nextStages")) continue;
        const auto& first = encounters.at(std::to_string(positive(def.at("encounterId"))));
        int level = std::max(def.value("minLevel", 1), first.value("minLevel", 1));
        for (const auto& stage : def.at("nextStages")) {
            const auto& encounter = encounters.at(std::to_string(positive(stage.at("encounterId"))));
            level = std::max(level, encounter.value("minLevel", 1));
        }
        if (level > 1) def["minLevel"] = level;
    }
    return result;
}

void prepare_run(Json& room, const Json& catalog) {
    auto& def = room.at("definition");
    if (!def.contains("nextStages") && !def.contains("revive")) return;
    room["stageIndex"] = 1;
    room["stageCount"] = 1;
    room["totalTurns"] = 0;
    if (def.contains("nextStages")) {
        const auto& encounters = catalog.at("combat").at("encounters");
        room["stageCount"] = 1 + def.at("nextStages").size();
        for (auto& stage : def.at("nextStages")) {
            const auto& encounter = encounters.at(std::to_string(positive(stage.at("encounterId"))));
            stage["turnLimit"] = encounter.at("turnLimit");
            stage["waves"] = encounter.at("waves");
        }
    }
    enter_stage(room, def);
}

bool advance_stage(Json& room, std::int64_t now) {
    if (!room.contains("stageIndex") || room.at("stageIndex") == room.at("stageCount")) return false;
    const auto index = positive(room.at("stageIndex"));
    const auto& stage = room.at("definition").at("nextStages").at(index - 1);
    // Keep the frozen fighters, including their equipment stats. Only combat
    // health and skill timers reset, never the run-wide rescue counters.
    auto team = room.at("fight").at("members");
    for (auto& fighter : team) {
        fighter["hp"] = fighter.at("maxHp");
        for (auto& timer : fighter.at("cooldowns")) timer = 0;
    }
    room["fight"] = combat::party_start(stage, positive(stage.at("encounterId")), team, now);
    room["stageIndex"] = index + 1;
    enter_stage(room, stage);
    return true;
}

void rescue_window(Json& room, std::int64_t now) {
    const auto& fight = room.at("fight");
    if (!room.contains("revive") || fight.at("turn") >= fight.at("turnLimit")) return;
    for (const auto& member : room.at("members")) {
        if (member.at("reviveBound") == true && member.at("revivesLeft") > 0) {
            room["rescueUntil"] = now + positive(room.at("definition").at("turnSeconds"));
            return;
        }
    }
}

void checkpoint(Json& room, std::int32_t uid, std::string_view action, const Json& args, std::int64_t now) {
    auto& member = participant(room.at("members"), "uid", uid);
    const bool rescue = room.at("phase") == "defeat" && room.contains("rescueUntil");
    if (room.at("phase") != "active" && !(rescue && action == "revive")) throw Error("INVALID_ROOM_PHASE");
    if (!room.contains("revive")) throw Error("REVIVE_UNAVAILABLE");
    auto& point = room.at("revive");
    auto& fighter = participant(room.at("fight").at("members"), "avatarId", uid);
    if (action == "relay" || action == "bindRevive") {
        fields(args, {"pointId"});
        const auto id = positive(args.at("pointId"));
        if (fighter.at("hp") == 0) throw Error("PLAYER_DOWN");
        if (action == "relay") {
            if (!point.contains("relayPointId") || point.at("relayPointId") != id) throw Error("RELAY_POINT_MISMATCH");
            if (point.at("relayActive") == true) throw Error("RELAY_ALREADY_ACTIVE");
            point["relayActive"] = true;
            return;
        }
        if (point.at("pointId") != id) throw Error("REVIVE_POINT_MISMATCH");
        if (point.at("relayActive") != true) throw Error("RELAY_REQUIRED");
        if (member.at("reviveBound") == true) throw Error("REVIVE_ALREADY_BOUND");
        if (member.at("revivesLeft") == 0) throw Error("REVIVE_EXHAUSTED");
        member["reviveBound"] = true;
        return;
    }
    if (action != "revive") throw Error("UNKNOWN_ROOM_ACTION");
    fields(args, {});
    if (fighter.at("hp") != 0) throw Error("PLAYER_NOT_DOWN");
    if (member.at("reviveBound") != true) throw Error("REVIVE_NOT_BOUND");
    if (member.at("revivesLeft") == 0) throw Error("REVIVE_EXHAUSTED");
    if (rescue && now >= number(room.at("rescueUntil"), 1, 253402300799)) throw Error("RESCUE_EXPIRED");
    const auto hp = number(fighter.at("maxHp"), 1) * number(point.at("hpPercent"), 1, 100);
    fighter["hp"] = (hp + 99) / 100;
    room.at("fight")["updatedAt"] = now;
    member["revivesLeft"] = number(member.at("revivesLeft"), 1, 3) - 1;
    if (rescue) {
        room["phase"] = "active";
        room.erase("rescueUntil");
        room["turnUid"] = uid;
        room["turnDeadline"] = now + positive(room.at("definition").at("turnSeconds"));
    }
}

void reset_run(Json& room) {
    for (const auto field : {"stageIndex", "stageCount", "totalTurns", "revive", "rescueUntil"}) room.erase(field);
    for (auto& member : room.at("members")) {
        member.erase("reviveBound");
        member.erase("revivesLeft");
    }
}

void eligible(const Json& state, std::int32_t dungeon, const Json& definition, std::int64_t now) {
    auto key = std::to_string(dungeon);
    if (number(state.at("profile").at("level"), 1, 255) < number(definition.value("minLevel", Json(1)), 1, 255))
        throw Error("LEVEL_REQUIRED");
    if (definition.contains("requiresStory")) {
        const auto prerequisite = std::to_string(positive(definition.at("requiresStory")));
        if (!section(section(state, "stories"), prerequisite).contains("completedAt"))
            throw Error("STORY_REQUIRED");
    }
    const auto& history = section(state, "dungeons");
    if (!history.contains(key) && history.size() >= 512) throw Error("HISTORY_FULL");
    const auto& record = section(history, key);
    if (record.contains("pendingRewards")) throw Error("DUNGEON_CLAIM_REQUIRED");
    if (now < number(record.value("availableAt", Json(0)), 0, 253402300799))
        throw Error("DUNGEON_COOLDOWN");
}

void settle(Json& state, std::int32_t dungeon, const Json& definition, std::int64_t room_id,
            std::int64_t attempt, std::int32_t turns, const Json& rules, std::int64_t now) {
    if (room_id <= 0 || attempt <= 0 || turns < 1 || turns > 200 || now < 0 || now > 253401696000)
        throw Error("INVALID_ROOM_STATE");
    eligible(state, dungeon, definition, now);
    auto key = std::to_string(dungeon);
    auto record = section(section(state, "dungeons"), key);
    if (record.contains("roomId") && record.at("roomId") == room_id &&
        number(record.at("attempt"), 1, INT64_MAX) >= attempt) throw Error("DUNGEON_ALREADY_SETTLED");
    auto clears = number(record.value("clears", Json(0)), 0, INT32_MAX - 1);
    const auto items = rewards(definition, !clears);
    try {
        economy::grant(state, items, rules);
    } catch (const Error& e) {
        const std::string_view code = e.what();
        if (code != "INVENTORY_FULL" && code != "STACK_LIMIT") throw;
        record["pendingRewards"] = items;
    }
    record["clears"] = clears + 1;
    record["roomId"] = room_id;
    record["attempt"] = attempt;
    record["bestTurns"] = std::min(turns, positive(record.value("bestTurns", Json(turns))));
    record["clearedAt"] = now;
    record["availableAt"] = now + number(definition.value("cooldownSeconds", Json(0)), 0, 604800);
    state["dungeons"][key] = std::move(record);
}

bool apply(Json& state, std::string_view action, const Json& args, const Json& rules) {
    if (action != "dungeon.claim") return false;
    fields(args, {"dungeonId"});
    const auto key = std::to_string(positive(args.at("dungeonId")));
    const auto& record = section(section(state, "dungeons"), key);
    if (!record.contains("pendingRewards")) throw Error("REWARD_NOT_READY");
    positive(record.at("clears"));
    economy::grant(state, record.at("pendingRewards"), rules);
    state.at("dungeons").at(key).erase("pendingRewards");
    return true;
}
} // namespace io::xiaohua::domain::dungeons
