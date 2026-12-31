#include "../src/protocol/tower.hpp"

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
    if (!ok) throw std::runtime_error("Tower packet assertion at line " + std::to_string(at.line()));
}

Json rules() {
    Json merged = empty;
    for (const auto* name : {"combat.json", "tower.json"}) {
        std::ifstream file(std::filesystem::path(__FILE__).parent_path().parent_path() / "examples" / name);
        require(file.good());
        merged.update(Json::parse(file));
    }
    merged["stories"]["1"] = Json::parse(R"({
      "title":"First ascent", "start":1, "stages":{
        "1":{"type":"objective","text":"Clear the first floor","signal":"tower.clear","id":1,"target":1,"next":2},
        "2":{"type":"ending","text":"Bell restored"}
      }
    })");
    merged["seasons"]["1"] = Json::parse(R"({
      "title":"Watch", "startsAt":0, "endsAt":4102444800, "weeklyCap":10, "scoreLimit":10,
      "tasks":{"1":{"signal":"tower.clear","id":1,"target":2,"reset":"never","points":10}},
      "tiers":{"1":{"points":10,"plans":{"1":{"201":1}}}}
    })");
    return merged;
}

struct Fixture {
    protocol::Registry registry;
    storage::Repository db{":memory:"};
    domain::Players players{db, rules()};
    protocol::Dispatcher dispatcher{registry, players};
    const std::int32_t uid = db.create_account("climber", "test password", 42).uid;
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
    f.players.administer(f.uid, "avatar.grant", {{"avatarId", 7}});
    f.players.execute(f.uid, "story.start", {{"storyId", 1}});
    const Json floor{{"floor_id", 1}};
    const auto team = [](const Json& ids) {
        const Json selected{{"tower_team_id", 1}, {"avatar_guid_list", ids}};
        return Json{{"floor_id", 1}, {"tower_team_list", Json::array({selected})}};
    };
    const auto read = [&]() { return f.send("TowerAllDataReq", {{"is_interact", true}}); };
    const Json buff{{"tower_buff_id", 1}};
    const Json choice{{"tower_buff_id", 3}};
    const auto initial = read();
    require(initial.at("cur_level_record").at("is_empty") == true);
    require(initial.at("is_first_interact") == true && !f.players.get(f.uid).state.contains("tower"));
    f.denied("TowerGetFloorStarRewardReq", floor, "REWARD_NOT_READY");
    f.denied("TowerTeamSelectReq", team({"7", "7"}), "DUPLICATE_AVATAR");
    f.denied("TowerTeamSelectReq", team({"8"}), "AVATAR_NOT_OWNED");
    f.denied("TowerTeamSelectReq", team({"4294967297"}), "INVALID_ID");
    require(f.send("TowerTeamSelectReq", team({"7"}), true).empty());
    f.denied("TowerBuffSelectReq", buff, "INVALID_TOWER_PHASE");
    f.denied("TowerEnterLevelReq", {{"enter_point_id", 2}}, "INVALID_TOWER_ENTRY");
    auto enter = f.send("TowerEnterLevelReq", {{"enter_point_id", 1}}, true);
    require(enter.at("floor_id") == 1 && enter.at("level_index") == 1);
    require(enter.at("tower_buff_id_list") == Json::array({1, 2}));
    f.denied("TowerBuffSelectReq", choice, "UNKNOWN_TOWER_BUFF");
    require(f.send("TowerBuffSelectReq", buff, true) == buff);
    const auto active = read().at("cur_level_record");
    require(active.at("buff_id_list") == Json::array({1}));
    require(active.at("tower_team_list").front().at("avatar_guid_list").front() == "7");
    require(f.send("TowerSurrenderReq", {{"is_reconfigure_party", true}}, true).empty());
    f.denied("TowerSurrenderReq", empty, "NO_ACTIVE_TOWER");
    require(!f.players.get(f.uid).state.at("tower").contains("team"));
    require(!f.players.get(f.uid).state.at("stories").at("1").contains("completedAt"));
    f.send("TowerTeamSelectReq", team({"7"}), true);
    f.send("TowerEnterLevelReq", empty, true);
    f.send("TowerBuffSelectReq", buff, true);
    f.players.execute(f.uid, "tower.turn", {{"skill", "flare"}});
    enter = f.send("TowerEnterLevelReq", empty, true);
    require(enter.at("level_index") == 2 && enter.at("tower_buff_id_list") == Json::array({2, 3}));
    f.send("TowerBuffSelectReq", choice, true);
    for (int i = 0; i < 7; ++i) f.players.execute(f.uid, "tower.turn", {{"skill", "basic"}});
    const auto won = read();
    require(won.at("is_finished_entrance_floor") == true && won.at("valid_tower_record_num") == 1);
    const auto& record = won.at("tower_floor_record_list").front();
    require(record.at("passed_level_map") == Json{{"1", 3}, {"2", 2}});
    require(record.at("passed_level_record_list").at(0).at("satisfied_cond_list") == Json::array({1, 2, 3}));
    const auto cleared = f.players.get(f.uid);
    require(cleared.state.at("stories").at("1").contains("completedAt"));
    require(cleared.state.at("seasons").at("1").at("tasks").at("1").at("progress") == 1);
    // Simulate another writer committing between staging a grant and saving it.
    domain::Players::Transaction stale(f.players, f.uid, cleared.version);
    stale.apply("tower.claim", {{"floorId", 1}});
    f.players.administer(f.uid, "avatar.grant", {{"avatarId", 8}});
    try {
        stale.commit();
        require(false);
    } catch (const storage::Conflict&) {}
    const auto unchanged = f.players.get(f.uid);
    require(unchanged.state.at("inventory").empty());
    require(unchanged.state.at("tower").at("pending").contains("1"));
    require(f.send("TowerGetFloorStarRewardReq", floor, true) == floor);
    require(read().at("tower_floor_record_list").front().at("floor_star_reward_progress") == 1);
    f.denied("TowerGetFloorStarRewardReq", floor, "REWARD_NOT_READY");
    require(f.players.get(f.uid).state.at("inventory") == Json{{"101", 2}, {"110", 1}});
    require(f.tested.size() == protocol::handlers::tower_requests.size());
    for (auto req : protocol::handlers::tower_requests) require(f.tested.contains(req));
}
