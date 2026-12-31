#include <io/xiaohua/domain/onboarding.hpp>
#include <io/xiaohua/domain/players.hpp>

#include <filesystem>
#include <fstream>
#include <source_location>

namespace {
using namespace io::xiaohua::domain;
using std::string_view;
const Json empty = Json::object();
const Json fresh{{"profile", {{"nickname", "Player42"}, {"avatarId", 0}}}, {"inventory", empty}};
const Json first{{"avatarId", 7}, {"nickname", "潮生"}}, second{{"avatarId", 8}};

void require(bool ok, std::source_location at = std::source_location::current()) {
    if (!ok) throw std::runtime_error("Onboarding assertion at line " + std::to_string(at.line()));
}

template<class F>
void reject(string_view code, F run, std::source_location at = std::source_location::current()) {
    try {
        run();
    } catch (const Error& error) {
        if (error.what() == code) return;
        throw std::runtime_error("Unexpected error at line " + std::to_string(at.line()) + ": " + error.what());
    }
    throw std::runtime_error("Expected failure at line " + std::to_string(at.line()));
}

Json example() {
    std::ifstream file(std::filesystem::path(__FILE__).parent_path().parent_path() / "examples" / "onboarding.json");
    require(file.good());
    return Json::parse(file);
}

void validation() {
    const auto config = example();
    require(Rules(config).catalog().at("onboarding") == config.at("onboarding"));
    require(onboarding::catalog(empty).empty());
    auto invalid = [&](const char* path, const Json& value, string_view code,
                       std::source_location at = std::source_location::current()) {
        auto copy = config;
        copy[Json::json_pointer(path)] = value;
        reject(code, [&] { onboarding::validate(copy); }, at);
    };
    invalid("/onboarding", nullptr, "INVALID_SECTION");
    invalid("/onboarding/starters", Json::array(), "INVALID_SECTION");
    invalid("/onboarding/starters/07", {{"name", "旧编号"}}, "INVALID_ID");
    invalid("/onboarding/starters/7/name", "", "EMPTY_TEXT");
    invalid("/onboarding/starters/7/items/101", UINT64_MAX, "INVALID_NUMBER");
    invalid("/onboarding/starters/7/unlocks", {1, 2}, "INVALID_FIELDS");
    invalid("/economy/stackLimit", 3, "STACK_LIMIT");
    invalid("/onboarding/tutorials/1/title", " ", "EMPTY_TEXT");
    invalid("/onboarding/tutorials/1/text", std::string(513, 'x'), "TEXT_TOO_LONG");
    invalid("/onboarding/tutorials/1/rewards", {{"1", 2}}, "INVALID_FIELDS");
    Json choices = empty;
    for (int i = 1; i <= 17; ++i) choices[std::to_string(i)] = {{"name", "队员"}};
    invalid("/onboarding/starters", choices, "ONBOARDING_LIMIT");
}

struct Player {
    Json state = fresh, rules = example();
    std::int64_t now = 100;
    void run(string_view action, const Json& args, bool admin = false) {
        require(onboarding::apply(state, action, args, rules, now, admin));
    }
    void denied(string_view code, string_view action, const Json& args,
                std::source_location at = std::source_location::current()) {
        const auto before = state;
        reject(code, [&] { run(action, args); }, at);
        require(before == state, at);
    }
};

void selection() {
    Player p;
    require(!onboarding::apply(p.state, "onboarding.reset", empty, p.rules, p.now, true));
    p.denied("UNKNOWN_STARTER", "onboarding.start", {{"avatarId", 99}});
    p.denied("INVALID_NUMBER", "onboarding.start", {{"avatarId", "7"}});
    p.denied("INVALID_FIELDS", "onboarding.start", {{"avatarId", 7}, {"items", {{"101", 99}}}});
    p.denied("INVALID_FIELDS", "onboarding.start", {{"avatarId", 7}, {"unlocks", {1, 2}}});
    p.denied("TEXT_TOO_LONG", "onboarding.start", {{"avatarId", 7}, {"nickname", std::string(17, 'x')}});
    p.rules["economy"]["slots"] = 1;
    p.state["inventory"]["102"] = 1;
    p.denied("INVENTORY_FULL", "onboarding.start", first);
    p.rules["economy"]["slots"] = 2;
    p.run("onboarding.input", {{"inputType", "controller"}});
    p.run("onboarding.start", first);
    const auto& world = p.state.at("world");
    require(world.at("avatars") == Json{{"7", {{"obtainedAt", p.now}}}});
    require(world.at("teams").at("1").at("avatarIds") == Json::array({7}));
    require(world.at("activeAvatarId") == 7 && world.at("activeTeamId") == 1);
    require(p.state.at("inventory") == Json{{"101", 4}, {"102", 1}});
    require(p.state.at("profile") == Json{{"nickname", "潮生"}, {"avatarId", 7}});
    require(p.state.at("onboarding") == Json{{"avatarId", 7}, {"startedAt", p.now}, {"inputType", "controller"}});
    p.state = Json::parse(p.state.dump());
    p.denied("ALREADY_STARTED", "onboarding.start", second);
    p.state.erase("world");
    reject("ALREADY_STARTED", [&] { p.run("onboarding.start", second, true); });
    p.state = fresh;
    p.rules = empty;
    p.denied("ONBOARDING_DISABLED", "onboarding.start", first);
}

void legacy_and_preferences() {
    Player p;
    p.denied("EMPTY_ROSTER", "onboarding.tutorial", {{"tutorialId", 1}});
    p.state["world"]["teams"]["1"]["name"] = "旧队";
    p.denied("ALREADY_STARTED", "onboarding.start", second);
    p.state["world"] = {{"avatars", {{"42", {{"level", 10}}}}}};
    p.denied("ALREADY_STARTED", "onboarding.start", first);
    p.denied("INVALID_INPUT_TYPE", "onboarding.input", {{"inputType", 2}});
    p.denied("INVALID_FIELDS", "onboarding.input", {{"inputType", "keyboard"}, {"level", 30}});
    p.denied("UNKNOWN_TUTORIAL", "onboarding.tutorial", {{"tutorialId", 99}});
    p.run("onboarding.tutorial", {{"tutorialId", 1}});
    const auto viewed = p.state;
    ++p.now;
    p.run("onboarding.tutorial", {{"tutorialId", 1}});
    require(p.state == viewed && viewed.at("onboarding").at("tutorials").at("1") == 100);
    require(!p.state.at("onboarding").contains("startedAt") && p.state.at("inventory").empty());

    p.state = fresh;
    p.state["profile"]["pictureId"] = 22;
    p.state["inventory"]["102"] = 5;
    p.run("onboarding.start", second);
    require(p.state.at("profile").at("nickname") == "Player42" && p.state.at("profile").at("pictureId") == 22);
    require(p.state.at("inventory") == Json{{"102", 7}});
    p.state = fresh;
    p.rules["onboarding"]["starters"]["8"].erase("items");
    onboarding::validate(p.rules);
    p.run("onboarding.start", second);
    require(p.state.at("inventory").empty());
}
} // namespace

int main() {
    validation();
    selection();
    legacy_and_preferences();
}
