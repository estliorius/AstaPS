#include <io/xiaohua/domain/progression.hpp>

#include <filesystem>
#include <fstream>
#include <iostream>
#include <source_location>

namespace {
using namespace io::xiaohua::domain;

void require(bool condition, std::source_location at = std::source_location::current()) {
    if (!condition) throw std::runtime_error("Progression test failed at line " + std::to_string(at.line()));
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
    std::ifstream file(std::filesystem::path(__FILE__).parent_path().parent_path() / "examples" / "progression.json");
    require(file.good());
    auto rules = Json::parse(file);
    progression::validate(rules);
    return rules;
}

const Json first = {{"avatarId", 1}};
const Json source = {{"id", 1}};

Json upgrade(const Json& items) {
    return {{"avatarId", 1}, {"items", items}};
}

struct Player {
    Json state = {{"profile", {{"level", 1}, {"nickname", "Test"}}}, {"inventory", Json::object()},
                  {"world", {{"avatars", {{"1", {{"obtainedAt", 12}}}}}, {"activeAvatarId", 1}}}};
    Json rules = example();
    std::int64_t now = 123;
    Json& avatar() { return state.at("world").at("avatars").at("1"); }
    Json& inventory() { return state.at("inventory"); }
    Json& profile() { return state.at("profile"); }

    void run(std::string_view action, const Json& args, bool admin = false) {
        require(progression::apply(state, action, args, rules, now, admin));
    }

    void denied(std::string_view code, std::string_view action, const Json& args, bool admin = false,
                std::source_location at = std::source_location::current()) {
        const auto previous = state;
        reject(code, [&] { run(action, args, admin); }, at);
        require(state == previous, at);
    }
};

void validation() {
    const auto empty = Json::object();
    progression::validate(empty);
    require(progression::catalog(empty) == empty);
    reject("INVALID_RULES", [] { progression::validate(Json::array()); });
    const auto original = example();
    require(progression::catalog(original) == original.at("progression"));
    auto invalid = [&](const char* path, const Json& value, std::string_view code,
                       std::source_location at = std::source_location::current()) {
        auto rules = original;
        rules[Json::json_pointer(path)] = value;
        reject(code, [&] { progression::validate(rules); }, at);
    };
    invalid("/progression", nullptr, "INVALID_SECTION");
    invalid("/progression/maxLevel", 5, "INVALID_FIELDS");
    invalid("/progression/player", empty, "MISSING_FIELD");
    invalid("/progression/player/sources", empty, "INVALID_EXP_SOURCES");
    invalid("/progression/player/sources/0", 1, "INVALID_ID");
    invalid("/progression/player/sources/2", UINT64_MAX, "INVALID_NUMBER");
    invalid("/progression/player/exp", Json::array(), "INVALID_EXP_CURVE");
    invalid("/progression/player/exp", Json::array_t(255, 10), "INVALID_EXP_CURVE");
    invalid("/progression/player/exp/0", 10.0, "INVALID_NUMBER");
    invalid("/progression/player/rewards/1", empty, "INVALID_REWARD_LEVEL");
    invalid("/progression/player/rewards/5", empty, "INVALID_REWARD_LEVEL");
    invalid("/progression/player/rewards/2/items", empty, "INVALID_ITEMS");
    invalid("/progression/player/rewards/2/rewardId", 0, "OUT_OF_RANGE");
    invalid("/progression/avatar/exp/1", 0, "OUT_OF_RANGE");
    invalid("/progression/avatar/materials", empty, "INVALID_EXP_MATERIALS");
    invalid("/progression/avatar/materials/010", empty, "INVALID_ID");
    invalid("/progression/avatar/materials/101/exp", -1, "OUT_OF_RANGE");
    invalid("/progression/avatar/materials/101/cost/102", false, "INVALID_NUMBER");
    invalid("/progression/avatar/materials/101/cost/101", INT32_MAX, "STACK_LIMIT");
    invalid("/progression/avatar/materials/101/extra", true, "INVALID_FIELDS");
    invalid("/progression/avatar/promotions", empty, "INVALID_PROMOTIONS");
    invalid("/progression/avatar/promotions/0/level", 4, "OUT_OF_RANGE");
    invalid("/progression/avatar/promotions/0/minPlayerLevel", 256, "OUT_OF_RANGE");
    invalid("/progression/avatar/promotions/0/cost", empty, "INVALID_ITEMS");
    invalid("/progression/avatar/promotions/1", original.at("progression").at("avatar").at("promotions").at(0),
            "OUT_OF_RANGE");
    invalid("/economy/slots", 1, "INVENTORY_FULL");
}

void permissions() {
    Player p;
    const auto initial = p.state;
    require(!progression::apply(p.state, "avatar.grant", first, p.rules, p.now, true));
    require(!progression::apply(p.state, "player.level", source, p.rules, p.now, false));
    require(initial == p.state);
    p.denied("ADMIN_REQUIRED", "player.exp", source);
    p.denied("ADMIN_REQUIRED", "player.exp", {{"id", 1}, {"admin", true}});
    p.denied("INVALID_FIELDS", "player.exp", {{"id", 1}, {"exp", 100}}, true);
    p.denied("UNKNOWN_EXP_SOURCE", "player.exp", {{"id", 90}}, true);
    p.denied("INVALID_FIELDS", "avatar.promote", {{"avatarId", 1}, {"cost", 0}});
    p.denied("INVALID_FIELDS", "avatar.upgrade", {{"avatarId", 1}, {"items", {{"101", 1}}}, {"exp", 100}});
    p.denied("AVATAR_NOT_OWNED", "avatar.promote", {{"avatarId", 2}}, true);
    p.denied("INVALID_NUMBER", "avatar.promote", {{"avatarId", UINT64_MAX}});
    p.denied("INVALID_ITEMS", "avatar.upgrade", upgrade(Json::object()));
    Json many = Json::object();
    for (int id = 1; id <= 33; ++id) many[std::to_string(id)] = 1;
    p.denied("INVALID_ITEMS", "avatar.upgrade", upgrade(many));
    p.denied("INVALID_ID", "avatar.upgrade", upgrade({{"01", 1}}));
    p.denied("INVALID_NUMBER", "avatar.upgrade", upgrade({{"101", UINT64_MAX}}));
    p.denied("OUT_OF_RANGE", "avatar.upgrade", upgrade({{"101", -1}}));
    p.denied("UNKNOWN_EXP_MATERIAL", "avatar.upgrade", upgrade({{"102", 1}}));
    p.now = -1;
    p.denied("INVALID_TIME", "avatar.promote", first);
    p.now = 253402300800;
    p.denied("INVALID_TIME", "player.exp", source, true);
    p.now = 0;
    p.rules = Json::object();
    p.denied("PROGRESSION_DISABLED", "player.exp", source, true);
    p.denied("PROGRESSION_DISABLED", "avatar.upgrade", upgrade({{"101", 1}}));
    p.state.erase("world");
    p.rules = example();
    p.denied("AVATAR_NOT_OWNED", "avatar.upgrade", upgrade({{"101", 1}}));
}

void rewards() {
    Player p;
    const Json second = {{"level", 2}}, third = {{"level", 3}};
    p.denied("REWARD_NOT_READY", "player.level.claim", second);
    p.profile()["exp"] = 3;
    p.run("player.exp", source, true);
    require(p.profile().at("level") == 3 && p.profile().at("exp") == 3 && p.profile().at("nickname") == "Test");
    require(p.profile().at("levelRewards").size() == 2);
    p.rules["progression"]["player"]["rewards"]["2"]["items"]["104"] = 10;
    p.rules["economy"]["slots"] = 1;
    p.inventory()["105"] = 1;
    p.denied("INVENTORY_FULL", "player.level.claim", second);
    p.inventory().clear();
    p.run("player.level.claim", second);
    require(p.inventory() == Json{{"104", 1}});
    require(p.profile().at("levelRewards").at("2") == Json{{"rewardId", 12}, {"claimedAt", 123}});
    p.denied("REWARD_ALREADY_CLAIMED", "player.level.claim", second);
    // A profile reset by an operator must not let the player earn a second copy.
    p.profile()["level"] = 1;
    p.run("player.exp", source, true);
    p.denied("REWARD_ALREADY_CLAIMED", "player.level.claim", second);
    p.run("player.exp", source, true);
    require(p.profile().at("level") == 4 && p.profile().at("exp") == 3);
    p.denied("LEVEL_LIMIT", "player.exp", source, true);
    p.rules = Json::object();
    p.inventory()["103"] = INT32_MAX;
    p.denied("STACK_LIMIT", "player.level.claim", third);
    p.inventory().clear();
    p.run("player.level.claim", third);
    require(p.inventory() == Json{{"103", 1}});
    p.denied("REWARD_ALREADY_CLAIMED", "player.level.claim", third);
}

void training() {
    Player p;
    auto batch = upgrade({{"101", 3}, {"105", 1}});
    p.inventory() = {{"101", 3}, {"102", 2}, {"105", 1}};
    p.denied("PROMOTION_LOCKED", "avatar.promote", first);
    p.denied("INSUFFICIENT_ITEMS", "avatar.upgrade", batch);
    p.inventory()["102"] = 3;
    p.run("avatar.upgrade", batch);
    require(p.inventory().empty());
    require(p.avatar() == Json{{"obtainedAt", 12}, {"level", 3}, {"exp", 5}, {"promoteLevel", 0}});
    p.denied("LEVEL_LIMIT", "avatar.upgrade", batch);
    p.denied("PROMOTION_LOCKED", "avatar.promote", first);
    p.run("player.exp", source, true);
    p.denied("INSUFFICIENT_ITEMS", "avatar.promote", first);
    p.run("player.level.claim", {{"level", 3}});
    p.run("avatar.promote", first);
    require(p.inventory().empty() && p.avatar().at("promoteLevel") == 1 && p.avatar().at("exp") == 5);
    p.denied("PROMOTION_LIMIT", "avatar.promote", first);
    p.inventory()["105"] = 5;
    p.run("avatar.upgrade", upgrade({{"105", 5}}));
    require(p.avatar().at("level") == 4 && p.avatar().at("exp") == 0 && p.inventory().empty());
    p.denied("LEVEL_LIMIT", "avatar.upgrade", batch);
}

void multiple_promotions() {
    Player p;
    auto& avatar = p.rules["progression"]["avatar"];
    avatar["promotions"] = {{{"level", 2}, {"cost", {{"103", 1}}}}, {{"level", 3}, {"cost", {{"103", 2}}}}};
    avatar["materials"]["105"]["cost"] = {{"101", 1}, {"102", 2}};
    progression::validate(p.rules);
    p.inventory() = {{"101", 7}, {"102", 8}, {"103", 3}, {"105", 2}};
    const auto batch = upgrade({{"101", 5}, {"105", 2}});
    p.denied("INSUFFICIENT_ITEMS", "avatar.upgrade", batch);
    p.inventory()["102"] = 9;
    p.run("avatar.upgrade", batch);
    require(p.inventory() == Json{{"103", 3}});
    require(p.avatar().at("level") == 2 && p.avatar().at("exp") == 50);
    p.run("avatar.promote", first);
    require(p.avatar().at("level") == 3 && p.avatar().at("exp") == 30 && p.avatar().at("promoteLevel") == 1);
    require(p.inventory() == Json{{"103", 2}});
    p.run("avatar.promote", first);
    require(p.avatar().at("level") == 4 && p.avatar().at("exp") == 0 && p.avatar().at("promoteLevel") == 2);
    require(p.inventory().empty());
}

void migration() {
    Player p;
    p.profile()["level"] = 2;
    p.avatar() = {{"level", 2}, {"exp", 15}, {"promoteLevel", 0}, {"obtainedAt", 8},
                  {"fetterLevel", 4}, {"fetterExp", 90}};
    p.inventory() = {{"105", 7}, {"103", 1}};
    p.run("player.exp", source, true);
    p.denied("REWARD_NOT_READY", "player.level.claim", {{"level", 2}});
    require(p.profile().at("level") == 3 && p.profile().at("exp") == 10);
    p.run("avatar.upgrade", upgrade({{"105", 7}}));
    require(p.avatar().at("level") == 3 && p.avatar().at("exp") == 30);
    p.run("avatar.promote", first);
    require(p.avatar() == Json{{"level", 4}, {"exp", 0}, {"promoteLevel", 1}, {"obtainedAt", 8},
                               {"fetterLevel", 4}, {"fetterExp", 90}});
    p.avatar()["level"] = INT32_MAX;
    p.denied("INCOMPATIBLE_PROGRESSION", "avatar.upgrade", upgrade({{"105", 1}}));
    p.avatar()["level"] = 1;
    p.denied("INCOMPATIBLE_PROGRESSION", "avatar.promote", first);
    p.avatar()["promoteLevel"] = INT32_MAX;
    p.denied("INCOMPATIBLE_PROGRESSION", "avatar.promote", first);
    p.profile().erase("level");
    p.denied("INCOMPATIBLE_PROGRESSION", "player.exp", source, true);
}

void boundaries() {
    Player p;
    auto& avatar = p.rules["progression"]["avatar"];
    avatar.erase("promotions");
    avatar["materials"]["101"]["exp"] = INT32_MAX;
    avatar["materials"]["105"]["cost"]["102"] = 1;
    progression::validate(p.rules);
    p.denied("EXP_OVERFLOW", "avatar.upgrade", upgrade({{"101", INT32_MAX}}));
    p.denied("EXP_OVERFLOW", "avatar.upgrade", upgrade({{"101", 2}}));
    p.denied("STACK_LIMIT", "avatar.upgrade", upgrade({{"105", INT32_MAX}, {"101", 1}}));
    auto& player = p.rules["progression"]["player"];
    player["exp"] = Json::array_t(254, INT32_MAX);
    player["sources"]["1"] = INT32_MAX;
    avatar["exp"] = player["exp"];
    progression::validate(p.rules);
    p.inventory() = {{"101", 254}, {"102", 254}};
    p.run("avatar.upgrade", upgrade({{"101", 254}}));
    require(p.avatar().at("level") == 255 && p.avatar().at("exp") == 0 && p.inventory().empty());
    p.profile()["exp"] = INT32_MAX;
    p.run("player.exp", source, true);
    require(p.profile().at("level") == 3 && p.profile().at("exp") == 0);
}
} // namespace

int main() {
    try {
        validation();
        permissions();
        rewards();
        training();
        multiple_promotions();
        migration();
        boundaries();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
