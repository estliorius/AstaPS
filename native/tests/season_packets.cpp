#include "../src/protocol/seasons.hpp"

#include <filesystem>
#include <fstream>
#include <set>
#include <source_location>

namespace {
using namespace io::xiaohua;
using domain::Json;
using std::string_view;

const Json empty = Json::object();

void require(bool ok, std::source_location at = std::source_location::current()) {
    if (!ok) throw std::runtime_error("Season packet assertion at line " + std::to_string(at.line()));
}

Json rules() {
    Json merged = empty;
    for (const auto* name : {"workshop.json", "seasons.json"}) {
        std::ifstream file(std::filesystem::path(__FILE__).parent_path().parent_path() / "examples" / name);
        require(file.good());
        merged.update(Json::parse(file));
    }
    return merged;
}

struct Fixture {
    protocol::Registry registry;
    storage::Repository db{":memory:"};
    domain::Players players{db, rules()};
    protocol::Dispatcher dispatcher{registry, players};
    const std::int32_t uid = db.create_account("keeper", "test password", 42).uid;
    std::set<string_view> tested;

    protocol::Frame frame(string_view name, const Json& input) const {
        return {registry.id(name).value(), {}, registry.encode(name, input)};
    }

    void denied(string_view name, const Json& input, string_view code,
                std::source_location at = std::source_location::current()) const {
        const auto before = players.get(uid);
        try {
            dispatcher.dispatch(uid, frame(name, input), code == "REVISION_REQUIRED"
                ? std::nullopt : std::optional(before.version));
        } catch (const domain::Error& error) {
            if (error.what() != code)
                throw std::runtime_error("Unexpected error at line " + std::to_string(at.line()) + ": " + error.what());
            const auto after = players.get(uid);
            require(before.version == after.version && before.state == after.state, at);
            return;
        }
        throw std::runtime_error("Expected failure at line " + std::to_string(at.line()));
    }

    Json send(string_view name, const Json& input, bool write = false) {
        const auto version = players.get(uid).version;
        if (write) denied(name, input, "REVISION_REQUIRED");
        auto reply = dispatcher.dispatch(uid, frame(name, input), write ? std::optional(version) : std::nullopt);
        require(reply.revision == version + write && players.get(uid).version == version + write);
        const auto response = std::string(name.substr(0, name.size() - 3)) + "Rsp";
        require(registry.name(reply.frame.opcode) == response);
        tested.insert(name);
        return registry.decode(response, reply.frame.body);
    }
};
} // namespace

int main() {
    Fixture f;
    const Json activity{{"activity_id_list", {1}}};
    const Json schedule{{"schedule_id", 1}};
    const Json attendance{{"_is_claim_daily_attendance", true}};
    const Json watcher{{"activity_id", 1}, {"watcher_id", 1}};
    const Json missions{{"mission_id_list", {2}}};
    const Json plan{{"_battle_pass_plan", 2}, {"_is_no_remind", true}};
    const auto info = [&]() { return f.send("GetActivityInfoReq", activity).at("activity_info_list").at(0); };
    const auto reward = [](int level, const char* unlock = "BattlePassUnlockStatus_BATTLE_PASS_UNLOCK_FREE") {
        return Json{{"tag", {{"level", level}, {"reward_id", level}, {"unlock_status", unlock}}},
                    {"_battle_pass_plan", 2}};
    };
    const auto take = [](const Json& options) { return Json{{"take_option_list", options}}; };

    require(info().at("activity_id") == 1 && info().at("watcher_info_list").size() == 4);
    f.denied("GetActivityInfoReq", {{"activity_id_list", {1, 1}}}, "DUPLICATE_ID");
    f.denied("GetActivityInfoReq", {{"activity_id_list", {999}}}, "UNKNOWN_SEASON");
    f.denied("SetBattlePassViewedReq", {{"schedule_id", 2}}, "SEASON_CLOSED");
    require(f.send("SetBattlePassViewedReq", schedule, true) == schedule);
    f.denied("ActivityTakeWatcherRewardReq", watcher, "REWARD_NOT_READY");
    const auto signed_in = f.send("_TakeDailyTaskScoreRewardReq", attendance, true);
    require(signed_in.at("item_list").front().at("count") == 6);
    f.denied("_TakeDailyTaskScoreRewardReq", attendance, "DAILY_ALREADY_CLAIMED");
    require(info().at("watcher_info_list").front().at("cur_progress") == 1);
    require(f.send("ActivityTakeWatcherRewardReq", watcher, true) == watcher);
    f.denied("TakeBattlePassMissionPointReq", {{"mission_id_list", {1}}}, "REWARD_ALREADY_CLAIMED");
    require(info().at("cur_score") == 10);
    f.players.execute(f.uid, "shop.buy", {{"id", 11}, {"count", 2}});
    f.denied("TakeBattlePassMissionPointReq", {{"mission_id_list", {2, 2}}}, "DUPLICATE_ID");
    f.denied("TakeBattlePassMissionPointReq", {{"mission_id_list", {2, 3}}}, "REWARD_NOT_READY");
    require(f.send("TakeBattlePassMissionPointReq", missions, true) == missions);
    require(info().at("cur_score") == 20);
    const auto milestones = f.send("_TakeDailyTaskScoreRewardReq", empty, true);
    require(milestones.at("item_list").size() == 2);
    f.denied("_TakeDailyTaskScoreRewardReq", empty, "REWARD_NOT_READY");

    f.denied("TakeBattlePassRewardReq", take({reward(1)}), "SEASON_PLAN_MISMATCH");
    f.denied("_BattlePassSetRewardPlanReq", {{"_battle_pass_plan", 99}}, "UNKNOWN_SEASON_PLAN");
    const auto selected = f.send("_BattlePassSetRewardPlanReq", plan, true);
    require(selected.at("_battle_pass_plan") == 2 && selected.at("_affected_tier_id_list").size() == 4);
    const auto paid = reward(1, "BattlePassUnlockStatus_BATTLE_PASS_UNLOCK_PAID");
    f.denied("TakeBattlePassRewardReq", take({paid}), "FREE_TIER_ONLY");
    f.denied("TakeBattlePassRewardReq", take({reward(1), reward(2)}), "REWARD_NOT_READY");
    const auto items = f.send("TakeBattlePassRewardReq", take({reward(1)}), true).at("item_list");
    require(items.size() == 1 && items.front().at("item_id") == 102 && items.front().at("count") == 1);
    require(info().at("taken_reward_list") == Json::array({1}));
    f.denied("TakeBattlePassRewardReq", take({reward(1)}), "REWARD_ALREADY_CLAIMED");
    require(f.tested.size() == protocol::handlers::season_requests.size());
    for (auto req : protocol::handlers::season_requests) require(f.tested.contains(req));
}
