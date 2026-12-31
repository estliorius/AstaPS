#include "../src/protocol/investigation.hpp"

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
    if (!ok) throw std::runtime_error("Investigation packet assertion at line " + std::to_string(at.line()));
}

Json rules() {
    Json merged = empty;
    for (const auto* name : {"workshop.json", "investigation.json"}) {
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
    const std::int32_t uid = db.create_account("observer", "test password", 42).uid;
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
    const Json codex{{"codex_id_list", {2, 1}}};
    const Json marks{{"city_id_list", {1}}, {"is_for_mark", true}};
    const Json first{{"encounterId", 1}, {"avatarId", 7}};
    const Json basic{{"skill", "basic"}};
    const Json story{{"storyId", 1}};
    const auto counts = [&] {
        auto reply = f.send("QueryCodexMonsterBeKilledNumReq", codex);
        require(reply.at("codex_id_list") == codex.at("codex_id_list"));
        return reply.at("EPMPBOOADMH");
    };
    const auto detail = [&] {
        auto reply = f.send("GetInvestigationMonsterReq", marks);
        require(reply.at("is_for_mark") == true);
        const auto& list = reply.at("monster_list");
        require(list.size() == 2 && list.front().at("id") == 1);
        return list.front().at("_investigation_monster_detail_list").front();
    };

    require(counts() == Json::array({0, 0}));
    f.denied("QueryCodexMonsterBeKilledNumReq", {{"codex_id_list", {1, 1}}}, "DUPLICATE_ID");
    f.denied("QueryCodexMonsterBeKilledNumReq", {{"codex_id_list", {999}}}, "UNKNOWN_INVESTIGATION_MONSTER");
    f.denied("GetInvestigationMonsterReq", {{"city_id_list", {999}}}, "UNKNOWN_SCENE");
    f.denied("GetInvestigationMonsterReq", {{"city_id_list", {1, 1}}}, "DUPLICATE_ID");
    require(!f.send("GetInvestigationMonsterReq", marks).contains("monster_list"));
    require(f.send("GetInvestigationMonsterReq", empty).at("monster_list").size() == 2);
    f.players.execute(f.uid, "scene.enter", {{"sceneId", 1}});
    require(detail().at("pos").at("x") == 1);
    require(detail().at("_monster_config").at("group_id") == 1);
    require(!detail().value("is_alive", false));

    f.players.administer(f.uid, "avatar.grant", {{"avatarId", 7}});
    f.players.execute(f.uid, "story.start", story);
    f.players.execute(f.uid, "scene.interact", {{"entityId", 11}});
    f.players.execute(f.uid, "story.choose", {{"storyId", 1}, {"stageId", 3}, {"choiceId", 1}});
    f.players.execute(f.uid, "combat.start", first);
    require(detail().at("is_alive") == true);
    f.players.execute(f.uid, "combat.retreat", empty);
    require(!detail().value("is_alive", false) && counts() == Json::array({0, 0}));
    const auto win = [&] {
        f.players.execute(f.uid, "combat.start", first);
        f.players.execute(f.uid, "combat.turn", basic);
        f.players.execute(f.uid, "combat.turn", basic);
    };
    win();
    require(counts() == Json::array({0, 1}));
    const Json receipt{{"quest_id", 201}}, followup{{"quest_id", 202}};
    f.denied("TakeInvestigationTargetRewardReq", receipt, "REWARD_NOT_READY");
    f.players.execute(f.uid, "story.claim", story);
    require(f.send("TakeInvestigationTargetRewardReq", receipt, true) == receipt);
    f.denied("TakeInvestigationTargetRewardReq", followup, "REWARD_NOT_READY");
    win();
    require(counts() == Json::array({0, 2}));
    require(f.send("TakeInvestigationTargetRewardReq", followup, true) == followup);

    const Json daily{{"quest_id", 101}}, board{{"id", 1}};
    f.denied("TakeInvestigationRewardReq", board, "REWARD_NOT_READY");
    f.players.execute(f.uid, "daily.claim", empty);
    require(f.send("TakeInvestigationTargetRewardReq", daily, true) == daily);
    f.denied("TakeInvestigationTargetRewardReq", daily, "REWARD_ALREADY_CLAIMED");
    f.players.execute(f.uid, "shop.buy", {{"id", 11}, {"count", 2}});
    // Concurrent changes invalidate the staged grant. The subsequent packet
    // must be able to claim exactly once against the winning revision.
    const auto before = f.players.get(f.uid);
    domain::Players::Transaction stale(f.players, f.uid, before.version);
    stale.apply("investigation.claim", {{"investigationId", 1}});
    f.players.administer(f.uid, "avatar.grant", {{"avatarId", 8}});
    try {
        stale.commit();
        require(false);
    } catch (const storage::Conflict&) {}
    require(f.players.get(f.uid).state.at("inventory") == before.state.at("inventory"));
    require(f.send("TakeInvestigationRewardReq", board, true) == board);
    f.denied("TakeInvestigationRewardReq", board, "REWARD_ALREADY_CLAIMED");
    require(f.tested.size() == protocol::handlers::investigation_requests.size());
    for (auto req : protocol::handlers::investigation_requests) require(f.tested.contains(req));
}
