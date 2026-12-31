#include <io/xiaohua/domain/dungeons.hpp>
#include <io/xiaohua/domain/economy.hpp>
#include <io/xiaohua/domain/rule_data.hpp>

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
} // namespace

void validate(const Json& rules) {
    const auto& dungeons = section(rules, "dungeons");
    if (dungeons.size() > 512) throw Error("TOO_MANY_DUNGEONS");
    const auto& encounters = section(section(rules, "combat"), "encounters");
    for (const auto& [key, def] : dungeons.items()) {
        identifier(key);
        fields(def, {"name", "encounterId", "minPlayers", "maxPlayers", "turnSeconds"},
                    {"minLevel", "cooldownSeconds", "rewards", "firstRewards", "requiresStory", "sceneId", "pointId"});
        text(def.at("name"), 64);
        if (def.contains("sceneId") || def.contains("pointId")) {
            if (!def.contains("sceneId") || !def.contains("pointId")) throw Error("INVALID_DUNGEON_ENTRY");
            const auto& scenes = section(section(rules, "world"), "scenes");
            const auto scene = std::to_string(positive(def.at("sceneId")));
            const auto point = std::to_string(positive(def.at("pointId")));
            if (!section(section(scenes, scene), "points").contains(point)) throw Error("UNKNOWN_DUNGEON_ENTRY");
        }
        if (!encounters.contains(std::to_string(positive(def.at("encounterId"))))) throw Error("UNKNOWN_ENCOUNTER");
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

Json catalog(const Json& rules) { return section(rules, "dungeons"); }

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
