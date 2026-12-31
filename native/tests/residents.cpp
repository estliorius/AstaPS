#include "example_rules.hpp"
#include <io/xiaohua/domain/housing.hpp>
#include <io/xiaohua/domain/residents.hpp>
#include <io/xiaohua/domain/training.hpp>

using namespace io::xiaohua;
using namespace io::xiaohua::testing;

int main() {
    auto rules = examples({"housing.json", "training.json", "residents.json"});
    domain::residents::validate(empty);
    domain::housing::validate(rules);
    domain::training::validate(rules);
    domain::residents::validate(rules);
    require(domain::residents::catalog(rules) == rules.at("residents"));
    auto malformed = [&](const Json& bad, string_view code) {
        try {
            domain::residents::validate(bad);
            require(false);
        } catch (const domain::Error& error) {
            require(code == error.what());
        }
    };
    auto bad = rules;
    bad["residents"]["events"]["91"]["requiresEvent"] = 92;
    malformed(bad, "RESIDENT_EVENT_CYCLE");
    bad = rules;
    bad["residents"]["events"]["91"]["furnitureId"] = 999;
    malformed(bad, "UNKNOWN_FURNITURE");
    bad = rules;
    bad["residents"]["daily"]["911"] = bad.at("residents").at("daily").at("901");
    malformed(bad, "DUPLICATE_RESIDENT_TALK");
    bad = rules;
    bad["residents"]["daily"]["901"]["avatarId"] = 8;
    malformed(bad, "FRIENDSHIP_DISABLED");

    auto state = Json::parse(R"({"inventory":{"42":3},"world":{"avatars":{"7":{}}}})");
    std::int64_t now = 100;
    auto run = [&](string_view name, const Json& args = empty) {
        if (domain::residents::apply(state, name, args, rules, now, false)) return;
        if (domain::housing::apply(state, name, args, rules, now, false)) return;
        require(domain::training::apply(state, name, args, rules, false));
    };
    auto denied = [&](string_view name, const Json& args, string_view code,
                      std::source_location at = std::source_location::current()) {
        const auto before = state;
        try {
            run(name, args);
        } catch (const domain::Error& error) {
            if (code != error.what()) throw;
            require(state == before, at);
            return;
        }
        require(false, at);
    };
    const Json daily{{"avatarId", 7}, {"talkId", 901}}, first{{"eventId", 91}}, second{{"eventId", 92}};
    const Json summon{{"avatarId", 7}, {"eventId", 91}, {"guid", 1}};
    const Json follow{{"avatarId", 7}, {"eventId", 92}, {"guid", 2}};
    const Json choose{{"avatarId", 7}, {"talkId", 911}}, claim{{"avatarId", 7}, {"eventId", 91}};
    denied("residents.talk", daily, "HOME_REQUIRED");
    run("home.enter");
    denied("residents.summon", summon, "RESIDENT_FURNITURE_REQUIRED");
    denied("residents.summon", follow, "RESIDENT_EVENT_LOCKED");
    state["world"]["avatars"].erase("7");
    denied("residents.talk", daily, "AVATAR_NOT_OWNED");
    state["world"]["avatars"]["7"] = empty;
    for (int item : {801, 802}) run("home.make", {{"furnitureId", item}});
    now += 10;
    for (int item : {801, 802}) run("home.take", {{"furnitureId", item}, {"slotId", item - 800}});
    auto layout = Json::parse(R"({"placements":[{"furnitureId":801,"x":1,"z":1,"rotation":0},
                                               {"furnitureId":802,"x":2,"z":1,"rotation":0}]})");
    auto arrange = [&] {
        run("home.edit", {{"enabled", true}});
        denied("residents.talk", daily, "HOME_EDIT_ACTIVE");
        run("home.editReady");
        run("home.arrange", layout);
        run("home.edit", {{"enabled", false}});
    };
    arrange();
    run("residents.summon", summon);
    denied("residents.summon", summon, "RESIDENT_EVENT_ACTIVE");
    denied("residents.finish", first, "RESIDENT_TALK_REQUIRED");
    run("residents.talk", choose);
    denied("residents.talk", {{"avatarId", 7}, {"talkId", 912}}, "RESIDENT_TALK_SELECTED");
    denied("residents.finish", first, "INSUFFICIENT_ITEMS");
    layout["placements"][0]["x"] = 0;
    arrange();
    denied("residents.finish", first, "RESIDENT_FURNITURE_REQUIRED");
    run("residents.cancel", first);
    run("residents.summon", summon);
    now = state.at("residents").at("active").at("expiresAt").get<std::int64_t>();
    denied("residents.talk", choose, "RESIDENT_EVENT_EXPIRED");
    run("residents.summon", summon);
    run("residents.talk", daily);
    denied("residents.talk", daily, "RESIDENT_ALREADY_TALKED");
    run("residents.talk", choose);
    state["inventory"]["101"] = 1;
    // Reloading the offer cannot alter either side of an accepted trade.
    rules["residents"]["events"]["91"]["choices"]["911"]["cost"]["101"] = 2;
    rules["residents"]["events"]["91"]["choices"]["911"]["rewards"]["102"] = 9;
    run("residents.finish", first);
    require(!state.at("inventory").contains("101"));
    denied("residents.finish", first, "RESIDENT_EVENT_REQUIRED");
    denied("residents.summon", summon, "RESIDENT_REWARD_PENDING");
    denied("residents.claim", {{"avatarId", 8}, {"eventId", 91}}, "RESIDENT_AVATAR_MISMATCH");
    rules["residents"]["storeLimit"] = 9;
    denied("residents.claim", claim, "RESIDENT_STORE_FULL");
    rules["residents"]["storeLimit"] = 30;
    rules["economy"] = {{"stackLimit", 1}};
    denied("residents.claim", claim, "STACK_LIMIT");
    rules.erase("economy");
    run("residents.claim", claim);
    require(state.at("inventory").at("102") == 2 && state.at("residents").at("balances").at("7") == 10);
    denied("residents.claim", claim, "REWARD_ALREADY_CLAIMED");
    denied("residents.summon", follow, "FRIENDSHIP_LEVEL_REQUIRED");
    denied("residents.collect", {{"exp", 100}}, "INVALID_FIELDS");
    run("residents.collect");
    require(state.at("world").at("avatars").at("7").at("fetterLevel") == 2);
    denied("residents.collect", empty, "NO_RESIDENT_EXP");
    run("avatar.friendship.claim", {{"avatarId", 7}, {"level", 2}});
    require(state.at("inventory").at("504") == 1);
    run("residents.summon", follow);
    run("residents.talk", {{"avatarId", 7}, {"talkId", 921}});
    run("residents.finish", second);
    now = 72000;
    run("residents.claim", {{"avatarId", 7}, {"eventId", 92}});
    run("residents.talk", daily);
    require(state.at("inventory").at("104") == 1);
    run("residents.collect");
    --now;
    denied("residents.talk", daily, "CLOCK_ROLLBACK");

    // Last daily grant is clipped to the cap. Subsequent conversations
    // remain available without creating unusable experience.
    now += 86401;
    state["world"]["avatars"]["7"]["fetterLevel"] = 3;
    state["world"]["avatars"]["7"]["fetterExp"] = 29;
    run("residents.talk", daily);
    require(state.at("residents").at("balances").at("7") == 1);
    run("residents.collect");
    require(state.at("world").at("avatars").at("7").at("fetterLevel") == 4);
    now += 86400;
    run("residents.talk", daily);
    denied("residents.collect", empty, "NO_RESIDENT_EXP");
}
