#include "example_rules.hpp"
#include <io/xiaohua/domain/players.hpp>
#include <io/xiaohua/domain/fireworks.hpp>
#include <io/xiaohua/domain/sculpture.hpp>

using namespace io::xiaohua;
using namespace io::xiaohua::testing;

namespace {
Json configuration() {
    auto data = examples({"workshop.json"});
    data["scenes"]["1"]["onSculpture"]["961"] = Json::parse(R"([{"op":"flag","flagId":785}])");
    data["scenes"]["1"]["onFireworks"]["951"] = Json::parse(R"([{"op":"flag","flagId":786}])");
    return data;
}

struct Journey {
    domain::Rules rules{configuration()};
    Json state{{"schema", 1}, {"profile", {{"level", 1}}}, {"inventory", {{"101", 10}}},
               {"world", {{"avatars", {{"7", empty}}}}}};
    std::int64_t now = 10000;

    void run(string_view name, const Json& args) {
        // Model the storage boundary, including a restart between operations.
        auto next = Json::parse(state.dump());
        rules.apply(next, name, args, ++now, false);
        state.swap(next);
    }
    void deny(string_view name, const Json& args, string_view code) {
        const auto before = state;
        try {
            run(name, args);
            require(false);
        } catch (const domain::Error& error) {
            require(code == error.what());
            require(before == state);
        }
    }
    void first_chapter() {
        run("story.start", {{"storyId", 11}});
        run("story.choose", {{"storyId", 11}, {"stageId", 1}, {"choiceId", 1}});
        run("combat.start", {{"encounterId", 71}, {"avatarId", 7}});
        for (const auto* skill : {"guard", "flare", "basic", "mend", "basic", "flare", "guard", "mend", "basic", "basic"})
            run("combat.turn", {{"skill", skill}});
        run("story.continue", {{"storyId", 11}, {"stageId", 4}});
        run("story.claim", {{"storyId", 11}});
    }
    void enter() {
        run("scene.enter", {{"sceneId", 1}});
        run("scene.interact", {{"entityId", 11}});
    }
    void lantern() {
        run("sculpture.select", {{"type", 96}, {"modelId", 961}, {"autoReplace", false}});
        run("sculpture.build", {{"modelId", 961}, {"layerId", 91}, {"position", {2, 0, -1}},
                                {"iconId", 1}, {"direction", 90}});
        const auto lights = domain::sculpture::visible(state, rules.catalog(), now);
        require(lights.size() == 1 && lights.front().at("modelId") == 961);
        require(state.at("scene").at("flags").at("785") == true);
    }
    void signal() {
        run("fireworks.reform", {{"effectId", 9511}, {"color", 1}, {"height", 1}, {"size", 1}});
        run("fireworks.reform", {{"effectId", 9512}, {"color", 3}, {"height", 3}, {"size", 2}});
        run("fireworks.launch", {{"schemeId", 951}, {"effectIds", {9511, 9512}}, {"repeat", 1}, {"interval", 2}});
        const auto view = domain::fireworks::visible(state, rules.catalog(), now);
        require(view.at("schemeId") == 951 && view.at("slot") == 1);
        require(domain::fireworks::visible(state, rules.catalog(), now + 2).at("slot") == 2);
        require(domain::fireworks::visible(state, rules.catalog(), now + 4).empty());
        require(state.at("scene").at("flags").at("786") == true);
    }
};

void journey(bool early, bool reverse) {
    Journey game;
    const Json quest{{"storyId", 12}};
    game.deny("story.start", quest, "PREREQUISITE_NOT_MET");
    game.first_chapter();
    game.enter();
    if (!early) game.run("story.start", quest);
    if (reverse) game.signal();
    game.lantern();
    if (!early && !reverse) {
        require(game.state.at("stories").at("12").at("stageId") == 2);
        game.deny("story.claim", quest, "REWARD_NOT_READY");
    }
    if (!reverse) game.signal();
    if (early) {
        const auto id = game.state.at("sculpture").at("works").at("9611").at("entityId");
        game.run("sculpture.remove", {{"sceneId", 1}, {"entityId", id}});
        game.now += 600;
        game.run("story.start", quest);
    }
    const auto& entry = game.state.at("stories").at("12");
    require(entry.at("stageId") == 3 && entry.contains("completedAt"));
    const auto prior = game.state.at("inventory").value("110", 0);
    game.run("story.claim", quest);
    require(game.state.at("inventory").at("110") == prior + 1);
    game.deny("story.claim", quest, "REWARD_ALREADY_CLAIMED");
}
} // namespace

int main() {
    for (bool early : {false, true}) for (bool reverse : {false, true}) journey(early, reverse);
}
