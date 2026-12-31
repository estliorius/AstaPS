#include <io/xiaohua/domain/trials.hpp>
#include <io/xiaohua/domain/combat.hpp>
#include <io/xiaohua/domain/economy.hpp>
#include <io/xiaohua/domain/rule_data.hpp>
#include <algorithm>
#include <set>

namespace io::xiaohua::domain::trials {
namespace {
using rule_data::fields;
using rule_data::section;
constexpr std::int64_t last_second = 253402300799;
constexpr std::size_t max_history = 512;

const Json& encounter(const Json& rules, const Json& spec) {
    const auto& list = section(section(rules, "combat"), "encounters");
    const auto key = std::to_string(positive(spec.at("encounterId")));
    if (!list.contains(key)) throw Error("UNKNOWN_ENCOUNTER");
    return list.at(key);
}

void check_skills(const Json& spec) {
    const auto& menu = spec.at("skills");
    if (!menu.is_array() || menu.empty() || menu.size() > 4) throw Error("INVALID_TRIAL_SKILLS");
    std::set<std::string> skills;
    for (const auto& entry : menu) {
        const auto skill = text(entry, 16);
        if (skill != "basic" && skill != "guard" && skill != "flare" && skill != "mend")
            throw Error("UNKNOWN_COMBAT_SKILL");
        if (!skills.insert(skill).second) throw Error("INVALID_TRIAL_SKILLS");
    }
    if (!skills.contains("basic") || (spec.contains("requiredSkill") &&
        !skills.contains(text(spec.at("requiredSkill"), 16)))) throw Error("INVALID_TRIAL_SKILLS");
}

void check_entry(const Json& args, const Json& spec) {
    for (const auto* field : {"activityId", "pointId"})
        if (args.contains(field) && positive(args.at(field)) != spec.at(field)) throw Error("TRIAL_ENTRY_MISMATCH");
}

void finish(Json& data, const char* result, std::int64_t now) {
    const auto& active = data.at("active");
    const auto& fight = active.at("fight");
    const auto& id = active.at("trialId");
    const auto turns = number(fight.at("turn"));
    auto& record = data.at("records").at(std::to_string(positive(id)));
    const auto period = number(active.at("period"));
    if (record.at("period") != period) throw Error("INVALID_TRIAL_STATE");
    if (std::string_view(result) == "win") {
        record["wins"] = std::min<std::int64_t>(INT32_MAX, number(record.at("wins")) + 1);
        if (!record.contains("bestTurns") || turns < positive(record.at("bestTurns"))) record["bestTurns"] = turns;
        // The entering day owns this attempt even if the final blow lands
        // after reset. Never replace a previously earned, unclaimed bundle.
        if (record.contains("pending")) throw Error("TRIAL_CLAIM_REQUIRED");
        if (!record.contains("rewardPeriod") || number(record.at("rewardPeriod")) < period) {
            record["pending"] = {{"activityId", active.at("activityId")}, {"period", period},
                                 {"rewards", active.at("rewards")}};
            record["rewardPeriod"] = period;
        }
    }
    data["last"] = {{"trialId", id}, {"activityId", active.at("activityId")}, {"avatarId", active.at("avatarId")},
                    {"period", period}, {"result", result}, {"turn", turns}, {"wave", fight.at("wave")},
                    {"startedAt", fight.at("startedAt")}, {"endedAt", now}, {"usedSkills", active.at("usedSkills")},
                    {"log", fight.at("log")}};
    data.erase("active");
}

void enter(Json& data, const Json& state, const Json& args, const Json& rules, std::int64_t now) {
    fields(args, {"trialId"}, {"activityId", "pointId"});
    const auto id = positive(args.at("trialId"));
    const auto key = std::to_string(id);
    for (const auto* group : {"field", "combat", "tower", "challenge"})
        if (section(state, group).contains("active")) throw Error("BATTLE_IN_PROGRESS");
    if (data.contains("active")) {
        const auto& active = data.at("active");
        if (now < number(active.at("expiresAt"), 1, last_second)) {
            if (id != active.at("trialId")) throw Error("TRIAL_IN_PROGRESS");
            check_entry(args, active);
            return;
        }
        finish(data, "timeout", now);
    }

    const auto& config = section(rules, "trials");
    if (!config.contains(key)) throw Error("UNKNOWN_TRIAL");
    const auto& spec = config.at(key);
    check_entry(args, spec);
    const auto end = number(spec.value("endAt", Json(last_second)), 1, last_second);
    if (now < number(spec.value("startAt", Json(0)), 0, last_second) || now >= end) throw Error("TRIAL_CLOSED");
    const auto& records = section(data, "records");
    if (spec.contains("requiresTrial")) {
        const auto& previous = section(records, std::to_string(positive(spec.at("requiresTrial"))));
        if (!previous.contains("wins") || number(previous.at("wins")) == 0) throw Error("TRIAL_LOCKED");
    }
    auto battle = encounter(rules, spec);
    if (number(state.at("profile").at("level"), 1, 255) < battle.value("minLevel", 1)) throw Error("LEVEL_REQUIRED");
    if (!records.contains(key) && records.size() >= max_history) throw Error("HISTORY_FULL");
    auto record = section(records, key);
    if (record.contains("pending")) throw Error("TRIAL_CLAIM_REQUIRED");
    const auto day = economy::period(now, "daily");
    const auto previous = number(record.value("period", Json(0)));
    if (previous > day) throw Error("CLOCK_ROLLBACK");
    const auto count = previous == day ? number(record.value("attempts", Json(0))) : 0;
    if (count >= positive(spec.at("dailyLimit"))) throw Error("TRIAL_LIMIT");
    record["period"] = day;
    record["attempts"] = count + 1;
    if (!record.contains("wins")) record["wins"] = 0;

    // Keep the loan isolated even when the player owns another copy of the
    // same character. Party combat does not deliver ordinary encounter loot.
    const int avatar = positive(spec.at("avatarId"));
    Json guest;
    guest["world"]["avatars"][std::to_string(avatar)] = {{"level", spec.at("level")}};
    auto member = combat::party_member(guest, avatar, avatar);
    battle["turnLimit"] = spec.at("turnLimit");
    auto fight = combat::party_start(battle, positive(spec.at("encounterId")), Json::array({member}), now);
    auto active = spec;
    active["trialId"] = id;
    active["period"] = day;
    active["expiresAt"] = std::min(end, now + positive(spec.at("seconds")));
    active["fight"] = std::move(fight);
    active["usedSkills"] = Json::object();
    data["records"][key] = std::move(record);
    data["active"] = std::move(active);
}

void turn(Json& data, const Json& args, std::int64_t now, bool leave) {
    if (leave) fields(args, {});
    else fields(args, {"skill"}, {"target"});
    if (!data.contains("active")) throw Error("NO_ACTIVE_TRIAL");
    auto& active = data.at("active");
    if (now >= number(active.at("expiresAt"), 1, last_second)) return finish(data, "timeout", now);
    if (leave) return finish(data, "retreat", now);
    const auto skill = text(args.at("skill"), 16);
    const auto& allowed = active.at("skills");
    if (std::find(allowed.begin(), allowed.end(), skill) == allowed.end()) throw Error("TRIAL_SKILL_LOCKED");
    auto& fight = active.at("fight");
    const auto& members = fight.at("members");
    if (members.size() != 1 || members.front().at("avatarId") != active.at("avatarId") ||
        members.front().at("level") != active.at("level") || members.front().at("gear") != 0 ||
        members.front().contains("growth") || fight.at("turnLimit") != active.at("turnLimit") ||
        fight.at("encounterId") != active.at("encounterId")) throw Error("INVALID_TRIAL_STATE");
    const auto result = combat::party_turn(fight, positive(active.at("avatarId")), args, now);
    auto& used = active.at("usedSkills");
    used[skill] = number(used.value(skill, Json(0)), 0, 199) + 1;
    if (result.empty()) return;
    if (result == "defeat") return finish(data, "defeat", now);
    const bool met = !active.contains("requiredSkill") || used.contains(text(active.at("requiredSkill"), 16));
    finish(data, met ? "win" : "objective", now);
}

void claim(Json& data, Json& state, const Json& args, const Json& rules, std::int64_t now) {
    fields(args, {"trialId"});
    const auto key = std::to_string(positive(args.at("trialId")));
    const auto& saved = section(section(data, "records"), key);
    if (!saved.contains("pending")) {
        if (saved.contains("claimedAt")) throw Error("REWARD_ALREADY_CLAIMED");
        throw Error("TRIAL_REWARD_NOT_READY");
    }
    const auto& pending = saved.at("pending");
    if (number(saved.at("wins")) < 1 || number(pending.at("period")) != number(saved.at("rewardPeriod")))
        throw Error("INVALID_TRIAL_STATE");
    economy::grant(state, pending.at("rewards"), rules);
    auto& record = data.at("records").at(key);
    record.erase("pending");
    record["claimedAt"] = now;
}
} // namespace

void validate(const Json& rules) {
    const auto& config = section(rules, "trials");
    if (config.size() > 128) throw Error("TOO_MANY_TRIALS");
    for (const auto& [key, spec] : config.items()) {
        identifier(key);
        fields(spec, {"name", "activityId", "pointId", "avatarId", "avatarName", "level", "encounterId",
                      "turnLimit", "skills", "dailyLimit", "seconds", "rewards"},
                     {"requiredSkill", "requiresTrial", "startAt", "endAt"});
        text(spec.at("name"), 64);
        text(spec.at("avatarName"), 32);
        for (const auto* field : {"activityId", "pointId", "avatarId"}) positive(spec.at(field));
        number(spec.at("level"), 1, 255);
        const auto& battle = encounter(rules, spec);
        number(spec.at("turnLimit"), static_cast<std::int64_t>(battle.at("waves").size()), positive(battle.at("turnLimit")));
        number(spec.at("seconds"), 1, 86400);
        number(spec.at("dailyLimit"), 1, 100);
        const auto start = number(spec.value("startAt", Json(0)), 0, last_second - 1);
        number(spec.value("endAt", Json(last_second)), start + 1, last_second);
        check_skills(spec);
        economy::validate_bundle(spec.at("rewards"), rules);
        auto current = key;
        std::set<std::string> chain;
        while (config.at(current).contains("requiresTrial")) {
            if (!chain.insert(current).second) throw Error("TRIAL_CYCLE");
            current = std::to_string(positive(config.at(current).at("requiresTrial")));
            if (!config.contains(current)) throw Error("UNKNOWN_TRIAL");
        }
    }
}

Json catalog(const Json& rules) {
    return section(rules, "trials");
}

bool apply(Json& state, std::string_view action, const Json& args, const Json& rules,
           std::int64_t now, bool) {
    if (action != "trials.enter" && action != "trials.turn" && action != "trials.exit" && action != "trials.claim")
        return false;
    if (now < 0 || now > last_second) throw Error("INVALID_TIME");
    auto data = section(state, "trials");
    if (number(data.value("lastAt", Json(0)), 0, last_second) > now) throw Error("CLOCK_ROLLBACK");
    if (action == "trials.enter") enter(data, state, args, rules, now);
    else if (action == "trials.claim") claim(data, state, args, rules, now);
    else turn(data, args, now, action == "trials.exit");
    data["lastAt"] = now;
    state["trials"] = std::move(data);
    return true;
}
} // namespace io::xiaohua::domain::trials
