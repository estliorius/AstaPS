#include "example_rules.hpp"
#include <io/xiaohua/domain/objectives.hpp>
#include <io/xiaohua/domain/players.hpp>

using namespace io::xiaohua;
using namespace io::xiaohua::testing;

namespace {
using domain::Rules;
using domain::Signals;

template<class Function>
void deny(string_view code, Function operation, std::source_location where = std::source_location::current()) {
    try { operation(); }
    catch (const domain::Error& error) {
        if (code != error.what())
            throw std::runtime_error(std::string(error.what()) + " at line " + std::to_string(where.line()));
        return;
    }
    require(false, where);
}

void validation() {
    auto bad = [](auto change, string_view code) {
        auto data = examples({"workshop.json"});
        change(data);
        deny(code, [&] { Rules invalid(data); });
    };
    bad([](Json& v) { v["world"]["quests"]["3"]["target"] = 9; }, "INVALID_OBJECTIVE_STAGES");
    bad([](Json& v) { v["objectives"]["3"][1]["goals"]["301"] = empty; }, "DUPLICATE_WATCHER");
    bad([](Json& v) {
        auto& row = v["objectives"]["3"][0]["goals"];
        row["302"] = row["301"];
    }, "DUPLICATE_OBJECTIVE");
    bad([](Json& v) { v["objectives"]["3"][0]["goals"]["301"]["id"] = 999; }, "UNKNOWN_OBJECTIVE_SOURCE");
    bad([](Json& v) {
        auto& first = v["objectives"]["3"][0]["goals"]["301"];
        first["signal"] = "quest.claim";
        first["id"] = 1;
    }, "OBJECTIVE_NOT_REPEATABLE");
    bad([](Json& v) { v["events"].push_back({{"action", "shop.buy"}, {"id", 12}, {"questId", 3}}); },
        "DUPLICATE_QUEST_DRIVER");
}

void progress() {
    auto data = examples({"workshop.json"});
    const Rules original(data);
    Json state{{"world", empty}, {"profile", {{"level", 1}}}, {"inventory", empty}};
    const Json quest{{"questId", 3}};
    const auto report = [](int watcher, int count) { return Json{{"watcherId", watcher}, {"count", count}}; };
    auto step = [&](std::int64_t now, string_view action, const Json& args) {
        auto copy = state;
        original.apply(copy, action, args, now, false);
        state.swap(copy);
    };
    const auto get = [&]() -> const Json& { return state.at("objectives").at("3"); };
    const Signals shopping{{"shop.buy", 12, 1}, {"shop.buy", 12, 1}};
    domain::objectives::after(state, shopping, 98);
    step(100, "quest.accept", quest);
    deny("OBJECTIVE_CREDIT_REQUIRED", [&] { step(101, "objective.submit", report(301, 1)); });
    deny("OBJECTIVE_MANAGED", [&] {
        original.apply(state, "quest.progress", {{"questId", 3}, {"progress", 2}}, 101, true);
    });
    domain::objectives::after(state, shopping, 101);
    step(101, "quest.accept", quest);
    require(get().at("progress").at("301").at("pending") == 1);
    deny("CLOCK_ROLLBACK", [&] { step(100, "objective.cancel", quest); });
    deny("OBJECTIVE_CREDIT_REQUIRED", [&] { step(102, "objective.submit", report(301, 2)); });
    step(102, "objective.submit", report(301, 1));
    domain::objectives::after(state, {{"shop.buy", 12, 4}, {"craft", 22}, {"field.clear", 1}}, 103);
    require(get().at("progress").at("301").at("pending") == 1);
    step(104, "objective.submit", report(301, 1));
    step(105, "objective.submit", report(302, 1));
    require(get().at("stage") == 2 && state.at("world").at("quests").at("3").at("progress") == 1);
    deny("OBJECTIVE_NOT_ACTIVE", [&] { step(106, "objective.submit", report(301, 1)); });
    deny("OBJECTIVE_CREDIT_REQUIRED", [&] { step(106, "objective.submit", report(303, 1)); });
    deny("REWARD_NOT_READY", [&] { step(106, "quest.claim", quest); });

    // The player keeps the original stage requirements after a restart.
    data["objectives"]["3"][1]["goals"]["303"]["target"] = 4;
    const Rules changed(data);
    domain::objectives::after(state, {{"combat.win", 1}, {"field.clear", 1}}, 106);
    changed.apply(state, "objective.submit", report(303, 1), 107, false);
    changed.apply(state, "objective.submit", report(304, 1), 108, false);
    require(state.at("objectives").empty());
    step(109, "quest.claim", quest);
    require(state.at("inventory").at("110") == 2);
    deny("OBJECTIVE_NOT_ACTIVE", [&] { step(110, "objective.cancel", quest); });
    deny("REWARD_ALREADY_CLAIMED", [&] { step(110, "quest.claim", quest); });
    step(111, "quest.accept", quest);
    require(state.at("objectives").empty());
}
} // namespace

int main() {
    validation();
    progress();
}
