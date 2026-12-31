#include <io/xiaohua/domain/production.hpp>
#include <io/xiaohua/domain/economy.hpp>

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>

using namespace io::xiaohua::domain;

namespace {

[[noreturn]] void fail(const char* condition, int line) {
    std::cerr << "production.cpp:" << line << ": check failed: " << condition << '\n';
    std::abort();
}

#define CHECK(condition) do { if (!(condition)) fail(#condition, __LINE__); } while (false)

void reject(auto operation, std::string_view code = {}) {
    try {
        operation();
    } catch (const Error& error) {
        if (!code.empty() && error.what() != code) {
            std::cerr << "Expected " << code << ", got " << error.what() << '\n';
            fail("unexpected error", __LINE__);
        }
        return;
    }
    fail("expected rejection", __LINE__);
}

Json example() {
    const auto root = std::filesystem::path(__FILE__).parent_path().parent_path();
    std::ifstream file(root / "examples" / "production.json");
    CHECK(file.good());
    auto rules = Json::parse(file);
    production::validate(rules);
    return rules;
}

const Json order = {{"id", 1}, {"count", 1}};
const Json first = {{"jobId", 1}};
const Json second = {{"jobId", 2}};

struct Player {
    Json state = {{"profile", {{"level", 1}}}, {"inventory", {{"101", 10}}}};
    Json rules = example();
    std::int64_t now = 100;

    Json& jobs() { return state.at("production").at("jobs"); }
    Json& bag() { return state.at("inventory"); }
    Json& recipe() { return rules.at("production").at("recipes").at("1"); }
    std::int64_t points() { return number(state.at("production").at("points")); }

    void act(std::string_view action, const Json& args) {
        CHECK(production::apply(state, action, args, rules, now, false));
    }

    void denied(std::string_view action, const Json& args, std::string_view code = {}) {
        const auto before = state;
        reject([&] { act(action, args); }, code);
        CHECK(state == before);
    }
};

void rules_and_authority() {
    Player p;
    const auto good = p.rules;
    CHECK(production::catalog(good) == good.at("production"));
    p.rules = Json::object();
    production::validate(p.rules);
    CHECK(production::catalog(p.rules).at("recipes").empty());
    CHECK(production::catalog(p.rules).at("queueLevels") == Json::array({1, 5, 10, 15}));
    const auto before = p.state;
    CHECK(!production::apply(p.state, "other", Json::object(), p.rules, 0, false));
    CHECK(p.state == before);
    p.denied("forge.start", order, "UNKNOWN_FORGE_RECIPE");
    p.denied("forge.claim", first, "FORGE_JOB_NOT_FOUND");
    CHECK(!p.state.contains("production"));

    for (const auto& bad : Json::array({nullptr, 1, Json::array(), {{"unknown", true}},
            {{"queueLevels", false}}, {{"queueLevels", Json::array()}}, {{"queueLevels", {5, 1}}},
            {{"queueLevels", {1, 2, 3, 4, 5}}}, {{"queueLevels", {1, 256}}}, {{"recipes", 1}},
            {{"recipes", {{"01", Json::object()}}}}})) {
        reject([&] { production::validate({{"production", bad}}); });
    }
    for (const auto& patch : Json::array({{{"seconds", 0}}, {{"maxCount", 10001}}, {{"points", -1}},
            {{"points", 300001}}, {{"minLevel", 0}}, {{"typo", 1}}, {{"blueprint", 101}},
            {{"cost", Json::object()}}, {{"items", Json::object()}}, {{"items", {{"1", UINT64_MAX}}}},
            {{"cost", {{"01", 1}}}}, {{"cost", {{"1", true}}}}, {{"items", {{"1", 0}}}}})) {
        p.rules = good;
        p.recipe().update(patch);
        reject([&] { production::validate(p.rules); });
    }
    p.rules = good;
    for (auto key : {"cost", "items", "seconds", "startedAt", "jobId", "points", "minLevel"}) {
        auto forged = order;
        forged[key] = 1;
        p.denied("forge.start", forged, "INVALID_FIELDS");
    }
    for (const auto& bad : Json::array({-1, 0, true, nullptr, 1.5, "1", UINT64_MAX})) {
        p.denied("forge.start", {{"id", bad}, {"count", 1}});
        p.denied("forge.start", {{"id", 1}, {"count", bad}});
        p.denied("forge.cancel", {{"jobId", bad}});
    }
    p.denied("forge.start", {{"id", 1}}, "MISSING_FIELD");
    p.denied("forge.start", {{"id", 1}, {"count", 6}}, "OUT_OF_RANGE");
    p.denied("forge.claim", {{"jobId", 1}, {"count", 1}}, "INVALID_FIELDS");
}

void levels_and_costs() {
    Player p;
    const Json gated = {{"id", 2}, {"count", 2}};
    p.bag()["104"] = 1;
    p.denied("forge.start", gated, "FORGE_LOCKED");
    p.state["profile"]["level"] = 5;
    p.bag().erase("104");
    p.denied("forge.start", gated, "FORGE_LOCKED");
    p.bag()["104"] = 1;
    p.bag()["102"] = 5;
    p.denied("forge.start", gated, "INSUFFICIENT_ITEMS");
    p.bag()["102"] = 6;
    const auto initial = p.bag();
    p.act("forge.start", gated);
    CHECK(p.bag() == Json({{"101", 8}, {"104", 1}}));
    CHECK(p.points() == 299940);
    p.rules = Json::object();
    p.now += 119;
    p.act("forge.cancel", first);
    CHECK(p.bag() == initial && p.points() == 300000 && p.jobs().empty());
    p.denied("forge.cancel", first, "FORGE_JOB_NOT_FOUND");

    Player q;
    for (auto level : {1, 5, 10, 15}) {
        q.state["profile"]["level"] = level;
        q.act("forge.start", order);
        q.denied("forge.start", order, "FORGE_QUEUE_FULL");
    }
    CHECK(q.jobs().size() == 4);
    q.act("forge.cancel", first);
    q.act("forge.start", order);
    CHECK(q.jobs().front().at("jobId") == 2 && q.jobs().back().at("jobId") == 5);
    q.denied("forge.cancel", first, "FORGE_JOB_NOT_FOUND");
    q.rules["production"]["queueLevels"] = Json::array({1});
    q.denied("forge.start", order, "FORGE_QUEUE_FULL");
    q.act("forge.cancel", second);
    CHECK(q.jobs().size() == 3);
}

void timing_and_snapshots() {
    Player p;
    p.act("forge.start", {{"id", 1}, {"count", 5}});
    CHECK(p.bag().empty());
    p.recipe()["seconds"] = 1;
    p.recipe()["items"] = {{"105", 99}};
    p.recipe()["cost"] = {{"105", 100}};
    p.now = 109;
    p.denied("forge.claim", first, "FORGE_NOT_READY");
    p.now = 110;
    p.denied("forge.cancel", first, "FORGE_CLAIM_REQUIRED");
    p.now = 125;
    p.act("forge.claim", first);
    CHECK(p.bag() == Json({{"102", 2}}));
    CHECK(p.jobs().front().at("count") == 3 && p.jobs().front().at("startedAt") == 120);
    p.denied("forge.claim", first, "FORGE_NOT_READY");
    p.now = 124;
    p.denied("forge.cancel", first, "CLOCK_ROLLBACK");
    p.now = 130;
    p.act("forge.claim", first);
    CHECK(p.bag().at("102") == 3);
    p.state = Json::parse(p.state.dump());
    p.rules = Json::object();
    Player offline = p;
    p.act("forge.cancel", first);
    CHECK(p.bag() == Json({{"101", 4}, {"102", 3}}));
    p.denied("forge.claim", first, "FORGE_JOB_NOT_FOUND");
    offline.now += 30 * 86400;
    offline.act("forge.claim", first);
    CHECK(offline.bag() == Json({{"102", 5}}));
    CHECK(offline.jobs().empty());
    offline.denied("forge.claim", first, "FORGE_JOB_NOT_FOUND");
    offline.denied("forge.cancel", first, "FORGE_JOB_NOT_FOUND");
}

void capacity_and_retries() {
    Player p;
    p.rules["economy"] = {{"slots", 2}, {"stackLimit", 10}};
    p.recipe()["items"] = {{"102", 1}, {"103", 2}};
    p.act("forge.start", {{"id", 1}, {"count", 2}});
    p.now += 20;
    p.denied("forge.claim", first, "INVENTORY_FULL");
    p.bag() = {{"103", 7}};
    p.denied("forge.claim", first, "STACK_LIMIT");
    p.bag()["103"] = 6;
    p.act("forge.claim", first);
    CHECK(p.bag() == Json({{"102", 2}, {"103", 10}}));
    p.denied("forge.claim", first, "FORGE_JOB_NOT_FOUND");

    Player q;
    q.rules["economy"] = {{"slots", 2}, {"stackLimit", 10}};
    q.recipe()["cost"] = {{"101", 1}, {"102", 2}};
    q.recipe()["points"] = 10;
    q.bag()["102"] = 2;
    q.act("forge.start", order);
    q.bag()["103"] = 1;
    q.denied("forge.cancel", first, "INVENTORY_FULL");
    q.bag().erase("103");
    q.bag()["102"] = 9;
    q.denied("forge.cancel", first, "STACK_LIMIT");
    CHECK(q.points() == 299990);
    q.bag()["102"] = 8;
    q.act("forge.cancel", first);
    CHECK(q.bag() == Json({{"101", 10}, {"102", 10}}));
    CHECK(q.points() == 300000);
}

void daily_budget() {
    Player p;
    p.state["profile"]["level"] = 5;
    p.recipe()["cost"] = Json::object();
    p.recipe()["points"] = 150000;
    production::validate(p.rules);
    p.now = 20 * 3600 - 1; // One second before 04:00 UTC+8.
    p.act("forge.start", {{"id", 1}, {"count", 2}});
    CHECK(p.points() == 0);
    p.denied("forge.start", order, "INSUFFICIENT_FORGE_POINTS");
    ++p.now;
    p.act("forge.start", order);
    CHECK(p.points() == 150000);
    p.act("forge.cancel", first);
    CHECK(p.points() == 150000);
    p.act("forge.cancel", second);
    CHECK(p.points() == 300000);
    p.act("forge.start", {{"id", 1}, {"count", 2}});
    p.now += 10;
    p.act("forge.claim", {{"jobId", 3}});
    p.act("forge.cancel", {{"jobId", 3}});
    CHECK(p.points() == 150000 && p.bag().at("102") == 1);
}

void bounds_and_corruption() {
    Player p;
    const Json two = {{"id", 1}, {"count", 2}};
    p.recipe()["items"] = {{"102", INT32_MAX}};
    p.denied("forge.start", two, "STACK_LIMIT");
    p.recipe()["items"] = {{"102", 1}};
    p.recipe()["cost"] = {{"101", INT32_MAX}};
    p.denied("forge.start", two, "STACK_LIMIT");
    p.rules = example();
    for (std::int64_t now : {INT64_MIN, INT64_MAX, std::int64_t{253402300790}}) {
        p.now = now;
        p.denied("forge.start", order, "INVALID_TIME");
    }
    p.now = 253402300789;
    p.act("forge.start", order);
    p.now += 10;
    Player corrupt = p;
    corrupt.jobs().push_back(p.jobs().front());
    corrupt.denied("forge.claim", first, "INVALID_FORGE_QUEUE");
    for (auto key : {"seconds", "count", "jobId"}) {
        corrupt = p;
        corrupt.jobs().front()[key] = 0;
        corrupt.denied("forge.claim", first);
    }
    p.act("forge.claim", first);
    CHECK(p.bag().at("102") == 1);

    Player exhausted;
    exhausted.act("forge.start", order);
    exhausted.act("forge.cancel", first);
    exhausted.state["production"]["lastJobId"] = INT32_MAX;
    exhausted.denied("forge.start", order, "FORGE_ID_EXHAUSTED");
}

void collect_all() {
    Player p;
    p.state["profile"]["level"] = 5;
    p.denied("forge.start", {{"id", 1}, {"count", 2}, {"avatarId", 7}}, "AVATAR_NOT_OWNED");
    p.state["world"]["avatars"]["7"] = Json::object();
    p.act("forge.start", {{"id", 1}, {"count", 2}, {"avatarId", 7}});
    p.act("forge.start", order);
    p.denied("forge.claimAll", Json::object(), "FORGE_NOT_READY");
    p.now += 10;
    const auto orders = production::orders(p.state, p.now);
    CHECK(orders.size() == 2 && orders[0]["ready"] == 1 && orders[0]["avatarId"] == 7);
    p.rules["economy"] = {{"stackLimit", 1}};
    p.denied("forge.claimAll", Json::object(), "STACK_LIMIT");
    p.rules.erase("economy");
    p.act("forge.claimAll", Json::object());
    CHECK(p.jobs().size() == 1 && p.jobs().front().at("count") == 1 && p.bag().at("102") == 2);
    p.denied("forge.claimAll", Json::object(), "FORGE_NOT_READY");
    p.now += 10;
    p.act("forge.claimAll", Json::object());
    CHECK(p.jobs().empty() && p.bag().at("102") == 3);
}

} // namespace

int main() {
    rules_and_authority();
    levels_and_costs();
    timing_and_snapshots();
    capacity_and_retries();
    daily_budget();
    collect_all();
    bounds_and_corruption();
}
