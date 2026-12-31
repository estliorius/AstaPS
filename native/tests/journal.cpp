#include "example_rules.hpp"
#include <io/xiaohua/domain/journal.hpp>

using namespace io::xiaohua;
using namespace io::xiaohua::testing;

int main() {
    auto rules = examples({"journal.json", "onboarding.json", "scenes.json", "trials.json", "combat.json", "stories.json"});
    domain::journal::validate(rules);
    domain::journal::validate(empty);
    require(domain::journal::catalog(rules) == rules.at("journal"));
    auto reject = [](string_view code, auto work, std::source_location at = std::source_location::current()) {
        try {
            work();
        } catch (const domain::Error& error) {
            if (code != error.what()) throw;
            return;
        }
        require(false, at);
    };
    auto malformed = [&](const char* path, const Json& value, string_view code) {
        auto bad = rules;
        bad["journal"][Json::json_pointer(path)] = value;
        reject(code, [&] { domain::journal::validate(bad); });
    };
    malformed("/entries/401/tutorialId", 99, "UNKNOWN_TUTORIAL");
    malformed("/entries/401/entityId", 22, "UNKNOWN_ENTITY");
    malformed("/entries/401/flagId", 1001, "UNKNOWN_SCENE_FLAG");
    malformed("/entries/401/requiresEntry", 403, "CODEX_CYCLE");
    malformed("/entries/401/requiresEntry", 999, "UNKNOWN_CODEX");
    malformed("/entries/402/trialId", 999, "UNKNOWN_TRIAL");
    malformed("/entries/403/storyId", 999, "UNKNOWN_STORY");
    malformed("/entries/403/encounterId", 999, "UNKNOWN_ENCOUNTER");
    malformed("/rewards/1/entryId", 403, "TUTORIAL_MISMATCH");
    malformed("/rewards/1/items/101", 0, "OUT_OF_RANGE");
    malformed("/options/9002/kind", "trialHints", "INVALID_JOURNAL_OPTION");
    malformed("/options/9001/kind", "playerLevel", "INVALID_JOURNAL_OPTION");

    auto state = Json::parse(R"({"inventory":{},"profile":{"level":1}})");
    std::int64_t now = 100;
    const Json first{{"typeId", 1}, {"codexId", 401}}, second{{"typeId", 2}, {"codexId", 402}},
               third{{"typeId", 3}, {"codexId", 403}}, take{{"tutorialIds", Json::array({1, 2})}};
    const Json hints_on{{"key", 9001}, {"value", 1}}, hints_off{{"key", 9001}, {"value", 0}};
    auto run = [&](string_view action, const Json& args) {
        require(domain::journal::apply(state, action, args, rules, now, false));
    };
    auto denied = [&](string_view action, const Json& args, string_view code) {
        const auto before = state;
        reject(code, [&] { run(action, args); });
        require(state == before);
    };
    auto points = [&]() { return domain::journal::marks(state, rules, now); };
    require(!domain::journal::apply(state, "onboarding.tutorial", first, empty, now, false));
    reject("JOURNAL_DISABLED", [&] { domain::journal::marks(state, empty, now); });
    reject("JOURNAL_DISABLED", [&] { domain::journal::apply(state, "journal.read", first, empty, now, false); });
    denied("journal.read", first, "EMPTY_ROSTER");
    state["world"]["avatars"]["7"] = {{"obtainedAt", now}};
    denied("journal.read", first, "TUTORIAL_UNREAD");
    denied("journal.read", {{"typeId", 2}, {"codexId", 401}}, "CODEX_TYPE_MISMATCH");
    denied("journal.read", {{"typeId", 1}, {"codexId", 888}}, "UNKNOWN_CODEX");
    denied("journal.claim", take, "TUTORIAL_UNREAD");
    denied("journal.claim", {{"tutorialIds", Json::array({1, 1})}}, "DUPLICATE_ID");
    denied("journal.claim", {{"tutorialIds", Json::array({999})}}, "UNKNOWN_TUTORIAL_REWARD");
    denied("journal.claim", {{"tutorialIds", Json::array()}}, "INVALID_BATCH");
    denied("journal.claim", {{"tutorialIds", Json::array({1})}, {"items", {{"110", 90}}}}, "INVALID_FIELDS");
    denied("journal.set", {{"key", 24}, {"value", 1}}, "UNKNOWN_JOURNAL_OPTION");
    denied("journal.set", {{"key", 9001}, {"value", 2}}, "OUT_OF_RANGE");
    denied("journal.set", {{"key", 9001}, {"value", true}}, "INVALID_NUMBER");
    state["onboarding"]["tutorials"]["1"] = now;
    denied("journal.read", first, "CODEX_LOCKED");
    state["scene"]["sceneId"] = 1;
    state["scene"]["entities"]["11"] = {{"spawnedAt", now}};
    denied("journal.read", first, "CODEX_LOCKED");
    state["scene"]["entities"]["11"]["usedAt"] = now;
    state["scene"]["sceneId"] = 2;
    denied("journal.read", first, "CODEX_LOCKED");
    state["scene"]["visited"]["1"] = true;
    run("journal.read", first);
    const auto archived = state;
    ++now;
    run("journal.read", first);
    require(state == archived && points().empty());
    state["onboarding"]["tutorials"]["2"] = now;
    denied("journal.read", second, "CODEX_LOCKED");
    denied("journal.claim", take, "CODEX_READ_REQUIRED");
    const auto before = state;
    const auto point = Json::array({1});
    require(points() == point && state == before);
    state["facilities"]["vehicle"]["aboard"] = true;
    require(points().empty());
    state.erase("facilities");
    state["hazards"]["active"] = empty;
    require(points().empty());
    state.erase("hazards");
    run("journal.set", hints_off);
    require(points().empty() && state.at("profile") == before.at("profile"));
    denied("journal.read", second, "CODEX_LOCKED");
    run("journal.set", hints_on);
    require(points() == point);
    rules["trials"]["301"]["startAt"] = now + 1;
    require(points().empty());
    rules["trials"]["301"]["startAt"] = now;
    rules["trials"]["301"]["endAt"] = now + 1;
    require(points() == point);
    ++now;
    require(points().empty());
    rules["trials"]["301"].erase("endAt");
    rules["combat"]["encounters"]["1"]["minLevel"] = 2;
    require(points().empty());
    rules["combat"]["encounters"]["1"].erase("minLevel");
    state["trials"]["records"]["301"] = {{"period", 0}, {"attempts", 5}, {"wins", 0}};
    require(points().empty());
    now += 86400;
    require(points() == point);
    state["trials"]["records"]["301"]["wins"] = 1;
    require(points().empty());
    run("journal.read", second);
    state["stories"]["1"]["completedAt"] = now;
    denied("journal.read", third, "CODEX_LOCKED");
    state["combat"]["records"]["1"]["wins"] = 1;
    run("journal.read", third);
    state = Json::parse(state.dump());
    rules["journal"]["entries"]["401"]["avatarId"] = 8;
    denied("journal.claim", take, "CODEX_LOCKED");
    rules["journal"]["entries"]["401"].erase("avatarId");
    rules["economy"]["slots"] = 2;
    denied("journal.claim", take, "INVENTORY_FULL");
    rules["economy"]["slots"] = 3;
    rules["economy"]["stackLimit"] = 2;
    state["inventory"]["102"] = 2;
    denied("journal.claim", take, "STACK_LIMIT");
    state["inventory"].erase("102");
    require(!state.at("journal").contains("claims"));
    run("journal.claim", take);
    require(state.at("inventory") == Json({{"101", 2}, {"102", 1}, {"109", 1}}));
    require(state.at("journal").at("claims") == Json({{"1", now}, {"2", now}}));
    denied("journal.claim", take, "REWARD_ALREADY_CLAIMED");
    --now;
    denied("journal.set", hints_on, "CLOCK_ROLLBACK");
}
