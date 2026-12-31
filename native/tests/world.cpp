#include <io/xiaohua/domain/world.hpp>

#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <source_location>

namespace {
using namespace io::xiaohua::domain;

void require(bool ok, std::source_location at = std::source_location::current()) {
    if (!ok) throw std::runtime_error("World test failed at line " + std::to_string(at.line()));
}

template<typename F>
void reject(std::string_view expected, F&& run, std::source_location at = std::source_location::current()) {
    try {
        run();
    } catch (const Error& error) {
        if (expected == error.what()) return;
        throw std::runtime_error("Unexpected error at line " + std::to_string(at.line()) + ": " + error.what());
    }
    throw std::runtime_error("Expected rejection at line " + std::to_string(at.line()));
}

Json example() {
    const auto root = std::filesystem::path(__FILE__).parent_path().parent_path();
    std::ifstream file(root / "examples" / "world.json");
    require(file.good());
    auto rules = Json::parse(file);
    world::validate(rules);
    return rules;
}

struct Player {
    Json state = {{"inventory", Json::object()}};
    Json rules = example();
    std::int64_t now = 123;

    void run(std::string_view action, const Json& args, bool admin = false) {
        // Mirror the repository transaction. Failed actions discard the candidate.
        auto candidate = state;
        require(world::apply(candidate, action, args, rules, now, admin));
        state.swap(candidate);
    }

    void denied(std::string_view code, std::string_view action, const Json& args, bool admin = false,
                std::source_location at = std::source_location::current()) {
        reject(code, [&] { run(action, args, admin); }, at);
    }
};

void validation() {
    const auto empty = Json::object();
    world::validate(empty);
    require(world::catalog(empty) == empty);
    const auto original = example();
    require(world::catalog(original) == original.at("world"));
    auto invalid = [&](const char* path, const Json& bad, std::string_view code,
                       std::source_location at = std::source_location::current()) {
        auto rules = original;
        rules[Json::json_pointer(path)] = bad;
        reject(code, [&] { world::validate(rules); }, at);
    };
    invalid("/world", nullptr, "INVALID_WORLD_RULES");
    invalid("/world/quests/01", empty, "INVALID_ID");
    invalid("/world/quests/1/target", UINT64_MAX, "INVALID_NUMBER");
    invalid("/world/quests/1/target", 0, "OUT_OF_RANGE");
    invalid("/world/quests/1/target", 1.5, "INVALID_NUMBER");
    invalid("/world/quests/1/rewards/101", 0, "OUT_OF_RANGE");
    invalid("/world/quests/1/rewards/00", 1, "INVALID_ID");
    invalid("/economy/stackLimit", 1, "STACK_LIMIT");
    invalid("/world/quests/1/requires", {2}, "CYCLIC_PREREQUISITES");
    invalid("/world/quests/2/requires", {1, 1}, "INVALID_PREREQUISITES");
    invalid("/world/quests/2/require", {1}, "UNKNOWN_WORLD_FIELD");
    invalid("/world/achievements/1/requires", {1}, "CYCLIC_PREREQUISITES");
    invalid("/world/achievements/1/requiresQuests", {99}, "INVALID_PREREQUISITES");
    invalid("/world/scenes/1/points", empty, "INVALID_WAYPOINT_COUNT");
    invalid("/world/scenes/1/points/2/locked", 1, "INVALID_LOCK");
    invalid("/world/scenes/1/points/1/position", {1, 2}, "INVALID_POSITION");
    invalid("/world/scenes/1/points/1/position", {1, 2, 1000001}, "INVALID_POSITION");
    invalid("/world/scenes/1/points/1/position", {1, 2, std::numeric_limits<double>::quiet_NaN()}, "INVALID_POSITION");

    // Exercise the nonrecursive dependency walk, including the maximum chain.
    Json rules;
    auto& goals = rules["world"]["quests"];
    for (int id = 1; id <= 8192; ++id) {
        auto& goal = goals[std::to_string(id)];
        goal["target"] = 1;
        if (id > 1) goal["requires"] = {id - 1};
    }
    world::validate(rules);
    goals["1"]["requires"] = {8192};
    reject("CYCLIC_PREREQUISITES", [&] { world::validate(rules); });
    goals["8193"]["target"] = 1;
    reject("TOO_MANY_GOALS", [&] { world::validate(rules); });
}

void permissions() {
    Player p;
    const auto initial = p.state;
    require(!world::apply(p.state, "unknown", Json::object(), p.rules, p.now, false));
    for (auto action : {"waypoint.unlock", "quest.progress", "achievement.progress", "avatar.grant"})
        p.denied("ADMIN_REQUIRED", action, {{"admin", true}});
    p.denied("INVALID_ARGUMENTS", "quest.accept", {{"questId", 1}, {"progress", 2}});
    p.denied("INVALID_ARGUMENTS", "quest.claim", {{"questId", 1}, {"rewards", {{"5", 300}}}});
    p.denied("UNKNOWN_QUEST", "quest.accept", {{"questId", 66}});
    p.denied("INVALID_NUMBER", "quest.accept", {{"questId", UINT64_MAX}});
    p.denied("OUT_OF_RANGE", "quest.accept", {{"questId", -1}});
    p.denied("INVALID_ARGUMENTS", "waypoint.teleport", {{"sceneId", 1}, {"pointId", 1}, {"position", {0, 0, 0}}});
    p.denied("UNKNOWN_SCENE", "waypoint.unlock", {{"sceneId", 2}, {"pointId", 1}}, true);
    p.denied("UNKNOWN_WAYPOINT", "waypoint.unlock", {{"sceneId", 1}, {"pointId", 3}}, true);
    p.denied("EMPTY_ROSTER", "team.set", {{"teamId", 1}, {"avatarIds", {1}}});
    require(p.state == initial);
}

void progression() {
    Player p;
    const Json first = {{"questId", 1}}, second = {{"questId", 2}}, achievement = {{"achievementId", 1}};
    const Json advance = {{"questId", 1}, {"progress", 1}};
    p.denied("QUEST_NOT_ACCEPTED", "quest.progress", advance, true);
    p.denied("PREREQUISITE_NOT_MET", "quest.accept", second);
    p.denied("PREREQUISITE_NOT_MET", "achievement.progress", {{"achievementId", 1}, {"progress", 1}}, true);
    p.run("quest.accept", first);
    p.run("quest.progress", advance, true);
    p.denied("REWARD_NOT_READY", "quest.claim", first);
    p.denied("PREREQUISITE_NOT_MET", "quest.accept", second);
    auto snapshot = p.state;
    p.now = 333;
    p.run("quest.accept", first);
    p.run("quest.progress", advance, true);
    require(p.state == snapshot);
    p.rules["world"]["quests"]["1"]["target"] = 10;
    p.run("quest.progress", {{"questId", 1}, {"progress", 3}}, true);
    require(p.state.at("world").at("quests").at("1").at("progress") == 2);
    // A finished quest can open its successor even while the reward is pending.
    p.run("quest.accept", second);
    p.run("quest.progress", {{"questId", 2}, {"progress", 1}}, true);
    p.run("quest.claim", second);
    p.rules["world"]["quests"]["1"]["rewards"]["101"] = 99;
    p.state["inventory"]["101"] = INT32_MAX;
    p.denied("STACK_LIMIT", "quest.claim", first);
    p.state["inventory"].clear();
    p.run("quest.claim", first);
    require(p.state.at("inventory") == Json{{"101", 1}});
    p.run("quest.progress", advance, true);
    p.denied("REWARD_ALREADY_CLAIMED", "quest.claim", first);
    p.denied("REWARD_NOT_READY", "achievement.claim", achievement);
    p.run("achievement.progress", {{"achievementId", 1}, {"progress", INT32_MAX}}, true);
    p.run("achievement.claim", achievement);
    p.denied("REWARD_ALREADY_CLAIMED", "achievement.claim", achievement);
    require(p.state.at("inventory") == Json{{"101", 1}, {"102", 1}});
    const auto& result = p.state.at("world").at("quests").at("1");
    require(result.at("startedAt") == 123 && result.at("completedAt") == 333 &&
            result.at("claimedAt") == 333 && !result.contains("pendingRewards"));
}

void exploration() {
    Player p;
    const Json first = {{"sceneId", 1}, {"pointId", 1}}, second = {{"sceneId", 1}, {"pointId", 2}};
    p.denied("WAYPOINT_LOCKED", "waypoint.teleport", first);
    p.denied("PREREQUISITE_NOT_MET", "waypoint.unlock", second, true);
    p.run("waypoint.unlock", first, true);
    p.run("waypoint.unlock", first, true);
    p.denied("REWARD_ALREADY_CLAIMED", "waypoint.claim", first);
    require(p.state.at("inventory") == Json{{"101", 2}});
    require(p.state.at("world").at("scenes").at("1").at("exploration").at("basisPoints") == 5000);
    p.run("quest.accept", {{"questId", 1}});
    p.run("quest.progress", {{"questId", 1}, {"progress", 2}}, true);
    p.run("waypoint.unlock", second, true);
    p.run("waypoint.teleport", second);
    const auto& w = p.state.at("world");
    require(w.at("location") == Json{{"sceneId", 1}, {"pointId", 2}, {"position", {9, 0, -3.5}}});
    require(w.at("scenes").at("1").at("exploration").at("basisPoints") == 10000);
    auto& scenes = p.rules["world"]["scenes"];
    scenes["2"] = scenes.at("1");
    scenes["1"]["points"]["2"]["locked"] = true;
    p.denied("WAYPOINT_LOCKED", "waypoint.teleport", second);
    p.denied("WAYPOINT_LOCKED", "waypoint.teleport", {{"sceneId", 2}, {"pointId", 1}});

    Player full;
    full.rules["economy"]["slots"] = 1;
    full.state["inventory"]["202"] = 1;
    full.run("waypoint.unlock", first, true);
    full.run("waypoint.teleport", first);
    full.denied("INVENTORY_FULL", "waypoint.claim", first);
    full.state["inventory"].clear();
    full.rules["world"]["scenes"]["1"]["points"]["1"]["rewards"]["101"] = 99;
    full.run("waypoint.unlock", first, true);
    full.run("waypoint.claim", first);
    full.denied("REWARD_ALREADY_CLAIMED", "waypoint.claim", first);
    require(full.state.at("inventory") == Json{{"101", 2}});
}

void discovery() {
    Player p;
    const Json first = {{"sceneId", 1}, {"pointId", 1}}, second = {{"sceneId", 1}, {"pointId", 2}};
    p.denied("NO_ACTIVE_SCENE", "waypoint.discover", first);
    std::ifstream file(std::filesystem::path(__FILE__).parent_path().parent_path() / "examples/scenes.json");
    p.rules.update(Json::parse(file));
    p.denied("NO_ACTIVE_SCENE", "waypoint.discover", first);
    p.state["scene"] = {{"sceneId", 2}, {"position", {0, 0, 0}}, {"lastAt", p.now}};
    p.denied("NO_ACTIVE_SCENE", "waypoint.discover", first);
    p.state["scene"]["sceneId"] = 1;
    p.denied("INVALID_ARGUMENTS", "waypoint.discover", {{"sceneId", 1}, {"pointId", 1}, {"position", {0, 1, 0}}});
    p.state["scene"]["position"] = {1, 1, 2};
    p.denied("WAYPOINT_TOO_FAR", "waypoint.discover", first);
    p.state["scene"]["position"] = {0, 1, UINT64_MAX};
    p.denied("INVALID_NUMBER", "waypoint.discover", first);
    p.state["scene"]["position"] = {0, 1, 2};
    p.run("waypoint.discover", first);
    p.run("waypoint.discover", first);
    require(p.state.at("inventory") == Json{{"101", 2}});
    p.state["scene"]["position"] = {9, 0, -3};
    p.denied("PREREQUISITE_NOT_MET", "waypoint.discover", second);
    p.rules["scenes"]["1"]["requiresFlags"] = Json::array({101});
    p.denied("SCENE_LOCKED", "waypoint.teleport", first);
    p.state["scene"]["flags"]["101"] = true;
    p.run("waypoint.teleport", first);
    require(p.state.at("scene").at("position") == Json::array({9, 0, -3}));
    p.rules["scenes"]["1"]["gateOnly"] = true;
    p.state["scene"]["sceneId"] = 2;
    p.denied("GATE_REQUIRED", "waypoint.teleport", first);
}

void teams() {
    Player p;
    p.rules = Json::object();
    for (int avatar = 1; avatar <= 5; ++avatar) p.run("avatar.grant", {{"avatarId", avatar}}, true);
    p.run("avatar.grant", {{"avatarId", 1}}, true);
    require(p.state.at("world").at("avatars").size() == 5);
    p.denied("UNKNOWN_TEAM", "team.select", {{"teamId", 5}});
    p.denied("INVALID_TEAM_SIZE", "team.set", {{"teamId", 2}, {"avatarIds", Json::array()}});
    p.denied("INVALID_TEAM_SIZE", "team.set", {{"teamId", 2}, {"avatarIds", {1, 2, 3, 4, 5}}});
    p.denied("DUPLICATE_AVATAR", "team.set", {{"teamId", 1}, {"avatarIds", {1, 1}}});
    p.denied("AVATAR_NOT_OWNED", "team.set", {{"teamId", 2}, {"avatarIds", {6}}});
    p.denied("OUT_OF_RANGE", "team.set", {{"teamId", 21}, {"avatarIds", {1}}});
    p.run("team.set", {{"teamId", 20}, {"avatarIds", {2, 3, 4, 5}}});
    p.run("team.rename", {{"teamId", 20}, {"name", "测试"}});
    p.denied("TEXT_TOO_LONG", "team.rename", {{"teamId", 20}, {"name", std::string(17, 'a')}});
    p.denied("NOT_IN_ACTIVE_TEAM", "team.switch", {{"avatarId", 3}});
    require(p.state.at("world").at("activeAvatarId") == 1);
    p.run("team.select", {{"teamId", 20}});
    require(p.state.at("world").at("activeAvatarId") == 2);
    p.run("team.switch", {{"avatarId", 5}});
    p.run("team.set", {{"teamId", 20}, {"avatarIds", {2, 5}}});
    require(p.state.at("world").at("activeAvatarId") == 5);
    p.run("team.set", {{"teamId", 20}, {"avatarIds", {3}}});
    const auto& w = p.state.at("world");
    require(w.at("activeTeamId") == 20 && w.at("activeAvatarId") == 3);
    require(w.at("teams").at("20").at("name") == "测试");
    require(w.at("teams").at("1").at("avatarIds") == Json::array({1}));
    p.denied("DEFAULT_TEAM", "team.remove", {{"teamId", 1}});
    p.denied("ACTIVE_TEAM", "team.remove", {{"teamId", 20}});
    p.denied("UNKNOWN_TEAM", "team.move", {{"sourceId", 1}, {"targetId", 9}});
    p.run("team.add", Json::object());
    p.denied("EMPTY_TEAM", "team.select", {{"teamId", 5}});
    p.run("team.set", {{"teamId", 5}, {"avatarIds", {4}}});
    p.run("team.move", {{"sourceId", 20}, {"targetId", 1}});
    const auto& moved = p.state.at("world");
    require(moved.at("activeTeamId") == 1 && moved.at("activeAvatarId") == 3);
    require(moved.at("teams").size() == 3 && moved.at("teams").at("1").at("name") == "测试");
    require(moved.at("teams").at("5").at("avatarIds") == Json::array({1}));
    require(moved.at("teams").at("20").at("avatarIds") == Json::array({4}));
    p.run("team.move", {{"sourceId", 1}, {"targetId", 20}});
    require(p.state.at("world").at("activeTeamId") == 20);
    p.run("team.remove", {{"teamId", 5}});
    for (int i = 5; i < 20; ++i) {
        p.run("team.add", Json::object());
        require(p.state.at("world").at("teams").contains(std::to_string(i)));
    }
    p.denied("TEAM_LIMIT", "team.add", Json::object());
}
} // namespace

int main() {
    try {
        validation();
        permissions();
        progression();
        exploration();
        discovery();
        teams();
    } catch (const std::exception& ex) {
        std::cerr << ex.what() << '\n';
        return 1;
    }
}
