#include "packet_fixture.hpp"
#include "../src/protocol/gallery.hpp"

using namespace io::xiaohua;
using namespace io::xiaohua::testing;

int main() {
    auto config = examples({"gallery.json", "draws.json"});
    config["draws"]["schedules"]["931"]["guarantee"] = 1;
    PacketFixture<> f(config);
    f.players.administer(f.uid, "avatar.grant", {{"avatarId", 7}});
    constexpr auto self = "_GetBeyondPlayerInfoReq", profile = "_GetBeyondPlayerSocialInfoReq";
    constexpr auto make = "_BeyondCreateHallReq", enter = "BeyondEnterDefaultHallReq";
    constexpr auto select = "BeyondChangeHallAvatarReq", portrait = "SetBeyondProfilePictureReq";
    constexpr auto change = "BeyondHallSwitchSceneTemplateReq", wear = "BeyondSaveCostumeReq";
    constexpr auto collect = "_BeyondDoGachaReq", schedules = "GetBeyondGachaInfoReq";
    const Json private_query{{"player_uid_list", Json::array({f.uid})}};
    const auto initial = f.send(self, private_query, false);
    require(initial.at("_beyond_player_info").front().at("uid") == f.uid);
    for (const auto* query : {self, profile}) {
        f.denied(query, {{"player_uid_list", {f.uid, f.uid + 1}}}, "GALLERY_SELF_ONLY");
        f.denied(query, {{"player_uid_list", {f.uid + 1}}}, "GALLERY_SELF_ONLY");
    }
    f.denied(enter, empty, "GALLERY_SLOT_EMPTY");
    const Json stage{{"template_id", 981}, {"slot_id", 1}};
    Json unlocked = stage;
    unlocked["_auth_mode"] = "_BeyondHallAuthMode_HALL_AUTH_MODE_FREEDOM";
    f.denied(make, unlocked, "GALLERY_PRIVATE_ONLY");
    const auto created = f.send(make, stage);
    require(created.at("created_hall_guid") == std::to_string(static_cast<std::int64_t>(f.uid) * 8 + 1));
    f.denied(make, stage, "GALLERY_SLOT_USED");
    const Json second{{"template_id", 982}, {"slot_id", 2}};
    f.send(make, second);
    f.denied(change, stage, "GALLERY_STALE");
    const auto opened = f.send(enter, empty, true, "BeyondHallSceneInfoNotify");
    require(opened.at("scene_id") == 9811 && opened.at("slot").at("basic_info") == stage);
    const auto joined = f.send(self, {{"reason", 1}}, false);
    require(joined.at("_beyond_player_info").front().at("world_type") == "BeyondPlayerWorldType_BEYOND");
    require(joined.at("reason") == 1);
    f.send(change, {{"template_id", 983}, {"slot_id", 1}});
    f.denied(select, {{"avatar_guid", "8"}}, "AVATAR_NOT_OWNED");
    require(f.send(select, {{"avatar_guid", "7"}}).at("avatar_guid") == "7");
    f.denied(portrait, {{"profile_picture_id", 8}}, "AVATAR_NOT_OWNED");
    f.send(portrait, {{"profile_picture_id", 7}});
    const auto page = f.send(profile, private_query, false);
    const auto& info = page.at("_beyond_player_social_info_list").front();
    require(info.at("_beyond_profile_picture").at("_profile_picture_id") == 7);
    require(info.at("uid") == f.uid && !info.contains("blacklist_uid_list") && !info.contains("signature"));

    Json style{{"avatar_guid", "7"}, {"save_request_id", 1}};
    auto& pieces = style["_costume_set_detail"]["_costume_set"]["_piece_info"];
    pieces = Json::array({Json{{"costume_id", 9803}, {"_costume_slot_index", 1}}});
    f.denied(wear, style, "GALLERY_PIECE_LOCKED");
    pieces[0]["_costume_slot_index"] = 2;
    f.denied(wear, style, "GALLERY_INVALID_PIECES");
    pieces[0]["_costume_slot_index"] = 1;

    const auto available = f.send(schedules, empty, false, "_GetBeyondGachaInfoRsp");
    require(available.at("verify_code") == 1);
    const auto& preview = available.at("_beyond_gacha_info_list").front();
    require(preview.at("schedule_id") == 931 && preview.at("_beyond_gacha_type") == 93);
    const Json panel{{"gacha_type", 93}, {"gacha_schedule_id", 931}};
    f.send("GachaOpenWishNotify", panel);
    auto preferred = panel;
    preferred["item_id"] = 9301;
    f.send("GachaWishReq", preferred);
    Json receive{{"_beyond_gacha_type", 93}, {"schedule_id", 931}, {"gacha_times", 2}, {"verify_code", 1}};
    f.denied(collect, receive, "DRAW_STALE");
    receive["verify_code"] = 3;
    const Json envelope{{"message_id", f.registry.id(collect).value()}};
    f.denied("UnionCmdNotify", {{"cmd_list", {envelope}}}, "INVALID_BATCH_MEMBER");
    const auto earned = f.send(collect, receive);
    const auto& items = earned.at("_beyond_gacha_item_list");
    require(items.size() == 2 && items.front().at("item_param").at("item_id") == 9301);
    require(items.front().at("_is_beyond_gacha_item_new") == true);
    require(items.back().at("transfer_item_list").front().at("item_param").at("count") == 1);
    f.denied(collect, receive, "DRAW_STALE");
    const auto shared = f.send("GetGachaInfoReq", empty, false);
    require(shared.at("gacha_random") == 4 && shared.at("gacha_info_list").front().at("left_gacha_times") == 1);
    auto regular = panel;
    regular["gacha_random"] = 4;
    regular["gacha_times"] = 1;
    f.send("DoGachaReq", regular);
    require(f.send(schedules, empty, false, "_GetBeyondGachaInfoRsp").at("verify_code") == 5);
    receive["verify_code"] = 5;
    receive["gacha_times"] = 1;
    f.denied(collect, receive, "LIMIT_REACHED");

    const auto reply = f.send(wear, style);
    require(reply.at("avatar_guid") == "7" && reply.at("data_index") == 1 && reply.at("save_request_id") == 1);
    f.denied(wear, style, "GALLERY_STALE");
    const auto state = f.players.get(f.uid).state;
    require(state.at("gallery").at("slots").at("1").at("pieces") == Json::array({9803}));
    require(!state.at("gallery").contains("exhibit") && state.at("inventory").at("109") == 4);
    for (const auto name : protocol::handlers::gallery_requests) require(f.tested.contains(std::string(name)));
}
