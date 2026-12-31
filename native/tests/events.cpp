#include <io/xiaohua/domain/economy.hpp>
#include <io/xiaohua/domain/events.hpp>
#include <io/xiaohua/domain/world.hpp>

#include <filesystem>
#include <fstream>
#include <iostream>
#include <source_location>

namespace {
using namespace io::xiaohua::domain;
using events::Events;

void require(bool ok, std::source_location at = std::source_location::current()) {
    if (!ok) throw std::runtime_error("Events test failed at line " + std::to_string(at.line()));
}

template<typename F>
void reject(std::string_view code, F&& run, std::source_location at = std::source_location::current()) {
    try {
        run();
    } catch (const Error& error) {
        if (code == error.what()) return;
        throw std::runtime_error("Unexpected error at line " + std::to_string(at.line()) + ": " + error.what());
    }
    throw std::runtime_error("Expected rejection at line " + std::to_string(at.line()));
}

Json example() {
    const auto root = std::filesystem::path(__FILE__).parent_path().parent_path();
    std::ifstream file(root / "examples" / "events.json");
    require(file.good());
    return Json::parse(file);
}

struct Player {
    Json state = {{"inventory", Json::object()}, {"mail", Json::array()}};
    Json rules;
    Events events;
    std::int64_t now = 123;

    explicit Player(Json config = example()) : rules(std::move(config)), events(rules) {
        economy::validate(rules);
        world::validate(rules);
    }

    void run(std::string_view action, const Json& args, bool admin = false) {
        auto next = state;
        require(economy::apply(next, action, args, rules, now, admin) ||
                world::apply(next, action, args, rules, now, admin));
        if (!admin) events.after(next, action, args, rules, now);
        state.swap(next);
    }
};

void validation() {
    auto rules = example();
    auto& bindings = rules.at("events");
    auto invalid = [&](Json entries, std::string_view code, std::source_location at = std::source_location::current()) {
        bindings = std::move(entries);
        reject(code, [&] { Events check(rules); }, at);
    };
    const Json shop = {{"action", "shop.buy"}, {"id", 11}, {"questId", 1}};
    const Json any = {{"action", "shop.buy"}, {"questId", 1}};
    invalid(nullptr, "INVALID_EVENTS");
    invalid({nullptr}, "INVALID_EVENT");
    invalid({{{"action", "shop.buy"}}}, "INVALID_EVENT");
    invalid({{{"action", "craft"}, {"questId", 1}, {"achievementId", 2}}}, "INVALID_EVENT");
    invalid({{{"action", "shop.buy"}, {"questId", 1}, {"count", 1}}}, "INVALID_EVENT");
    invalid({{{"action", "quest.accept"}, {"questId", 1}}}, "UNKNOWN_EVENT_ACTION");
    invalid({{{"action", "achievement.progress"}, {"questId", 1}}}, "UNKNOWN_EVENT_ACTION");
    invalid({{{"action", "daily.claim"}, {"id", 1}, {"questId", 1}}}, "INVALID_EVENT_FILTER");
    invalid({{{"action", "shop.buy"}, {"id", 21}, {"questId", 1}}}, "UNKNOWN_EVENT_SOURCE");
    invalid({{{"action", "craft"}, {"id", 11}, {"questId", 1}}}, "UNKNOWN_EVENT_SOURCE");
    invalid({{{"action", "quest.claim"}, {"id", 3}, {"achievementId", 1}}}, "UNKNOWN_EVENT_SOURCE");
    invalid({{{"action", "achievement.claim"}, {"id", 2}, {"achievementId", 2}}}, "SELF_EVENT");
    invalid({{{"action", "mail.claim"}, {"questId", 99}}}, "UNKNOWN_EVENT_GOAL");
    invalid({{{"action", "mail.claim"}, {"id", 0}, {"questId", 1}}}, "OUT_OF_RANGE");
    invalid({{{"action", "mail.claim"}, {"achievementId", UINT64_MAX}}}, "INVALID_NUMBER");
    invalid({shop, shop}, "DUPLICATE_EVENT");
    invalid({any, shop}, "DUPLICATE_EVENT");
    invalid({shop, any}, "DUPLICATE_EVENT");
    rules["economy"].erase("daily");
    invalid({{{"action", "daily.claim"}, {"questId", 1}}}, "UNKNOWN_EVENT_SOURCE");

    Json many = Json::array();
    for (int id = 1; id <= 33; ++id) {
        rules["world"]["quests"][std::to_string(id)] = {{"target", 1}};
        many.push_back({{"action", "mail.claim"}, {"questId", id}});
    }
    invalid(many, "TOO_MANY_EVENT_GOALS");
    invalid(Json::array_t(16385, nullptr), "TOO_MANY_EVENTS");
    for (const Json& disabled : {Json::object(), Json{{"events", Json::array()}}}) {
        auto state = Json::object();
        Events(disabled).after(state, "shop.buy", Json::object(), disabled, 0);
        require(state.empty());
    }
}

void walkthrough() {
    Player player;
    const Json q1 = {{"questId", 1}}, q2 = {{"questId", 2}};
    const Json buy = {{"id", 11}, {"count", 2}};
    const Json claim = {{"achievementId", 2}};
    player.run("daily.claim", Json::object());
    require(player.state.at("world").at("achievements").at("1").contains("completedAt"));
    player.run("quest.accept", q1);
    auto before = player.state;
    reject("ADMIN_REQUIRED", [&] { player.run("quest.progress", {{"questId", 1}, {"progress", 2}}); });
    reject("INVALID_FIELDS", [&] { player.run("shop.buy", {{"id", 11}, {"count", 2}, {"progress", 2}}); });
    reject("LIMIT_REACHED", [&] { player.run("shop.buy", {{"id", 11}, {"count", 3}}); });
    require(player.state == before);

    player.run("shop.buy", buy);
    require(player.state.at("world").at("quests").at("1").at("progress") == 2);
    require(player.state.at("inventory") == Json{{"102", 4}});
    player.run("quest.claim", q1);
    reject("REWARD_ALREADY_CLAIMED", [&] { player.run("quest.claim", q1); });
    require(player.state.at("world").at("achievements").at("2").contains("completedAt"));
    require(!player.state.at("world").at("achievements").contains("3"));
    player.run("quest.accept", q2);
    player.run("craft", {{"id", 21}, {"count", 2}});
    player.run("quest.claim", q2);
    player.run("achievement.claim", claim);
    player.run("achievement.claim", {{"achievementId", 3}});
    player.run("achievement.claim", {{"achievementId", 1}});
    require(player.state.at("inventory") == Json{{"103", 2}, {"104", 1}, {"105", 1},
                                                {"106", 1}, {"107", 1}, {"108", 1}});
}

void eligibility() {
    auto rules = example();
    rules["economy"]["daily"]["101"] = 30;
    auto& shop = rules["economy"]["shop"];
    shop["11"]["limit"] = 10;
    shop["12"] = shop.at("11");
    rules["events"] = {
        {{"action", "shop.buy"}, {"id", 11}, {"questId", 1}},
        {{"action", "shop.buy"}, {"achievementId", 1}},
        {{"action", "shop.buy"}, {"id", 11}, {"achievementId", 2}},
        {{"action", "shop.buy"}, {"id", 11}, {"achievementId", 3}}
    };
    Player p(rules);
    p.run("daily.claim", Json::object());
    p.run("shop.buy", {{"id", 11}});
    require(!p.state.at("world").contains("quests"));
    require(p.state.at("world").at("achievements").size() == 1);
    p.run("quest.accept", {{"questId", 1}});
    p.run("shop.buy", {{"id", 12}});
    require(p.state.at("world").at("quests").at("1").at("progress") == 0);
    p.run("shop.buy", {{"id", 11}});
    require(p.state.at("world").at("quests").at("1").at("progress") == 1);
    p.run("shop.buy", {{"id", 11}, {"count", 3}});
    require(p.state.at("world").at("quests").at("1").at("progress") == 2);
    require(p.state.at("world").at("achievements").size() == 1);
    p.run("shop.buy", {{"id", 11}});
    require(p.state.at("world").at("achievements").size() == 2);
    p.run("shop.buy", {{"id", 11}});
    require(p.state.at("world").at("achievements").at("3").contains("completedAt"));
}

void mail() {
    auto rules = example();
    rules["events"] = {
        {{"action", "mail.claim"}, {"id", 2}, {"questId", 1}},
        {{"action", "mail.claim"}, {"achievementId", 1}}
    };
    rules["world"]["achievements"]["1"]["target"] = 3;
    Player p(rules);
    const Json message = {{"title", "A"}, {"content", ""}, {"items", {{"42", 20}}}};
    p.run("quest.accept", {{"questId", 1}});
    p.run("mail.send", message, true);
    p.run("mail.send", message, true);
    p.run("mail.read", {{"id", 2}});
    p.run("mail.claim", {{"id", 1}});
    require(p.state.at("world").at("quests").at("1").at("progress") == 0);
    p.run("mail.claim", {{"id", 2}});
    reject("MAIL_ALREADY_CLAIMED", [&] { p.run("mail.claim", {{"id", 2}}); });
    require(p.state.at("world").at("quests").at("1").at("progress") == 1);
    require(p.state.at("world").at("achievements").at("1").at("progress") == 2);
}

void snapshots() {
    auto rules = example();
    auto& quest = rules["world"]["quests"]["1"];
    quest["target"] = INT32_MAX;
    Player original(rules);
    original.run("daily.claim", Json::object());
    original.run("quest.accept", {{"questId", 1}});
    original.run("quest.progress", {{"questId", 1}, {"progress", INT32_MAX - 1}}, true);

    quest["target"] = 3;
    quest["rewards"]["104"] = 2;
    Player changed(rules);
    changed.state = original.state;
    changed.now = 456;
    changed.run("shop.buy", {{"id", 11}, {"count", 2}});
    const auto& complete = changed.state.at("world").at("quests").at("1");
    require(complete.at("progress") == INT32_MAX && complete.at("completedAt") == 456);

    quest["rewards"]["104"] = 3;
    Player final(rules);
    final.state = changed.state;
    final.now = 789;
    final.run("quest.claim", {{"questId", 1}});
    require(final.state.at("inventory").at("104") == 2);
}

} // namespace

int main() {
    try {
        validation();
        walkthrough();
        eligibility();
        mail();
        snapshots();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
