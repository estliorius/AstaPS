#include "packet_fixture.hpp"
#include "../src/protocol/trials.hpp"

using namespace io::xiaohua;
using namespace io::xiaohua::testing;

int main() {
    PacketFixture<> f(examples({"combat.json", "trials.json"}));
    constexpr auto enter = "EnterTrialAvatarActivityDungeonReq";
    constexpr auto claim = "ReceivedTrialAvatarActivityRewardReq";
    constexpr auto gallery = "GetAllSceneGalleryInfoReq";
    const Json first{{"trial_avatar_index_id", 301}, {"activity_id", 31}};
    const Json second{{"trial_avatar_index_id", 302}, {"activity_id", 31}};
    const Json reward{{"trial_avatar_index_id", 301}};
    require(f.send(gallery, empty, false).empty());
    f.denied(claim, reward, "TRIAL_REWARD_NOT_READY");
    f.denied(enter, second, "TRIAL_LOCKED");
    auto bad = first;
    bad["activity_id"] = 32;
    f.denied(enter, bad, "TRIAL_ENTRY_MISMATCH");
    bad = first;
    bad["enter_point_id"] = 2;
    f.denied(enter, bad, "TRIAL_ENTRY_MISMATCH");
    bad = first;
    bad["_enter_training_step"] = 1;
    f.denied(enter, bad, "INVALID_FIELDS");
    auto input = first;
    input["enter_point_id"] = 1;
    require(f.send(enter, input) == first);
    const auto uid = f.uid;
    auto state = f.players.get(uid).state;
    require(!state.contains("world") && !state.contains("combat"));
    const auto& fight = state.at("trials").at("active").at("fight");
    require(fight.at("members").front().at("avatarId") == 951);
    f.denied(enter, second, "TRIAL_IN_PROGRESS");
    f.denied(claim, reward, "TRIAL_REWARD_NOT_READY");
    auto view = f.send(gallery, empty, false).at("gallery_info_list").front();
    require(view.at("gallery_id") == 301 && view.at("owner_uid") == uid && view.at("player_count") == 1);
    require(view.at("stage") == "GalleryStageType_GALLERY_START" && view.at("end_time") > view.at("start_time"));
    require(view.at("progress_info_list").front().at("progress_stage_list") == Json::array({3}));

    auto act = [&](const char* skill) { f.players.execute(uid, "trials.turn", {{"skill", skill}}); };
    act("guard");
    const auto saved = f.players.get(uid).state.at("trials").at("active");
    require(f.send(enter, first) == first);
    require(f.players.get(uid).state.at("trials").at("active") == saved);
    const auto progress = f.send(gallery, empty, false).at("gallery_info_list").front().at("progress_info_list");
    require(progress.front().at("progress") == 1 && progress.back().at("key") == "skill.guard" &&
            progress.back().at("progress") == 1);
    act("basic");
    act("basic");
    state = f.players.get(uid).state;
    require(state.at("trials").at("last").at("result") == "win" && state.at("inventory").empty());
    require(f.send(gallery, empty, false).empty());
    f.denied(enter, first, "TRIAL_CLAIM_REQUIRED");
    f.uid = f.db.create_account("tester2", "a new password", 43).uid;
    f.denied(claim, reward, "TRIAL_REWARD_NOT_READY");
    require(f.send(gallery, empty, false).empty());
    f.uid = uid;
    require(f.send(claim, reward) == first);
    f.denied(claim, reward, "REWARD_ALREADY_CLAIMED");
    state = f.players.get(uid).state;
    require(state.at("inventory").at("110") == 1 && state.at("inventory").at("101") == 2);
    require(!state.contains("world") && !state.contains("combat"));
    require(f.send(enter, second) == second);
    f.players.execute(uid, "trials.exit", empty);
    require(f.send(gallery, empty, false).empty());
    require(f.tested.size() == protocol::handlers::trials_requests.size());
    for (auto request : protocol::handlers::trials_requests) require(f.tested.contains(request));
}
