#include <io/xiaohua/domain/training.hpp>

#include <filesystem>
#include <fstream>
#include <source_location>
#include <stdexcept>

namespace {
using namespace io::xiaohua::domain;

void require(bool ok, std::source_location loc = std::source_location::current()) {
    if (!ok) throw std::runtime_error("Training check failed on line " + std::to_string(loc.line()));
}

template<class Fn>
void rejects(std::string_view code, Fn fn, std::source_location loc = std::source_location::current()) {
    try {
        fn();
    } catch (const Error& error) {
        require(error.what() == code, loc);
        return;
    }
    require(false, loc);
}
} // namespace

int main() {
    std::ifstream input(std::filesystem::path(__FILE__).parent_path().parent_path() / "examples/training.json");
    Json rules = Json::parse(input);
    training::validate(rules);
    require(training::catalog(rules) == rules.at("training"));
    training::validate(Json::object());
    auto& config = rules.at("training").at("7");
    auto& talents = config.at("talents");
    talents.at(1)["id"] = 7101;
    rejects("DUPLICATE_TALENT", [&] { training::validate(rules); });
    talents.at(1)["id"] = 7102;
    auto& step = config.at("skills").at("701").at(0);
    step["extra"] = 1;
    rejects("INVALID_FIELDS", [&] { training::validate(rules); });
    step.erase("extra");
    step["cost"] = Json::object();
    rejects("INVALID_ITEMS", [&] { training::validate(rules); });
    step["cost"] = {{"501", 2}};
    auto& rewards = config.at("friendship").at("rewards");
    rewards["5"] = rewards.at("2");
    rejects("INVALID_REWARD_LEVEL", [&] { training::validate(rules); });
    rewards.erase("5");
    training::validate(rules);

    Json state = {{"inventory", {{"501", 5}, {"502", 1}, {"503", 3}}}};
    auto& avatar = state["world"]["avatars"]["7"] = Json::object();
    auto apply = [&](std::string_view action, const Json& args, bool admin = false) {
        require(training::apply(state, action, args, rules, admin));
    };
    auto reject = [&](std::string_view code, std::string_view action, const Json& args,
                      bool admin = false, std::source_location loc = std::source_location::current()) {
        const auto before = state;
        rejects(code, [&] { apply(action, args, admin); }, loc);
        require(before == state, loc);
    };
    require(!training::apply(state, "avatar.grant", {}, rules, true));
    reject("AVATAR_NOT_OWNED", "avatar.skill", {{"avatarId", 8}});
    reject("UNKNOWN_SKILL", "avatar.skill", {{"avatarId", 7}, {"skillId", 702}, {"oldLevel", 1}});
    Json skill{{"avatarId", 7}, {"skillId", 701}, {"oldLevel", 1}};
    apply("avatar.skill", skill);
    reject("SKILL_LEVEL_CHANGED", "avatar.skill", skill);
    skill["oldLevel"] = 2;
    reject("TRAINING_REQUIREMENTS", "avatar.skill", skill);
    avatar["level"] = 3;
    reject("TRAINING_REQUIREMENTS", "avatar.skill", skill);
    avatar["promoteLevel"] = 1;
    state.at("inventory").erase("502");
    reject("INSUFFICIENT_ITEMS", "avatar.skill", skill);
    state["inventory"]["502"] = 1;
    apply("avatar.skill", skill);
    require(avatar.at("skillLevelMap").at("701") == 3);
    skill["oldLevel"] = 3;
    reject("SKILL_MAX_LEVEL", "avatar.skill", skill);

    const Json first{{"avatarId", 7}, {"talentId", 7101}};
    const Json second{{"avatarId", 7}, {"talentId", 7102}};
    reject("TALENT_OUT_OF_ORDER", "avatar.talent", second);
    apply("avatar.talent", first);
    reject("TALENT_ALREADY_UNLOCKED", "avatar.talent", first);
    talents.at(0)["id"] = 7100;
    reject("INCOMPATIBLE_TALENTS", "avatar.talent", second);
    talents.at(0)["id"] = 7101;
    apply("avatar.talent", second);
    require(state.at("inventory").empty() && avatar.at("talentIdList") == Json::array({7101, 7102}));
    avatar["talentIdList"] = {7102, 7101};
    reject("TALENT_LIMIT", "avatar.talent", {{"avatarId", 7}, {"talentId", 7103}});

    const Json gain{{"avatarId", 7}, {"exp", 31}};
    const Json claim{{"avatarId", 7}, {"level", 2}};
    reject("ADMIN_REQUIRED", "avatar.friendship", gain);
    reject("FRIENDSHIP_LEVEL_REQUIRED", "avatar.friendship.claim", claim);
    apply("avatar.friendship", gain, true);
    require(avatar.at("fetterLevel") == 3 && avatar.at("fetterExp") == 1);
    avatar["fetterRewardFloor"] = 2;
    reject("REWARD_ALREADY_CLAIMED", "avatar.friendship.claim", claim);
    avatar.erase("fetterRewardFloor");
    rules["economy"]["slots"] = 1;
    state["inventory"]["501"] = 1;
    reject("INVENTORY_FULL", "avatar.friendship.claim", claim);
    state["inventory"].clear();
    apply("avatar.friendship.claim", claim);
    reject("REWARD_ALREADY_CLAIMED", "avatar.friendship.claim", claim);
    apply("avatar.friendship", gain, true);
    require(avatar.at("fetterLevel") == 4 && avatar.at("fetterExp") == 2);
    reject("FRIENDSHIP_MAX_LEVEL", "avatar.friendship", gain, true);
    apply("avatar.friendship.claim", {{"avatarId", 7}, {"level", 4}});
    require(state.at("inventory").at("504") == 3);
}
