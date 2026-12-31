#include "example_rules.hpp"

#include <io/xiaohua/domain/players.hpp>
#include <io/xiaohua/domain/progression.hpp>

namespace {
using namespace io::xiaohua;
using namespace io::xiaohua::testing;

template<class F>
void reject(string_view expected, F&& run, std::source_location at = std::source_location::current()) {
    try {
        run();
    } catch (const domain::Error& error) {
        if (expected == error.what()) return;
        throw std::runtime_error("Unexpected error at line " + std::to_string(at.line()) + ": " + error.what());
    }
    throw std::runtime_error("Expected rejection at line " + std::to_string(at.line()));
}

Json data() { return examples({"workshop.json"}); }
Json player() {
    return {{"profile", {{"level", 1}}}, {"inventory", empty},
            {"world", {{"avatars", {{"7", empty}}}}}};
}

void validate() {
    auto invalid = [](auto change, string_view expected) {
        auto doc = data();
        change(doc);
        reject(expected, [&] { domain::Rules check(doc); });
    };
    invalid([](Json& doc) { doc["progression"]["player"]["experienceEvents"]["4"]["id"] = 999; },
            "UNKNOWN_EXP_EVENT");
    invalid([](Json& doc) {
        auto& events = doc["progression"]["player"]["experienceEvents"];
        events["2"] = events.at("3");
    }, "DUPLICATE_EXP_EVENT");
    invalid([](Json& doc) { doc["progression"]["player"]["sources"].erase("2"); }, "UNKNOWN_EXP_SOURCE");
    invalid([](Json& doc) { doc["progression"]["avatar"]["targetMaterial"] = 999; }, "UNKNOWN_EXP_MATERIAL");
    invalid([](Json& doc) { doc["world"]["quests"]["1"]["title"] = " "; }, "EMPTY_TEXT");
    invalid([](Json& doc) { doc["world"]["achievements"]["1"]["text"] = std::string(241, 'z'); }, "TEXT_TOO_LONG");
    invalid([](Json& doc) { doc["world"]["achievementGroups"]["1"]["requires"] = {1, 1}; }, "INVALID_PREREQUISITES");
    invalid([](Json& doc) { doc["world"]["achievementGroups"]["1"]["requires"] = {42}; }, "INVALID_PREREQUISITES");
}

void limits() {
    auto state = player();
    const auto doc = data();
    const domain::Signals victory{{"combat.win", 1}}, batch{{"combat.win", 1, 50}, {"combat.win", 1}};
    const auto& profile = state.at("profile");
    auto grant = [&](const auto& signals, std::int64_t now) { domain::progression::after(state, signals, doc, now); };
    grant(batch, 1000);
    require(profile.at("level") == 2 && profile.at("exp") == 0);
    grant(victory, 1000);
    require(profile.at("exp") == 10);
    grant(victory, 71999);
    require(profile.at("level") == 2 && profile.at("exp") == 10);
    grant(victory, 72000);
    require(profile.at("level") == 3 && profile.at("exp") == 0);
    reject("CLOCK_ROLLBACK", [&] { grant(victory, 71999); });
    grant(victory, 72001);
    grant(domain::Signals{{"quest.claim", 1}}, 72002);
    require(profile.at("level") == 4);
    const auto before = state;
    grant(victory, 200000);
    require(before == state);
}

void training() {
    auto rules = data();
    rules["progression"]["avatar"]["materials"]["105"]["exp"] = 31;
    const domain::Rules campaign(rules);
    auto state = player();
    state["inventory"]["105"] = 1;
    auto advance = [&](int level) {
        campaign.apply(state, "avatar.advance", {{"avatarId", 7}, {"targetLevel", level}}, 600, false);
    };
    advance(2);
    const auto& member = state.at("world").at("avatars").at("7");
    require(member.at("level") == 2 && member.at("exp") == 21);
    require(state.at("inventory").empty());
    advance(3);
    require(member.at("level") == 3 && member.at("exp") == 1);
    reject("INVALID_TARGET_LEVEL", [&] { advance(4); });
    reject("ADMIN_REQUIRED", [&] { campaign.apply(state, "player.exp", {{"id", 1}}, 600, false); });
    reject("INVALID_FIELDS", [&] {
        campaign.apply(state, "avatar.advance", {{"avatarId", 7}, {"targetLevel", 4}, {"items", empty}}, 600, false);
    });
}

void frozen() {
    auto doc = data();
    auto state = player();
    const domain::Rules original(doc);
    original.apply(state, "achievement.progress", {{"achievementId", 1}, {"progress", 1}}, 1, true);
    const Json group{{"groupId", 1}};
    require(state.at("world").at("achievementGroups").at("1").at("pendingRewards").at("105") == 6);
    doc["world"]["achievementGroups"]["1"]["rewards"]["105"] = 99;
    const domain::Rules changed(doc);
    changed.apply(state, "achievement.group.claim", group, 2, false);
    require(state.at("inventory").at("105") == 6);
    reject("REWARD_ALREADY_CLAIMED", [&] { changed.apply(state, "achievement.group.claim", group, 3, false); });
}
} // namespace

int main() {
    validate();
    limits();
    training();
    frozen();
}
