#include "packet_fixture.hpp"
#include "../src/protocol/growth.hpp"

namespace {
using namespace io::xiaohua;
using namespace io::xiaohua::testing;
constexpr auto train = "AvatarPromotionLevelReq", collect = "TakeAchievementGoalRewardReq";
Json groups(std::initializer_list<int> ids) { return {{"id_list", std::vector<int>(ids)}}; }
Json goal(int level, const char* guid = "7") { return {{"avatar_guid", guid}, {"target_level", level}}; }

void growth() {
    PacketFixture<> f(examples({"workshop.json"}));
    f.players.administer(f.uid, "avatar.grant", {{"avatarId", 7}});
    f.denied(train, goal(2, "9"), "AVATAR_NOT_OWNED");
    f.denied(train, goal(2), "INSUFFICIENT_ITEMS");
    f.denied(collect, groups({1}), "REWARD_NOT_READY");

    f.players.execute(f.uid, "daily.claim", empty);
    const auto profile = f.players.get(f.uid).state.at("profile");
    require(profile.at("level") == 2 && profile.at("exp") == 0);
    require(profile.at("levelRewards").at("2").contains("pendingRewards"));
    f.denied(collect, groups({1, 2}), "REWARD_NOT_READY");
    f.denied(collect, groups({1, 1}), "DUPLICATE_ACHIEVEMENT_GROUP");
    const auto items = f.send(collect, groups({1}));
    require(items.at("item_list") == Json::array({Json{{"item_id", 105}, {"count", 6}}}));
    f.denied(collect, groups({1}), "REWARD_ALREADY_CLAIMED");
    f.denied(train, goal(4), "INVALID_TARGET_LEVEL");
    const auto result = f.send(train, goal(3));
    require(result.at("old_level") == 1 && result.at("cur_level") == 3 && result.at("avatar_guid") == "7");
    require(!f.players.get(f.uid).state.at("inventory").contains("105"));
    f.denied(train, goal(3), "INVALID_TARGET_LEVEL");

    f.players.execute(f.uid, "quest.accept", {{"questId", 1}});
    f.players.execute(f.uid, "shop.buy", {{"id", 11}, {"count", 2}});
    f.players.execute(f.uid, "quest.claim", {{"questId", 1}});
    require(f.players.get(f.uid).state.at("profile").at("level") == 3);
    f.players.execute(f.uid, "player.level.claim", {{"level", 3}});
    f.players.execute(f.uid, "avatar.promote", {{"avatarId", 7}});
    f.send(collect, groups({2}));
    require(f.send(train, goal(4)).at("cur_level") == 4);
    require(f.tested.size() == protocol::handlers::growth_requests.size());
    for (auto name : protocol::handlers::growth_requests) require(f.tested.contains(name));
}

void grants() {
    auto data = examples({"workshop.json"});
    auto& groups_config = data.at("world").at("achievementGroups");
    groups_config.at("2")["requires"] = {1};
    PacketFixture<> f(data);
    f.players.execute(f.uid, "daily.claim", empty);
    const auto response = f.send(collect, groups({1, 2}));
    require(response.at("item_list") == Json::array({Json{{"item_id", 105}, {"count", 12}}}));
    require(f.players.get(f.uid).state.at("inventory").at("105") == 12);
    f.denied(collect, groups({2}), "REWARD_ALREADY_CLAIMED");
}
} // namespace

int main() {
    growth();
    grants();
}
