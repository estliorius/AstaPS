#include "raid.hpp"
#include <io/xiaohua/domain/rule_data.hpp>

#include <algorithm>
#include <set>

namespace io::xiaohua::domain::raid {
namespace {
using rule_data::section;
using rule_data::fields;
using Pair = std::pair<std::int32_t, std::int32_t>;
constexpr auto invalid = "INVALID_RAID_STATE";
constexpr std::int64_t limit = 253402300799;

Pair at(const Json& spec) { return {positive(spec.at("stage")), positive(spec.at("wave"))}; }
Pair position(const Json& room) { return {positive(room.at("stageIndex")), positive(room.at("fight").at("wave"))}; }

Json standing(const Json& room) {
    auto result = Json::array();
    for (const auto& fighter : room.at("fight").at("members")) {
        if (number(fighter.at("hp")) > 0) result.push_back(positive(fighter.at("avatarId")));
    }
    return result;
}

bool solved(const Json& prompt) {
    const auto& answers = prompt.at("choices");
    if (answers.size() != prompt.at("required").size()) return false;
    std::set<std::int32_t> seen;
    for (const auto& answer : answers) {
        const auto slot = positive(answer);
        if (prompt.at("kind") == "focus") {
            if (prompt.at("target") != slot) return false;
        } else if (!seen.insert(slot).second) return false;
    }
    return true;
}

void finish(Json& room, bool timeout, std::int64_t now) {
    auto& raid = room.at("raid");
    const auto& prompt = raid.at("prompt");
    const auto step = positive(prompt.at("step"));
    const auto living = prompt.at("required").size();
    const bool won = !timeout && solved(prompt);
    const auto turns = number(living, 1, 4);
    if (won) raid["cleared"] = number(raid.at("cleared"), 0, 7) + 1;
    // Distinguish clearing a pattern with survivors from the additional
    // award for a full team. A downed player never holds a prompt open.
    if (living != room.at("members").size()) raid["fullTeam"] = false;
    raid["cursor"] = step;
    raid["last"] = {{"step", step}, {"won", won}, {"timeout", timeout}};
    raid["effect"] = {{"step", step}, {"turnsLeft", turns}, {"kind", won ? "exposed" : "pressure"}};
    raid.erase("prompt");
    room["turnDeadline"] = now + number(room.at("definition").at("turnSeconds"), 5, 300);
}
} // namespace

void validate(const Json& def, const Json& encounters) {
    if (!def.contains("raid")) return;
    if (number(def.at("minPlayers"), 1, 4) < 2) throw Error("INVALID_RAID_PARTY");
    const auto& raid = def.at("raid");
    fields(raid, {"steps", "rewards"});
    const auto& steps = raid.at("steps");
    if (!steps.is_array() || steps.empty() || steps.size() > 8) throw Error("INVALID_RAID_STEPS");
    Pair previous{0, 0};
    for (const auto& step : steps) {
        fields(step, {"kind", "stage", "wave", "seconds"}, {"target"});
        number(step.at("seconds"), 5, 300);
        const auto current = at(step);
        if (current <= previous) throw Error("INVALID_RAID_SEQUENCE");
        previous = current;
        const auto [stage, wave] = current;
        const auto rest = def.contains("nextStages") ? def.at("nextStages").size() : 0;
        if (static_cast<std::size_t>(stage - 1) > rest) throw Error("INVALID_RAID_SEQUENCE");
        const auto& data = stage == 1 ? def : def.at("nextStages").at(static_cast<std::size_t>(stage - 2));
        const auto& encounter = encounters.at(std::to_string(positive(data.at("encounterId"))));
        if (static_cast<std::size_t>(wave) > encounter.at("waves").size()) throw Error("INVALID_RAID_SEQUENCE");
        if (step.at("kind") == "focus" && step.contains("target")) number(step.at("target"), 1, 4);
        else if (step.at("kind") != "spread" || step.contains("target")) throw Error("INVALID_RAID_PATTERN");
    }
}

void check(const Json& room) {
    const auto& def = section(room, "definition");
    if (def.contains("raid") != room.contains("raid")) throw Error("UNSUPPORTED_ROOM_VERSION");
    if (!room.contains("raid")) return;
    const auto& raid = room.at("raid");
    const auto& steps = def.at("raid").at("steps");
    fields(raid, {"count", "cursor", "cleared", "fullTeam"}, {"prompt", "effect", "last"});
    const auto count = number(raid.at("count"), 1, 8);
    const auto cursor = number(raid.at("cursor"), 0, count);
    number(raid.at("cleared"), 0, cursor);
    if (!steps.is_array() || steps.size() != static_cast<std::size_t>(count) || !raid.at("fullTeam").is_boolean())
        throw Error(invalid);
    if (raid.contains("last") != (cursor > 0)) throw Error(invalid);
    if (raid.contains("last")) {
        const auto& last = raid.at("last");
        fields(last, {"step", "won", "timeout"});
        if (last.at("step") != cursor || !last.at("won").is_boolean() || !last.at("timeout").is_boolean() ||
            (last.at("won") == true && last.at("timeout") == true)) throw Error(invalid);
    }
    if (raid.contains("effect")) {
        const auto& effect = raid.at("effect");
        fields(effect, {"kind", "turnsLeft", "step"});
        number(effect.at("turnsLeft"), 1, 4);
        if (!cursor || effect.at("step") != cursor || effect.at("kind") !=
            (raid.at("last").at("won") == true ? "exposed" : "pressure")) throw Error(invalid);
    }
    if (room.at("phase") != "active") {
        if (raid.contains("prompt")) throw Error(invalid);
        return;
    }
    const auto index = static_cast<std::size_t>(cursor);
    const bool pending = index < steps.size() && at(steps.at(index)) == position(room);
    if (pending != raid.contains("prompt") || (index < steps.size() && at(steps.at(index)) < position(room)) ||
        (index && at(steps.at(index - 1)) > position(room))) throw Error(invalid);
    if (!pending) return;
    const auto& prompt = raid.at("prompt");
    const auto& spec = steps.at(index);
    fields(prompt, {"kind", "step", "deadline", "required", "choices"}, {"target"});
    const auto& choices = prompt.at("choices");
    const auto& required = prompt.at("required");
    if (raid.contains("effect") || number(prompt.at("step"), 1, 8) != cursor + 1 ||
        prompt.at("kind") != spec.at("kind") || prompt.value("target", Json(0)) != spec.value("target", Json(0)) ||
        number(prompt.at("deadline"), 0, limit) != room.at("turnDeadline") || required != standing(room) ||
        !choices.is_object() || required.empty() || choices.size() >= required.size()) throw Error(invalid);
    for (const auto& [key, value] : choices.items()) {
        if (std::find(required.begin(), required.end(), identifier(key)) == required.end()) throw Error(invalid);
        number(value, 1, 4);
    }
}

void begin(Json& room, std::int64_t now) {
    const auto& def = room.at("definition");
    if (!def.contains("raid")) return;
    room["raid"] = {{"count", def.at("raid").at("steps").size()}, {"cursor", 0},
                    {"cleared", 0}, {"fullTeam", true}};
    open(room, now);
}

void open(Json& room, std::int64_t now) {
    if (!room.contains("raid")) return;
    auto& raid = room.at("raid");
    const auto& steps = room.at("definition").at("raid").at("steps");
    const auto index = static_cast<std::size_t>(number(raid.at("cursor"), 0, 8));
    if (index >= steps.size() || at(steps.at(index)) != position(room)) return;
    if (raid.contains("prompt")) throw Error(invalid);
    const auto& spec = steps.at(index);
    const auto end = now + number(spec.at("seconds"), 5, 300);
    const auto team = standing(room);
    if (team.empty() || team.size() > 4) throw Error(invalid);
    raid.erase("effect");
    raid["prompt"] = {{"kind", spec.at("kind")}, {"step", index + 1}, {"deadline", end},
                      {"required", team}, {"choices", Json::object()}};
    if (spec.contains("target")) raid.at("prompt")["target"] = spec.at("target");
    room["turnDeadline"] = end;
}

void submit(Json& room, std::int32_t uid, std::string_view action, const Json& args, std::int64_t now) {
    if (room.at("phase") != "active") throw Error("INVALID_ROOM_PHASE");
    if (!room.contains("raid")) throw Error("RAID_UNAVAILABLE");
    auto& raid = room.at("raid");
    if (!raid.contains("prompt")) throw Error("RAID_NOT_READY");
    if (action == "resolve") fields(args, {"step"});
    else if (action == "align") fields(args, {"step", "slot"});
    else throw Error("UNKNOWN_ROOM_ACTION");
    auto& prompt = raid.at("prompt");
    if (positive(args.at("step")) != prompt.at("step")) throw Error("RAID_STEP_CHANGED");
    const bool expired = now >= number(prompt.at("deadline"), 0, limit);
    if (action == "resolve") {
        if (!expired) throw Error("RAID_NOT_EXPIRED");
        finish(room, true, now);
        return;
    }
    if (expired) throw Error("RAID_EXPIRED");
    const auto& required = prompt.at("required");
    if (std::find(required.begin(), required.end(), uid) == required.end()) throw Error("PLAYER_DOWN");
    auto& choices = prompt.at("choices");
    const auto key = std::to_string(uid);
    if (choices.contains(key)) throw Error("RAID_ALREADY_ALIGNED");
    choices[key] = number(args.at("slot"), 1, 4);
    if (choices.size() == required.size()) finish(room, false, now);
}

combat::Tempo tempo(const Json& room) {
    const auto& raid = section(room, "raid");
    if (raid.contains("prompt")) throw Error("RAID_PENDING");
    if (!raid.contains("effect")) return combat::Tempo::normal;
    return raid.at("effect").at("kind") == "exposed" ? combat::Tempo::exposed : combat::Tempo::pressure;
}

void tick(Json& room) {
    if (!room.contains("raid")) return;
    auto& raid = room.at("raid");
    if (!raid.contains("effect")) return;
    auto& effect = raid.at("effect");
    const auto left = number(effect.at("turnsLeft"), 1, 4);
    if (left == 1) raid.erase("effect");
    else effect.at("turnsLeft") = left - 1;
}

bool perfect(const Json& room) {
    const auto& raid = section(room, "raid");
    return !raid.empty() && raid.at("cleared") == raid.at("count") && raid.at("fullTeam") == true;
}
} // namespace io::xiaohua::domain::raid
