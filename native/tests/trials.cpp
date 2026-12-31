#include "example_rules.hpp"
#include <io/xiaohua/domain/combat.hpp>
#include <io/xiaohua/domain/trials.hpp>

using namespace io::xiaohua;
using namespace io::xiaohua::testing;

int main() {
    auto rules = examples({"combat.json", "trials.json"});
    domain::combat::validate(rules);
    domain::trials::validate(rules);
    domain::trials::validate(empty);
    auto invalid = [&](const Json& bad, string_view code) {
        try {
            domain::trials::validate(bad);
            require(false);
        } catch (const domain::Error& e) {
            if (e.what() != code) throw;
        }
    };
    auto bad = rules;
    bad["trials"]["301"]["requiresTrial"] = 302;
    invalid(bad, "TRIAL_CYCLE");
    bad = rules;
    bad["trials"]["301"]["skills"] = {"basic"};
    invalid(bad, "INVALID_TRIAL_SKILLS");
    bad = rules;
    bad["trials"]["301"]["encounterId"] = 999;
    invalid(bad, "UNKNOWN_ENCOUNTER");
    bad = rules;
    bad["trials"]["302"]["turnLimit"] = 1;
    invalid(bad, "OUT_OF_RANGE");

    const auto config = rules.at("trials");
    const Json first{{"trialId", 301}}, second{{"trialId", 302}};
    Json state{{"profile", {{"level", 1}}}, {"inventory", empty}};
    std::int64_t now = 71995;
    auto run = [&](string_view action, const Json& args = empty) {
        require(domain::trials::apply(state, action, args, rules, now, false));
    };
    auto denied = [&](string_view action, const Json& args, string_view code,
                      std::source_location at = std::source_location::current()) {
        const auto before = state;
        try {
            run(action, args);
        } catch (const domain::Error& e) {
            if (code != e.what()) throw;
            require(state == before, at);
            return;
        }
        require(false, at);
    };
    auto act = [&](const char* skill) { run("trials.turn", {{"skill", skill}}); };
    auto result = [&] { return state.at("trials").at("last").at("result"); };
    auto record = [&](const char* id) -> const Json& { return state.at("trials").at("records").at(id); };
    denied("trials.enter", second, "TRIAL_LOCKED");
    denied("trials.claim", first, "TRIAL_REWARD_NOT_READY");
    denied("trials.enter", {{"trialId", 301}, {"level", 255}}, "INVALID_FIELDS");
    for (const auto* other : {"combat", "tower", "field", "challenge"}) {
        state[other]["active"] = empty;
        denied("trials.enter", first, "BATTLE_IN_PROGRESS");
        state.erase(other);
    }
    run("trials.enter", first);
    const auto& fight = state.at("trials").at("active").at("fight");
    require(fight.at("members").front().at("avatarId") == 951 && fight.at("members").front().at("attack") == 20);
    require(fight.at("rewards").empty() && !state.contains("world"));
    denied("trials.enter", second, "TRIAL_IN_PROGRESS");
    denied("trials.turn", {{"skill", "flare"}}, "TRIAL_SKILL_LOCKED");
    denied("trials.turn", {{"skill", "basic"}, {"avatarId", 7}}, "INVALID_FIELDS");
    denied("trials.turn", {{"skill", "guard"}, {"target", 1}}, "INVALID_COMBAT_TARGET");
    act("guard");
    const auto active = state.at("trials").at("active");
    now = 72000;
    // Disconnect, reset day and retire the offer. The saved run and its
    // previously published reward remain usable with no fresh allocation.
    state = Json::parse(state.dump());
    rules.erase("trials");
    run("trials.enter", first);
    require(active == state.at("trials").at("active") && record("301").at("attempts") == 1);
    act("basic");
    act("basic");
    require(result() == "win" && record("301").at("pending").at("period") == 0);
    require(!state.contains("world") && !state.contains("combat") && state.at("inventory").empty());
    rules["economy"] = {{"slots", 1}};
    denied("trials.claim", first, "INVENTORY_FULL");
    rules.erase("economy");
    run("trials.claim", first);
    require(state.at("inventory").at("101") == 2 && state.at("inventory").at("110") == 1);
    denied("trials.claim", first, "REWARD_ALREADY_CLAIMED");
    rules["trials"] = config;

    // A matching owned avatar, even with equipment, cannot affect the loan.
    state["world"]["avatars"]["951"] = {{"level", 88}};
    state["equipment"]["items"]["1"] = {{"slot", 1}, {"level", 99}, {"avatarId", 951}};
    const auto world = state.at("world"), equipment = state.at("equipment");
    run("trials.enter", first);
    require(record("301").at("period") == 1 && record("301").at("attempts") == 1);
    require(state.at("trials").at("active").at("fight").at("members").front().at("attack") == 20);
    act("basic");
    act("basic");
    require(result() == "objective" && !record("301").contains("pending"));
    run("trials.enter", first);
    for (int i = 0; i < 3; ++i) act("guard");
    require(result() == "defeat");
    run("trials.enter", first);
    run("trials.exit");
    require(result() == "retreat");
    run("trials.enter", first);
    for (auto skill : {"guard", "basic", "basic"}) act(skill);
    denied("trials.enter", first, "TRIAL_CLAIM_REQUIRED");
    run("trials.claim", first);
    const auto rewards = state.at("inventory");
    run("trials.enter", first);
    for (auto skill : {"basic", "guard", "basic"}) act(skill);
    require(result() == "win" && record("301").at("wins") == 3 && !record("301").contains("pending"));
    denied("trials.enter", first, "TRIAL_LIMIT");
    require(state.at("inventory") == rewards && state.at("world") == world && state.at("equipment") == equipment);

    run("trials.enter", second);
    act("basic");
    act("flare");
    denied("trials.turn", {{"skill", "flare"}}, "SKILL_COOLDOWN");
    act("basic");
    act("basic");
    act("flare");
    require(result() == "win" && record("302").at("bestTurns") == 5);
    run("trials.claim", second);
    require(state.at("inventory").at("103") == 1 && !state.contains("combat"));
    run("trials.enter", second);
    now += 240;
    act("basic");
    require(result() == "timeout" && state.at("trials").at("last").at("turn") == 0);
    denied("trials.exit", empty, "NO_ACTIVE_TRIAL");
    run("trials.enter", second);
    now += 240;
    run("trials.enter", second);
    require(record("302").at("attempts") == 4 && state.at("trials").at("active").at("fight").at("turn") == 0);
    --now;
    denied("trials.exit", empty, "CLOCK_ROLLBACK");
    ++now;
    rules.erase("trials");
    run("trials.exit");
    require(result() == "retreat");
    rules["trials"] = config;
    auto& offer = rules["trials"]["302"];
    offer["startAt"] = now + 5;
    offer["endAt"] = now + 10;
    denied("trials.enter", second, "TRIAL_CLOSED");
    now += 5;
    run("trials.enter", second);
    require(state.at("trials").at("active").at("expiresAt") == now + 5);
    now += 5;
    run("trials.exit");
    require(result() == "timeout");
    denied("trials.enter", second, "TRIAL_CLOSED");
}
