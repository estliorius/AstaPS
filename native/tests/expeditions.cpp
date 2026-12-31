#include <io/xiaohua/domain/expeditions.hpp>

#include <filesystem>
#include <fstream>
#include <source_location>
#include <stdexcept>

namespace {
using namespace io::xiaohua::domain;

void require(bool ok, std::source_location location = std::source_location::current()) {
    if (!ok) throw std::runtime_error("expedition assertion at line " + std::to_string(location.line()));
}

template<class F> void rejects(F action, std::string_view expected) {
    try {
        action();
    } catch (const Error& error) {
        require(error.what() == expected);
        return;
    }
    throw std::runtime_error("expedition operation unexpectedly accepted");
}

struct Sample {
    Json state = Json::parse(R"({
        "profile":{"level":1},"world":{"avatars":{"7":{},"8":{},"9":{}}},"inventory":{}
    })");
    Json rules;
    std::int64_t now = 1000;

    Sample() {
        std::ifstream file(std::filesystem::path(__FILE__).parent_path().parent_path() / "examples/expeditions.json");
        rules = Json::parse(file);
        expeditions::validate(rules);
    }

    void run(std::string_view name, const Json& args) {
        require(expeditions::apply(state, name, args, rules, now));
    }
    void denied(std::string_view name, const Json& args, std::string_view error) {
        auto before = state;
        rejects([&] { run(name, args); }, error);
        require(before == state);
    }
};

const Json first{{"routeId", 1}, {"avatarId", 7}, {"hours", 1}};
const Json second{{"routeId", 2}, {"avatarId", 8}, {"hours", 2}};
const Json member{{"avatarId", 7}};

void validation() {
    Sample s;
    require(!expeditions::apply(s.state, "avatar.grant", member, s.rules, s.now));
    auto invalid = [&](const std::string& path, const Json& value, std::string_view error) {
        auto changed = s.rules;
        changed[Json::json_pointer("/expeditions" + path)] = value;
        rejects([&] { expeditions::validate(changed); }, error);
    };
    invalid("/limit", 17, "OUT_OF_RANGE");
    invalid("/limit", 3.2, "INVALID_NUMBER");
    invalid("/routes/1/hours/0", {{"5", 1}}, "INVALID_ID");
    invalid("/routes/1/hours/169", {{"5", 1}}, "INVALID_EXPEDITION_DURATION");
    invalid("/routes/1/hours/1", Json::object(), "INVALID_ITEMS");
    invalid("/routes/1/hours/1/101", 0, "OUT_OF_RANGE");
    invalid("/routes/2/minLevel", 0, "OUT_OF_RANGE");
    invalid("/routes/2/time", true, "INVALID_FIELDS");
    s.denied("expedition.start", {{"avatarId", 6}, {"routeId", 1}, {"hours", 1}}, "AVATAR_NOT_OWNED");
    s.denied("expedition.start", {{"avatarId", 7}, {"routeId", 1}, {"hours", 2}}, "INVALID_EXPEDITION_DURATION");
    s.denied("expedition.start", {{"avatarId", 7}, {"routeId", 1}, {"hours", 1}, {"items", {}}}, "INVALID_FIELDS");
    s.denied("expedition.start", second, "LEVEL_REQUIRED");
    s.now = 253402300798;
    s.denied("expedition.start", first, "INVALID_TIME");
}

void lifecycle() {
    Sample s;
    s.run("expedition.start", first);
    s.denied("expedition.start", first, "AVATAR_ON_EXPEDITION");
    s.denied("expedition.start", {{"avatarId", 8}, {"routeId", 1}, {"hours", 1}}, "EXPEDITION_OCCUPIED");
    s.now = 999;
    s.denied("expedition.recall", member, "CLOCK_ROLLBACK");
    s.now = 4599;
    s.denied("expedition.claim", member, "EXPEDITION_NOT_READY");
    s.denied("expedition.claimAll", Json::object(), "NO_FINISHED_EXPEDITIONS");
    s.run("expedition.recall", member);
    require(s.state.at("inventory").empty() && s.state.at("expeditions").empty());
    s.run("expedition.start", first);
    s.state["profile"]["level"] = 3;
    s.run("expedition.start", second);
    // Restart with different rules. Persisted jobs settle from their original snapshots.
    s.rules = Json::object();
    s.state = Json::parse(s.state.dump());
    s.now += 3600;
    s.denied("expedition.recall", member, "EXPEDITION_FINISHED");
    s.run("expedition.claimAll", Json::object());
    require(s.state.at("inventory") == Json({{"101", 2}}));
    require(s.state.at("expeditions").size() == 1 && s.state.at("expeditions").contains("8"));
    s.denied("expedition.claim", member, "NO_EXPEDITION");
    s.now += 3600;
    s.run("expedition.claim", {{"avatarId", 8}});
    require(s.state.at("inventory") == Json({{"101", 3}, {"102", 3}}));
    s.denied("expedition.claimAll", Json::object(), "NO_FINISHED_EXPEDITIONS");
}

void capacity() {
    Sample s;
    s.state["profile"]["level"] = 3;
    s.rules["expeditions"]["limit"] = 1;
    s.run("expedition.start", first);
    s.denied("expedition.start", second, "EXPEDITION_LIMIT");
    s.rules["expeditions"]["limit"] = 2;
    s.run("expedition.start", second);
    s.now += 7200;
    s.rules["economy"]["slots"] = 1;
    s.denied("expedition.claimAll", Json::object(), "INVENTORY_FULL");
    s.rules["economy"]["slots"] = 2;
    s.run("expedition.claimAll", Json::object());
    require(s.state.at("inventory") == Json({{"101", 3}, {"102", 3}}));
    require(s.state.at("expeditions").empty());
}
} // namespace

int main() {
    validation();
    lifecycle();
    capacity();
}
