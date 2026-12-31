#include "../src/protocol/challenge.hpp"
#include "packet_fixture.hpp"

namespace {
using namespace io::xiaohua;
using namespace io::xiaohua::testing;
using domain::Json;
const Json basic{{"skill", "basic"}};
const Json teams = Json::parse(R"({
    "difficulty": 1,
    "team_list": [
        {"avatar_list":[{"avatar_id":7}]},
        {"avatar_list":[{"avatar_id":8},{"avatar_id":9}]}
    ]
})");

} // namespace

int main() {
    PacketFixture<> f(examples({"combat.json", "challenge.json"}));
    const auto attack = [&](int turns) {
        for (int i = 0; i < turns; ++i) f.players.execute(f.uid, "challenge.turn", basic);
    };
    const Json first{{"difficulty", 1}}, party{{"avatar_id_list", {7}}}, other{{"avatar_id_list", {8}}};
    const auto data = [&] { return f.send("LeyLineChallengeGetDataReq", empty, false).at("data"); };
    const auto available = [&] { return f.send("LeyLineChallengeGetAvatarListReq", empty, false).at("avatar_id_list"); };
    require(data() == Json{{"activity_schedule_id", 1}});
    f.denied("LeyLineChallengeSetTeamReq", teams, "AVATAR_NOT_OWNED");
    for (int id : {7, 8, 9}) f.players.administer(f.uid, "avatar.grant", {{"avatarId", id}});
    require(available() == Json::array({7, 8, 9}));
    auto invalid = teams;
    auto& member = invalid.at("team_list").back().at("avatar_list").front();
    member["is_trial_avatar"] = true;
    f.denied("LeyLineChallengeSetTeamReq", invalid, "TRIAL_AVATAR_UNSUPPORTED");
    member.erase("is_trial_avatar");
    member["avatar_id"] = 7;
    f.denied("LeyLineChallengeEnterReq", invalid, "DUPLICATE_AVATAR");
    require(f.send("LeyLineChallengeSetTeamReq", teams).empty());
    require(f.send("LeyLineChallengeEnterReq", first) == party);
    const auto entered = f.players.get(f.uid);
    for (const auto* action : {"combat.start", "field.start", "tower.select", "tower.enter"}) {
        try {
            f.players.execute(f.uid, action, empty);
            require(false);
        } catch (const domain::Error& error) {
            require(string_view(error.what()) == "CHALLENGE_IN_PROGRESS");
        }
        require(f.players.get(f.uid).version == entered.version);
    }
    require(f.send("LeyLineChallengeTerminateReq").empty());
    f.denied("LeyLineChallengeTakeRewardReq", empty, "REWARD_NOT_READY");
    require(f.send("LeyLineChallengeEnterReq", teams) == party);
    f.denied("LeyLineChallengeSetRoundTeamReq", {{"round_id", 2}, {"avatar_id_list", {7}}}, "DUPLICATE_AVATAR");
    const Json edit{{"round_id", 2}, {"team", {{"avatar_list", Json::array({{{"avatar_id", 8}}})}}}};
    require(f.send("LeyLineChallengeSetRoundTeamReq", edit) == other);
    f.denied("LeyLineChallengeStartReq", other, "CHALLENGE_TEAM_MISMATCH");
    require(f.send("LeyLineChallengeStartReq", party) == party);
    attack(1);
    f.denied("LeyLineChallengeRetryReq", other, "CHALLENGE_TEAM_MISMATCH");
    require(f.send("LeyLineChallengeRetryReq") == party);
    attack(2);
    require(available() == Json::array({8, 9}));
    require(f.send("LeyLineChallengeSetRoundTeamReq", {{"round_id", 2}, {"avatar_id_list", {8}}}) == other);
    require(f.send("LeyLineChallengeStartReq") == other);
    attack(9);
    const auto record = data().at("schedule_record_list").front();
    require(record.at("schedule_id") == 1 && record.at("difficulty") == 1);
    const auto& rounds = record.at("record_list");
    require(rounds.size() == 2 && rounds.front().at("cost_time") == 3 && rounds.back().at("cost_time") == 9);
    require(rounds.back().at("team_info_list").front().at("avatar_info_list").front().at("avatar_id") == 8);
    f.denied("LeyLineChallengeTakeRewardReq", {{"resin_cost_count", 1}}, "INVALID_FIELDS");
    const auto before = f.players.get(f.uid);
    domain::Players::Transaction stale(f.players, f.uid, before.version);
    stale.apply("challenge.claim", empty);
    f.players.execute(f.uid, "profile.update", {{"signature", "归航"}});
    try {
        stale.commit();
        require(false);
    } catch (const storage::Conflict&) {}
    require(f.players.get(f.uid).state.at("inventory").empty());
    const auto items = f.send("LeyLineChallengeTakeRewardReq").at("item_list");
    require(items == Json::array({{{"item_id", 110}, {"count", 2}}}));
    f.denied("LeyLineChallengeTakeRewardReq", empty, "REWARD_NOT_READY");
    require(f.players.get(f.uid).state.at("inventory") == Json{{"110", 2}});
    require(f.tested.size() == protocol::handlers::challenge_requests.size());
    for (auto name : protocol::handlers::challenge_requests) require(f.tested.contains(name));
}
