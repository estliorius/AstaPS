#include <io/xiaohua/domain/challenge.hpp>
#include <io/xiaohua/domain/combat.hpp>
#include <io/xiaohua/domain/economy.hpp>
#include <io/xiaohua/domain/rule_data.hpp>

#include <set>

namespace io::xiaohua::domain::challenge {
namespace {
using rule_data::fields;
using rule_data::section;
constexpr std::int64_t last_second = 253402300799;
constexpr std::size_t max_rounds = 8, max_difficulties = 8, max_schedules = 16;

std::string key(const Json& value) { return std::to_string(positive(value)); }

Json freeze(const Json& definition, const Json& rules) {
    auto result = definition;
    const auto& table = section(section(rules, "combat"), "encounters");
    for (const auto& round : definition.at("rounds")) {
        const auto id = key(round.at("encounterId"));
        if (!table.contains(id)) throw Error("UNKNOWN_ENCOUNTER");
        auto encounter = table.at(id);
        // Relay rounds do not pay or advance the regular encounter.
        encounter.erase("rewards");
        encounter.erase("firstRewards");
        result["encounters"][id] = std::move(encounter);
    }
    return result;
}

// Snapshot every team together. Even a pre-start edit must never let the
// player move one equipped item between separate roster snapshots.
Json lineup(const Json& state, const Json& teams, std::size_t rounds) {
    if (!teams.is_array() || teams.size() != rounds) throw Error("INVALID_CHALLENGE_TEAMS");
    auto members = Json::array();
    std::set<int> seen;
    for (const auto& team : teams) {
        if (!team.is_array() || team.empty() || team.size() > 4) throw Error("INVALID_TEAM_SIZE");
        auto party = Json::array();
        for (const auto& value : team) {
            const auto id = positive(value);
            if (!seen.insert(id).second) throw Error("DUPLICATE_AVATAR");
            party.push_back(combat::party_member(state, id, id));
        }
        members.push_back(std::move(party));
    }
    return members;
}

void confirm(const Json& active, const Json& args) {
    const auto& teams = active.at("teams");
    const auto round = number(active.at("roundId"), 1, teams.size());
    if ((args.contains("teams") && args.at("teams") != teams) ||
        (args.contains("avatarIds") && args.at("avatarIds") != teams.at(round - 1)))
        throw Error("CHALLENGE_TEAM_MISMATCH");
    // JSON equality can treat a floating point value as an integer ID.
    if (args.contains("teams"))
        for (const auto& team : args.at("teams"))
            for (const auto& avatar : team) positive(avatar);
    if (args.contains("avatarIds"))
        for (const auto& avatar : args.at("avatarIds")) positive(avatar);
}

void prepare(Json& saved, const Json& state, const Json& args, const Json& rules, std::int64_t now, bool enter) {
    if (enter) fields(args, {"difficulty"}, {"teams", "avatarIds"});
    else fields(args, {"difficulty", "teams"});
    if (saved.contains("active")) throw Error("CHALLENGE_ACTIVE");
    const auto& config = section(rules, "challenge");
    if (config.empty()) throw Error("CHALLENGE_DISABLED");
    const auto& table = config.at("difficulties");
    const auto id = key(args.at("difficulty"));
    if (!table.contains(id)) throw Error("UNKNOWN_CHALLENGE_DIFFICULTY");
    const auto& definition = table.at(id);
    const auto& schedule = config.at("scheduleId");
    const auto& draft = section(saved, "draft");
    if (!args.contains("teams") && (draft.empty() || draft.at("scheduleId") != schedule ||
                                   draft.at("difficulty") != args.at("difficulty"))) throw Error("EMPTY_TEAM");
    const auto teams = args.contains("teams") ? args.at("teams") : draft.at("teams");
    auto members = lineup(state, teams, definition.at("rounds").size());
    saved["draft"] = {{"scheduleId", schedule}, {"difficulty", args.at("difficulty")}, {"teams", teams}};
    if (!enter) return;

    if (section(state, "combat").contains("active") || section(state, "tower").contains("active") ||
        section(state, "field").contains("active")) throw Error("BATTLE_IN_PROGRESS");
    if (saved.contains("pending")) throw Error("CHALLENGE_CLAIM_REQUIRED");
    const auto& records = section(saved, "records");
    const auto& past = section(records, key(schedule));
    if ((!records.contains(key(schedule)) && records.size() >= max_schedules) ||
        (!past.contains(id) && past.size() >= max_difficulties)) throw Error("HISTORY_FULL");
    auto frozen = freeze(definition, rules);
    const auto level = number(state.at("profile").at("level"), 1, 255);
    for (const auto& encounter : frozen.at("encounters"))
        if (level < encounter.value("minLevel", 1)) throw Error("LEVEL_REQUIRED");
    auto& active = saved["active"];
    active = saved.at("draft");
    active.update({{"definition", std::move(frozen)}, {"members", std::move(members)}, {"enteredAt", now},
                   {"phase", "ready"}, {"roundId", 1}, {"turns", 0}, {"roundTurns", 0}, {"retries", 0},
                   {"results", Json::array()}});
    confirm(active, args);
}

void edit(Json& saved, const Json& state, const Json& args) {
    fields(args, {"roundId", "avatarIds"});
    auto& active = saved.at("active");
    if (active.at("phase") != "ready") throw Error("INVALID_CHALLENGE_PHASE");
    auto& teams = active.at("teams");
    const auto round = number(args.at("roundId"), 1, teams.size());
    // After the first turn, only a confirmation of the assigned party is valid.
    if (active.at("roundId") != 1) {
        if (round != active.at("roundId")) throw Error("INVALID_CHALLENGE_PHASE");
        return confirm(active, args);
    }
    teams.at(round - 1) = args.at("avatarIds");
    active.at("members") = lineup(state, teams, active.at("definition").at("rounds").size());
    saved.at("draft").at("teams") = teams;
}

void start(Json& run, const Json& args, std::int64_t now, bool retry) {
    if (retry) fields(args, {}, {"avatarIds"});
    else fields(args, {}, {"avatarIds", "teams"});
    const auto& definition = run.at("definition");
    const auto& phase = run.at("phase");
    if (retry) {
        if (phase != "defeat" && phase != "fighting") throw Error("INVALID_CHALLENGE_PHASE");
        const auto retries = number(run.at("retries"));
        if (retries >= number(definition.at("maxRetries"))) throw Error("CHALLENGE_RETRY_LIMIT");
        run["retries"] = retries + 1;
    } else if (phase != "ready") throw Error("INVALID_CHALLENGE_PHASE");
    confirm(run, args);
    const auto& rounds = definition.at("rounds");
    const auto index = number(run.at("roundId"), 1, rounds.size()) - 1;
    const auto& id = rounds.at(index).at("encounterId");
    const auto& encounter = definition.at("encounters").at(key(id));
    run["fight"] = combat::party_start(encounter, positive(id), run.at("members").at(index), now);
    run["phase"] = "fighting";
}

void finish(Json& saved, std::int64_t now, bool won) {
    const auto& run = saved.at("active");
    const auto& results = run.at("results");
    const auto& difficulty = run.at("difficulty");
    const auto& schedule = run.at("scheduleId");
    const auto turns = number(run.at("turns"));
    saved["last"] = {{"scheduleId", schedule}, {"difficulty", difficulty}, {"result", won ? "win" : "terminated"},
                     {"endedAt", now}, {"turns", turns}, {"retries", run.at("retries")}, {"results", results}};
    if (won) {
        const auto& definition = run.at("definition");
        if (results.size() != definition.at("rounds").size() || saved.contains("pending"))
            throw Error("INVALID_CHALLENGE_STATE");
        auto& record = saved["records"][key(schedule)][key(difficulty)];
        if (record.is_null()) {
            record = {{"clears", 0}, {"firstAt", now}};
            saved["pending"] = {{"scheduleId", schedule}, {"difficulty", difficulty},
                                {"items", definition.at("firstRewards")}, {"earnedAt", now}};
        }
        record["clears"] = number(record.at("clears"), 0, INT32_MAX - 1) + 1;
        if (!record.contains("bestTurns") || turns < record.at("bestTurns")) {
            record["bestTurns"] = turns;
            record["bestAt"] = now;
            record["results"] = results;
        }
    }
    saved.erase("active");
}

void turn(Json& saved, const Json& args, std::int64_t now) {
    fields(args, {"skill"}, {"avatarId", "target"});
    auto& run = saved.at("active");
    if (run.at("phase") != "fighting") throw Error("INVALID_CHALLENGE_PHASE");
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
    const auto outcome = combat::party_turn(fight, actor, command, now);
    run["turns"] = number(run.at("turns"), 0, INT32_MAX - 1) + 1;
    run["roundTurns"] = number(run.at("roundTurns"), 0, INT32_MAX - 1) + 1;
    if (outcome.empty()) return;
    if (outcome == "defeat") {
        run["phase"] = "defeat";
        return;
    }
    if (outcome != "win") throw Error("INVALID_CHALLENGE_STATE");
    const auto& teams = run.at("teams");
    const auto round = number(run.at("roundId"), 1, teams.size());
    auto& results = run.at("results");
    if (results.size() != static_cast<std::size_t>(round - 1)) throw Error("INVALID_CHALLENGE_STATE");
    results.push_back({{"roundId", round}, {"encounterId", fight.at("encounterId")},
                       {"turns", run.at("roundTurns")}, {"avatarIds", teams.at(round - 1)}});
    if (results.size() == teams.size()) return finish(saved, now, true);
    run.erase("fight");
    run["roundId"] = round + 1;
    run["roundTurns"] = 0;
    run["phase"] = "ready";
}

void claim(Json& saved, Json& state, const Json& rules, std::int64_t now) {
    if (!saved.contains("pending")) throw Error("REWARD_NOT_READY");
    const auto& pending = saved.at("pending");
    auto& record = saved.at("records").at(key(pending.at("scheduleId"))).at(key(pending.at("difficulty")));
    if (record.contains("claimedAt")) throw Error("REWARD_ALREADY_CLAIMED");
    record["claimedAt"] = now;
    economy::grant(state, pending.at("items"), rules);
    saved.erase("pending");
}
} // namespace

void validate(const Json& rules) {
    if (!rules.is_object()) throw Error("INVALID_RULES");
    if (!rules.contains("challenge")) return;
    const auto& data = section(rules, "challenge");
    fields(data, {"scheduleId", "title", "difficulties"});
    positive(data.at("scheduleId"));
    text(data.at("title"), 64);
    const auto& table = section(data, "difficulties");
    if (table.empty() || table.size() > max_difficulties) throw Error("INVALID_CHALLENGE_DIFFICULTIES");
    combat::validate(rules);
    for (const auto& [id, definition] : table.items()) {
        identifier(id);
        fields(definition, {"title", "rounds", "maxRetries", "firstRewards"});
        text(definition.at("title"), 64);
        number(definition.at("maxRetries"), 0, 10);
        economy::validate_bundle(definition.at("firstRewards"), rules);
        const auto& rounds = definition.at("rounds");
        if (!rounds.is_array() || rounds.size() < 2 || rounds.size() > max_rounds)
            throw Error("INVALID_CHALLENGE_ROUNDS");
        for (const auto& round : rounds) fields(round, {"encounterId"});
        if (freeze(definition, rules).dump().size() > 64 * 1024) throw Error("CHALLENGE_TOO_LARGE");
    }
}

Json catalog(const Json& rules) {
    return section(rules, "challenge");
}

bool apply(Json& state, std::string_view action, const Json& args, const Json& rules, std::int64_t now, bool) {
    if (action != "challenge.team" && action != "challenge.enter" && action != "challenge.round" &&
        action != "challenge.start" && action != "challenge.turn" && action != "challenge.retry" &&
        action != "challenge.terminate" && action != "challenge.claim") return false;
    if (now < 0 || now > last_second) throw Error("INVALID_TIME");
    try {
        auto saved = section(state, "challenge");
        if (saved.contains("lastAt") && now < number(saved.at("lastAt"), 0, last_second)) throw Error("CLOCK_ROLLBACK");
        if (action == "challenge.team" || action == "challenge.enter")
            prepare(saved, state, args, rules, now, action == "challenge.enter");
        else if (action == "challenge.claim") {
            fields(args, {});
            claim(saved, state, rules, now);
        } else {
            if (!saved.contains("active")) throw Error("NO_ACTIVE_CHALLENGE");
            if (action == "challenge.round") edit(saved, state, args);
            else if (action == "challenge.start" || action == "challenge.retry")
                start(saved.at("active"), args, now, action == "challenge.retry");
            else if (action == "challenge.turn") turn(saved, args, now);
            else {
                fields(args, {});
                finish(saved, now, false);
            }
        }
        saved["lastAt"] = now;
        state["challenge"] = std::move(saved);
        return true;
    } catch (const Json::exception&) {
        throw Error("INVALID_CHALLENGE_STATE");
    }
}
} // namespace io::xiaohua::domain::challenge
