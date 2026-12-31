#include "packet_fixture.hpp"
#include "../src/protocol/residents.hpp"
#include <io/xiaohua/domain/housing.hpp>

using namespace io::xiaohua;
using namespace io::xiaohua::testing;

int main() {
    const auto rules = examples({"housing.json", "training.json", "residents.json"});
    PacketFixture<> f(rules);
    constexpr auto summon = "HomeAvatarSummonEventReq";
    constexpr auto finish = "HomeAvatarSummonFinishReq";
    constexpr auto talk = "HomeAvatarTalkReq";
    constexpr auto claim = "HomeAvatarRewardEventGetReq";
    constexpr auto collect = "HomeResourceTakeFetterExpReq";
    const Json seat{{"avatar_id", 7}, {"suit_id", 91}, {"guid", 1}};
    const Json chat{{"avatar_id", 7}, {"talk_id", 901}}, choose{{"avatar_id", 7}, {"talk_id", 911}};
    const Json event{{"event_id", 91}}, reward{{"avatar_id", 7}, {"event_id", 91}};
    f.denied(summon, seat, "HOME_REQUIRED");
    f.players.administer(f.uid, "avatar.grant", {{"avatarId", 7}});
    auto initial = f.players.administer(f.uid, "inventory.give", {{"items", {{"42", 1}, {"101", 1}}}});
    auto home = [&](string_view action, const Json& args, std::int64_t now) {
        require(domain::housing::apply(initial.state, action, args, rules, now, false));
    };
    home("home.enter", empty, 100);
    home("home.make", {{"furnitureId", 801}}, 100);
    home("home.take", {{"slotId", 1}, {"furnitureId", 801}}, 105);
    home("home.edit", {{"enabled", true}}, 105);
    home("home.editReady", empty, 105);
    home("home.arrange", Json::parse(R"({"placements":[{"furnitureId":801,"x":1,"z":1,"rotation":0}]})"), 105);
    home("home.edit", {{"enabled", false}}, 105);
    f.db.save_player(f.uid, initial.version, initial.state);

    f.denied(collect, empty, "NO_RESIDENT_EXP");
    require(f.send(talk, chat).at("avatar_talk_info").at("finish_talk_id_list") == Json::array({901}));
    f.denied(talk, chat, "RESIDENT_ALREADY_TALKED");
    auto bad = seat;
    bad["guid"] = 2;
    f.denied(summon, bad, "RESIDENT_FURNITURE_REQUIRED");
    bad = seat;
    bad["avatar_id"] = 8;
    f.denied(summon, bad, "RESIDENT_AVATAR_MISMATCH");
    auto active = f.send(summon, seat, true, "HomeAvatarSummonAllEventNotify").at("summon_event_list").front();
    require(active.at("guid") == 1 && active.at("event_id") == 91 && active.at("avatar_id") == 7);
    require(active.at("event_over_time") == f.players.get(f.uid).state.at("residents").at("active").at("expiresAt"));
    f.denied(finish, event, "RESIDENT_TALK_REQUIRED");
    require(f.send(talk, choose).at("avatar_talk_info").at("finish_talk_id_list") == Json::array({901, 911}));
    f.denied(talk, choose, "RESIDENT_TALK_SELECTED");
    auto triggered = f.send(finish, event, true, "HomeAvatarRewardEventNotify");
    require(triggered.at("pending_list").front() == triggered.at("reward_event"));
    require(triggered.at("reward_event").at("suite_id") == 91);
    f.denied(finish, event, "RESIDENT_EVENT_REQUIRED");
    f.denied(claim, {{"avatar_id", 8}, {"event_id", 91}}, "RESIDENT_AVATAR_MISMATCH");
    const auto items = f.send(claim, reward).at("item_list");
    require(items.size() == 1 && items.front().at("item_id") == 102 && items.front().at("count") == 2);
    f.denied(claim, reward, "REWARD_ALREADY_CLAIMED");
    const auto value = f.send(collect).at("fetter_exp");
    require(value.at("store_limit") == 30 && value.value("store_value", 0) == 0 && value.contains("next_refresh_time"));
    f.denied(collect, empty, "NO_RESIDENT_EXP");
    require(f.players.get(f.uid).state.at("world").at("avatars").at("7").at("fetterLevel") == 2);

    const auto other = f.db.create_account("fisher", "another test password", 43).uid;
    f.players.execute(other, "home.enter", empty);
    f.uid = other;
    f.denied(talk, chat, "AVATAR_NOT_OWNED");
    f.denied(claim, reward, "RESIDENT_REWARD_REQUIRED");
    f.denied(collect, empty, "NO_RESIDENT_EXP");
    require(f.tested.size() == protocol::handlers::residents_requests.size());
    for (auto name : protocol::handlers::residents_requests) require(f.tested.contains(name));
}
