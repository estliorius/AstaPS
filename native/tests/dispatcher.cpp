#include <io/xiaohua/protocol/dispatcher.hpp>

#include "../src/protocol/areas.hpp"
#include "../src/protocol/beacons.hpp"
#include "../src/protocol/gallery.hpp"
#include "../src/protocol/advisor.hpp"
#include "../src/protocol/sculpture.hpp"
#include "../src/protocol/fireworks.hpp"
#include "../src/protocol/draws.hpp"
#include "../src/protocol/exchange.hpp"
#include "../src/protocol/transit.hpp"
#include "../src/protocol/reclamation.hpp"
#include "../src/protocol/estates.hpp"
#include "../src/protocol/resonance.hpp"
#include "../src/protocol/journal.hpp"
#include "../src/protocol/bargains.hpp"
#include "../src/protocol/devices.hpp"
#include "../src/protocol/perception.hpp"
#include "../src/protocol/objectives.hpp"
#include "../src/protocol/trials.hpp"
#include "../src/protocol/hazards.hpp"
#include "../src/protocol/abilities.hpp"
#include "../src/protocol/residents.hpp"
#include "../src/protocol/facilities.hpp"
#include "../src/protocol/growth.hpp"
#include "../src/protocol/presets.hpp"
#include "../src/protocol/civic.hpp"
#include "../src/protocol/field.hpp"
#include "../src/protocol/challenge.hpp"
#include "../src/protocol/story.hpp"
#include "../src/protocol/scenarios.hpp"
#include "../src/protocol/supplies.hpp"
#include "../src/protocol/onboarding.hpp"
#include "../src/protocol/investigation.hpp"
#include "../src/protocol/coop.hpp"
#include "../src/protocol/tower.hpp"
#include "../src/protocol/gear.hpp"
#include "../src/protocol/housing.hpp"
#include "../src/protocol/seasons.hpp"
#include "../src/protocol/navigation.hpp"
#include <future>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <set>
#include <source_location>
#include <vector>

namespace {
using namespace io::xiaohua;
using domain::Json;
using protocol::Frame;
using std::string_view;

void require(bool success, std::source_location where = std::source_location::current()) {
    if (!success) throw std::runtime_error("dispatcher check failed on line " + std::to_string(where.line()));
}

template<class Exception, class Action>
void rejects(Action action, string_view code = {}, std::source_location where = std::source_location::current()) {
    try {
        action();
    } catch (const Exception& error) {
        if (code.empty() || error.what() == code) return;
        throw std::runtime_error("unexpected rejection on line " + std::to_string(where.line()) + ": " + error.what());
    }
    throw std::runtime_error("request accepted on line " + std::to_string(where.line()));
}

Json rules() {
    auto result = Json::parse(R"({
        "economy":{
            "daily":{"10":30},
            "usable":{"601":{"choices":{"1":{"602":3},"2":{"603":2}}}},
            "shop":{
                "1":{"cost":{"10":2},"items":{"11":3},"limit":5,"refresh":"daily"},
                "2":{"cost":{"10":1},"items":{"12":1}},
                "3":{"cost":{"10":1},"items":{"11":1,"12":1}}
            },
            "recipes":{"8":{"cost":{"11":2},"items":{"12":3}}}
        },
        "world":{
            "scenes":{"5":{"points":{"4":{"position":[1,-2,3]},"8":{"position":[4,5,6],"locked":true}}}},
            "quests":{"1":{"target":1}},
            "achievements":{"2":{"target":1,"rewards":{"20":4}},"3":{"target":1,"rewards":{"21":1}}}
        }
    })");
    const auto examples = std::filesystem::path(__FILE__).parent_path().parent_path() / "examples";
    for (const auto* filename : {"production.json", "equipment.json", "progression.json", "expeditions.json", "training.json"}) {
        std::ifstream file(examples / filename);
        require(file.good());
        result.update(Json::parse(file));
    }
    result["production"]["recipes"]["1"]["seconds"] = 600;
    return result;
}

struct Fixture {
    protocol::Registry registry;
    storage::Repository db{":memory:"};
    domain::Players players{db, rules()};
    protocol::Dispatcher dispatcher{registry, players};
    const std::int32_t uid = db.create_account("player", "test password", 42).uid;
    std::set<std::string> tested;

    Frame frame(string_view name, const Json& input) const {
        const auto head = registry.encode("PacketHead", {{"client_sequence_id", UINT32_MAX}, {"sent_ms", "1"}});
        const auto bytes = Frame{registry.id(name).value(), head, registry.encode(name, input)}.serialize();
        return Frame::parse(bytes);
    }

    Json send(string_view name, const Json& input = Json::object(), bool write = true) {
        const auto version = players.get(uid).version;
        auto request = frame(name, input);
        if (write) {
            rejects<domain::Error>([&] { dispatcher.dispatch(uid, request, {}); }, "REVISION_REQUIRED");
        }
        auto reply = dispatcher.dispatch(uid, request, write ? std::optional(version) : std::nullopt);
        auto result = Frame::parse(reply.frame.serialize());
        auto header = registry.decode("PacketHead", result.header);
        require(header.size() == 2 && header.at("client_sequence_id") == UINT32_MAX && header.at("sent_ms") != "1");
        std::string response(name);
        if (name == "GetAllMailNotify") response = "GetAllMailResultNotify";
        else if (name == "AvatarFetterLevelRewardReq") response = "AvatarFetterRewardGetNotify";
        else if (name == "ReadMailNotify" || name == "ChangeMailStarNotify") response = "MailChangeNotify";
        else response.replace(response.size() - 3, 3, "Rsp");
        require(registry.name(result.opcode) == response);
        if (name == "PingReq") require(!reply.revision);
        else require(reply.revision == version + write);
        require(players.get(uid).version == version + write);
        tested.emplace(name);
        return registry.decode(response, result.body);
    }

    void error(string_view name, const Json& input, string_view code) const {
        auto before = players.get(uid);
        auto request = frame(name, input);
        rejects<domain::Error>([&] { dispatcher.dispatch(uid, request, before.version); }, code);
        auto after = players.get(uid);
        require(before.state == after.state && before.version == after.version);
    }

    void admin(string_view action, const Json& args) { players.administer(uid, action, args); }
};

void framing(Fixture& f) {
    f.error("PingRsp", Json::object(), "UNSUPPORTED_PACKET");
    f.error("GmTalkReq", Json::object(), "UNSUPPORTED_PACKET");
    rejects<domain::Error>([&] { f.dispatcher.dispatch(f.uid, Frame{65535, {}, {}}, {}); }, "UNSUPPORTED_PACKET");
    auto bad = f.frame("SetPlayerNameReq", {{"nick_name", "Changed"}});
    bad.header = f.registry.encode("PacketHead", {{"_fragment_count", 2}});
    rejects<std::invalid_argument>([&] { f.dispatcher.dispatch(f.uid, bad, 0); });
    bad.header = "\x80";
    rejects<std::invalid_argument>([&] { f.dispatcher.dispatch(f.uid, bad, 0); });
    bad.header.clear();
    bad.body = "\x80";
    rejects<std::invalid_argument>([&] { f.dispatcher.dispatch(f.uid, bad, 0); });
    bad.body.resize(protocol::max_body_bytes + 1);
    rejects<std::invalid_argument>([&] { f.dispatcher.dispatch(f.uid, bad, 0); });
    require(!f.db.load_player(f.uid));
    const Json ping{{"client_time", UINT32_MAX}, {"seq", 17}};
    require(f.send("PingReq", ping, false) == ping);
    require(f.send("PingReq", Json::object(), false).empty());
    // Literal wire example in docs/packets.md, independent of the encoder.
    constexpr string_view wire("\x45\x67\x1e\xf1\x00\x02\x00\x00\x00\x04\x18\x39\x60\x0b\x68\x25\x89\xab", 18);
    const auto reply = f.dispatcher.dispatch(f.uid, Frame::parse(wire), {}).frame;
    require(reply.opcode == 25922 && reply.body == "\x28\x25\x48\x0b");
    require(f.registry.decode("PacketHead", reply.header).at("client_sequence_id") == 57);
}

void profile(Fixture& f) {
    f.error("GetPlayerSocialDetailReq", {{"uid", 7}}, "UID_MISMATCH");
    f.error("GetOnlinePlayerInfoReq", {{"target_uid", UINT32_MAX}}, "UID_MISMATCH");
    f.error("GetOnlinePlayerInfoReq", {{"online_id", "any"}}, "UNSUPPORTED_TARGET");
    require(f.send("SetPlayerNameReq", {{"nick_name", "小花"}}).at("nick_name") == "小花");
    require(f.send("SetPlayerSignatureReq", {{"signature", "Hello"}}).at("signature") == "Hello");
    const Json birthday{{"birthday", {{"month", 2}, {"day", 29}}}};
    f.error("SetPlayerBirthdayReq", {{"birthday", {{"month", 2}, {"day", 30}}}}, "INVALID_BIRTHDAY");
    require(f.send("SetPlayerBirthdayReq", birthday) == birthday);
    f.error("SetPlayerBirthdayReq", birthday, "BIRTHDAY_ALREADY_SET");
    auto result = f.send("GetPlayerSocialDetailReq", {{"uid", f.uid}, {"param", 3}}, false);
    require(result.at("param") == 3 && result.at("detail_data").at("birthday") == birthday.at("birthday"));
    require(result.at("detail_data").at("signature") == "Hello");
    f.send("SetPlayerSignatureReq");
    auto self = f.send("GetOnlinePlayerInfoReq", {{"target_uid", f.uid}}, false).at("target_player_info");
    require(!self.contains("signature") && self.at("uid") == f.uid && self.at("nickname") == "小花");
}

void mail(Fixture& f) {
    const Json ids{{"mail_id_list", {1, 2}}};
    f.error("GetAllMailReq", {{"is_collected", true}}, "UNSUPPORTED_MAILBOX");
    f.admin("mail.send", {{"title", "A"}, {"content", "Hello"}, {"items", {{"7", 2}}}});
    f.admin("mail.send", {{"title", "B"}, {"content", "World"}, {"items", {{"7", 3}}}});
    auto inbox = f.send("GetAllMailNotify", Json::object(), false);
    require(inbox.at("page_index") == 1 && inbox.at("total_page_count") == 1 && inbox.at("mail_list").size() == 2);
    auto entries = f.send("GetAllMailReq", Json::object(), false).at("mail_list");
    require(entries == inbox.at("mail_list") && entries.at(0).at("mail_text_content").at("title") == "A");
    require(entries.at(1).at("item_list").at(0).at("equip_param").at("item_num") == 3);
    const Json star{{"mail_id_list", {1, 2}}, {"is_star", true}};
    const auto starred = f.send("ChangeMailStarNotify", star);
    require(starred.at("mail_list").at(0).at("importance") == 1 && !starred.at("mail_list").at(0).contains("is_read"));
    require(!f.send("ChangeMailStarNotify", ids).at("mail_list")[0].contains("importance"));
    f.error("ReadMailNotify", {{"mail_id_list", {1, 1}}}, "DUPLICATE_ID");
    f.error("ReadMailNotify", Json::object(), "INVALID_BATCH");
    f.error("ReadMailNotify", {{"mail_id_list", std::vector<int>(33, 1)}}, "INVALID_BATCH");
    f.error("DelMailReq", ids, "MAIL_UNCLAIMED");
    require(f.send("ReadMailNotify", ids).at("mail_list").at(1).at("is_read") == true);
    f.error("GetMailItemReq", {{"mail_id_list", {1, 9}}}, "MAIL_NOT_FOUND");
    auto items = f.send("GetMailItemReq", ids);
    require(items.at("item_list").size() == 2 && items.at("mail_id_list") == ids.at("mail_id_list"));
    require(f.players.get(f.uid).state.at("inventory").at("7") == 5);
    f.error("GetMailItemReq", ids, "MAIL_ALREADY_CLAIMED");
    require(f.send("DelMailReq", ids) == ids && f.players.get(f.uid).state.at("mail").empty());
}

void economy(Fixture& f) {
    auto daily = f.send("DailyAttendanceTakeRewardReq");
    require(daily.at("item_list").at(0).at("count") == 30);
    f.error("DailyAttendanceTakeRewardReq", Json::object(), "DAILY_ALREADY_CLAIMED");

    const Json shop{{"shop_type", 1}};
    auto listing = f.send("GetShopReq", shop, false).at("shop");
    require(listing.at("goods_list").size() == 2);
    auto shops = f.send("_GetShopBatchReq", {{"shop_type_list", Json::array({1})}}, false);
    require(shops.at("_shop_list").at(0) == listing);
    f.error("GetShopReq", {{"shop_type", 2}}, "UNKNOWN_SHOP");
    const auto buy = Json::parse(R"({"shop_type":1,"buy_count":2,
                                    "goods":{"goods_id":1,"goods_item":{"item_id":99,"count":999}}})");
    const auto good = f.send("BuyGoodsReq", buy).at("goods_list").at(0);
    require(good.at("goods_item").at("item_id") == 11 && good.at("bought_num") == 2);
    auto bag = f.players.get(f.uid).state.at("inventory");
    require(bag.at("10") == 26 && bag.at("11") == 6 && !bag.contains("99"));
    f.error("BuyGoodsReq", {{"shop_type", 1}, {"buy_count", 1}, {"goods", {{"goods_id", 3}}}}, "UNSUPPORTED_BUNDLE");

    Json purchases{{"shop_type", 1}, {"buy_goods_list", {buy, {{"buy_count", 50}, {"goods", {{"goods_id", 2}}}}}}};
    f.error("BatchBuyGoodsReq", purchases, "INSUFFICIENT_ITEMS");
    purchases.at("buy_goods_list").at(1)["buy_count"] = 1;
    auto receipt = f.send("BatchBuyGoodsReq", purchases);
    require(receipt.at("goods_list").at(0).at("bought_num") == 4);
    require(receipt.at("buy_goods_list").at(1).at("buy_count") == 1);
    f.error("BuyGoodsReq", buy, "LIMIT_REACHED");
    auto crafted = f.send("CombineReq", {{"combine_id", 8}, {"combine_count", 2}});
    require(crafted.at("result_item_list").at(0).at("count") == 3);
    require(crafted.at("cost_item_list").at(0).at("count") == 4);
    require(f.players.get(f.uid).state.at("inventory").at("12") == 7);
    auto discard = Json::parse(R"({"material_list":[{"guid":"12","count":7}]})");
    require(f.send("DestroyMaterialReq", discard).empty());
    require(!f.players.get(f.uid).state.at("inventory").contains("12"));
    f.error("DestroyMaterialReq", discard, "INSUFFICIENT_ITEMS");
}

void world(Fixture& f) {
    const Json point{{"scene_id", 5}, {"point_id", 4}};
    f.error("SceneTransToPointReq", point, "WAYPOINT_LOCKED");
    f.admin("waypoint.unlock", {{"sceneId", 5}, {"pointId", 4}});
    f.error("GetScenePointReq", {{"scene_id", 5}, {"belong_uid", 43}}, "UID_MISMATCH");
    auto points = f.send("GetScenePointReq", {{"scene_id", 5}}, false);
    require(points.at("belong_uid") == f.uid && points.at("locked_point_list") == Json::array({8}));
    require(points.at("unlocked_point_list") == Json::array({4}));
    require(f.send("SceneTransToPointReq", point) == point);
    require(f.players.get(f.uid).state.at("world").at("location").at("position") == Json::array({1, -2, 3}));
    require(f.send("_QuestQuickLaunchReq", {{"quest_id", 1}}).at("quest_id") == 1);
    require(f.players.get(f.uid).state.at("world").at("quests").contains("1"));

    const Json claims{{"id_list", {2, 3}}};
    f.admin("achievement.progress", {{"achievementId", 2}, {"progress", 1}});
    f.error("TakeAchievementRewardReq", claims, "REWARD_NOT_READY");
    f.admin("achievement.progress", {{"achievementId", 3}, {"progress", 1}});
    auto earned = f.send("TakeAchievementRewardReq", claims);
    require(earned.at("item_list").at(0).at("count") == 4 && earned.at("item_list").at(1).at("item_id") == 21);
    f.error("TakeAchievementRewardReq", claims, "REWARD_ALREADY_CLAIMED");
    f.admin("avatar.grant", {{"avatarId", 7}});
    f.admin("avatar.grant", {{"avatarId", 8}});
    const Json team{{"team_id", 2}, {"avatar_team_guid_list", {"7", "8"}}};
    require(f.send("SetUpAvatarTeamReq", team).at("cur_avatar_guid") == "7");
    require(f.send("ChangeTeamNameReq", {{"team_id", 2}, {"team_name", "B"}}).at("team_name") == "B");
    require(f.send("ChooseCurAvatarTeamReq", {{"team_id", 2}}).at("cur_team_id") == 2);
    require(f.send("ChangeAvatarReq", {{"guid", "8"}}).at("cur_guid") == "8");
    f.error("ChangeAvatarReq", {{"guid", "4294967303"}}, "INVALID_ID");
    f.error("ChangeAvatarReq", {{"guid", "7"}, {"skill_id", 1}}, "UNSUPPORTED_AVATAR_ACTION");
}

void teams_and_expeditions(Fixture& f) {
    require(f.send("AddBackupAvatarTeamReq").empty());
    f.error("ChooseCurAvatarTeamReq", {{"team_id", 5}}, "EMPTY_TEAM");
    const Json move{{"source_team_id", 2}, {"target_team_id", 1}};
    require(f.send("MoveTeamReq", move) == move);
    require(f.players.get(f.uid).state.at("world").at("activeTeamId") == 1);
    Json remove{{"backup_avatar_team_id", 5}};
    require(f.send("DelBackupAvatarTeamReq", remove) == remove);
    f.error("DelBackupAvatarTeamReq", remove, "UNKNOWN_TEAM");

    auto overview = f.send("AvatarExpeditionAllDataReq", Json::object(), false);
    require(overview.at("expedition_count_limit") == 2);
    require(overview.at("open_expedition_list") == Json::array({1}));
    const Json member{{"avatar_guid", "7"}, {"exp_id", 1}, {"hour_time", 1}};
    const Json start{{"_basic_info_list", Json::array({member})}};
    f.error("AvatarExpeditionStartReq", {{"_basic_info_list", Json::array({member,member})}}, "AVATAR_ON_EXPEDITION");
    auto started = f.send("AvatarExpeditionStartReq", start);
    require(started.at("_expedition_basic_info_list").at(0) == member);
    require(started.at("expedition_info_map").at("7").at("state") == "AvatarExpeditionState_AVATAR_EXPEDITION_DOING");
    f.error("AvatarExpeditionGetRewardReq", {{"avatar_guid", "7"}}, "EXPEDITION_NOT_READY");
    require(f.send("AvatarExpeditionCallBackReq", {{"avatar_guid", {"7"}}}).empty());
    f.send("AvatarExpeditionStartReq", start);
    f.db.update_player(f.uid, [](Json& state) {
        auto& job = state.at("expeditions").at("7");
        job["startedAt"] = 1;
        job["finishAt"] = 3601;
    });
    auto complete = f.send("AvatarExpeditionAllDataReq", Json::object(), false);
    require(complete.at("expedition_info_map").at("7").at("state") ==
            "AvatarExpeditionState_AVATAR_EXPEDITION_FINISH_WAIT_REWARD");
    const Json claim{{"_is_claim_all", true}};
    const auto reward = f.send("AvatarExpeditionGetRewardReq", claim).at("_expedition_reward_list").at(0);
    require(reward.at("basic_info") == member);
    require(reward.at("item_list").at(0) == Json({{"item_id", 101}, {"count", 2}}));
    f.error("AvatarExpeditionGetRewardReq", claim, "NO_FINISHED_EXPEDITIONS");
}

void appearance(Fixture& f) {
    const Json cloak{{"avatar_guid_list", {"7", "8"}}, {"flycloak_id", 43}};
    f.error("AvatarWearFlycloakReq", cloak, "APPEARANCE_LOCKED");
    for (const char* type : {"flyCloak", "costume", "traceEffect", "weaponSkin"})
        f.admin("profile.unlock", {{"type", type}, {"id", 43}});
    f.error("AvatarWearFlycloakReq", {{"avatar_guid_list", {"7", "6555"}}, {"flycloak_id", 43}}, "AVATAR_NOT_OWNED");
    f.error("AvatarWearFlycloakReq", {{"avatar_guid_list", {"8", "8"}}, {"flycloak_id", 43}}, "DUPLICATE_AVATAR");
    require(f.send("AvatarWearFlycloakReq", cloak) == cloak);
    Json costume{{"avatar_guid", "7"}, {"costume_id", 43}};
    require(f.send("AvatarChangeCostumeReq", costume) == costume);
    Json trace{{"avatar_guid", "7"}, {"_trace_effect_id", 43}};
    require(f.send("_AvatarChangeTraceEffectReq", trace) == trace);
    Json skin{{"avatar_guid_list", {"7", "8"}}, {"weapon_skin_id", 43}};
    require(f.send("_AvatarChangeWeaponSkinReq", skin) == skin);
    auto avatars = f.players.get(f.uid).state.at("world").at("avatars");
    require(avatars.at("7").at("appearance").size() == 4 && avatars.at("8").at("appearance").size() == 2);
    f.send("AvatarChangeCostumeReq", {{"avatar_guid", "7"}});
    require(!f.players.get(f.uid).state.at("world").at("avatars").at("7").at("appearance").contains("costume"));
}

void packet_projection_rollback(Fixture& f) {
    f.admin("mail.send", {{"title", "Future"}, {"content", "test"}});
    const auto before = f.db.update_player(f.uid, [](Json& state) {
        // This epoch fits native storage but cannot be carried by a uint32 field.
        state.at("mail").back()["expiresAt"] = 5000000000LL;
    });
    const auto packet = f.frame("ReadMailNotify", {{"mail_id_list", {before.state.at("mail").back().at("id")}}});
    rejects<std::invalid_argument>([&] { f.dispatcher.dispatch(f.uid, packet, before.version); });
    auto after = f.players.get(f.uid);
    require(after.version == before.version && after.state == before.state);
}

void map_pins(Fixture& f) {
    const Json get{{"op", "Operation_GET"}};
    const auto initial = f.players.get(f.uid);
    require(f.send("MarkMapReq", get, false).empty());
    auto mark = Json::parse(R"({"scene_id":5,"_map_layer_id":2,"name":"营地","pos":{"x":3.75,"z":-8.5},"point_type":"MapMarkPointType_MINE"})");
    const Json add{{"mark", mark}};
    require(f.send("MarkMapReq", add).at("mark_list").at(0) == mark);
    f.error("MarkMapReq", add, "MARK_EXISTS");
    auto updated = mark;
    updated["pos"]["x"] = 6;
    require(f.send("MarkMapReq", {{"op", "Operation_MOD"}, {"old", mark}, {"mark", updated}}).at("mark_list").at(0) == updated);
    require(f.send("MarkMapReq", get, false).at("mark_list").at(0) == updated);
    f.error("MarkMapReq", {{"op", "Operation_DEL"}, {"mark", mark}}, "MARK_NOT_FOUND");
    require(f.send("MarkMapReq", {{"op", "Operation_DEL"}, {"mark", updated}}).empty());
    require(f.players.get(f.uid).state.at("world") == initial.state.at("world"));
}

void preferences(Fixture& f) {
    f.error("SetNameCardReq", {{"name_card_id", 51}}, "NAME_CARD_LOCKED");
    f.error("SetPlayerHeadImageReq", {{"profile_picture_id", 52}}, "PICTURE_LOCKED");
    f.error("SetPlayerProfileFrameReq", {{"profile_frame_id", 53}}, "FRAME_LOCKED");
    f.admin("profile.unlock", {{"type", "nameCard"}, {"id", 51}});
    f.admin("profile.unlock", {{"type", "picture"}, {"id", 52}});
    f.admin("profile.unlock", {{"type", "frame"}, {"id", 53}});
    require(f.send("GetAllUnlockNameCardReq", Json::object(), false).at("name_card_list") == Json::array({51}));
    require(f.send("GetProfilePictureDataReq", Json::object(), false) ==
        Json::parse(R"({"special_profile_picture_list":[52],"unlocked_profile_frame_list":[53]})"));
    require(f.send("SetNameCardReq", {{"name_card_id", 51}}).at("name_card_id") == 51);
    require(f.send("SetPlayerHeadImageReq", {{"profile_picture_id", 52}}).at("profile_picture").at("_profile_picture_id") == 52);
    require(f.send("SetPlayerProfileFrameReq", {{"profile_frame_id", 53}}).at("profile_picture").at("_profile_frame_id") == 53);
    f.send("SetPlayerProfileFrameReq");
    const auto picture = f.send("SetPlayerHeadImageReq", {{"profile_picture_id", 7}}).at("profile_picture");
    require(picture == Json({{"avatar_id", 7}}));
    const Json display{{"show_avatar_id_list", {8, 7}}, {"is_show_avatar", true}};
    require(f.send("UpdatePlayerShowAvatarListReq", display) == display);
    f.error("UpdatePlayerShowAvatarListReq", {{"show_avatar_id_list", {7, 7}}}, "DUPLICATE_ID");
    f.error("UpdatePlayerShowAvatarListReq", {{"show_avatar_id_list", {99}}}, "AVATAR_NOT_OWNED");
    const Json cards{{"show_name_card_id_list", {51}}};
    require(f.send("UpdatePlayerShowNameCardListReq", cards) == cards);
    f.error("UpdatePlayerShowNameCardListReq", {{"show_name_card_id_list", {52}}}, "NAME_CARD_LOCKED");
    auto detail = f.send("GetPlayerSocialDetailReq", Json::object(), false).at("detail_data");
    require(detail.at("show_avatar_info_list").at(0).at("avatar_id") == 8);
    require(detail.at("show_name_card_id_list") == Json::array({51}));
    const auto emoji = Json::parse(R"({"chat_emoji_collection_data":{"emoji_id_list":[33,22],"_emoji_set_id_list":[101]}})");
    f.send("SetChatEmojiCollectionReq", emoji);
    require(f.send("GetChatEmojiCollectionReq", Json::object(), false) == emoji);
    f.error("SetChatEmojiCollectionReq", {{"chat_emoji_collection_data", {{"emoji_id_list", {2,2}}}}}, "DUPLICATE_ID");
}

void crafting(Fixture& f) {
    f.admin("inventory.give", {{"items", {{"101", 100}, {"102", 10}, {"103", 4}}}});
    f.error("ForgeStartReq", {{"forge_id", 1}, {"forge_count", 1}, {"avatar_id", 789}}, "AVATAR_NOT_OWNED");
    require(f.send("ForgeStartReq", {{"forge_id", 1}, {"forge_count", 2}, {"avatar_id", 7}}).empty());
    auto queue = f.send("ForgeGetQueueDataReq", Json::object(), false);
    const auto& first = queue.at("forge_queue_map").at("1");
    require(first.at("avatar_id") == 7 && first.at("unfinish_count") == 2 && first.at("forge_id") == 1);
    f.error("ForgeQueueManipulateReq", {{"forge_queue_id", 1}}, "FORGE_NOT_READY");
    f.error("ForgeQueueManipulateReq", {{"forge_queue_id", 1}, {"manipulate_type", 2}}, "INVALID_FORGE_OPERATION");
    auto cancelled = f.send("ForgeQueueManipulateReq", {{"forge_queue_id", 1}, {"manipulate_type", 1}});
    require(cancelled.at("return_item_list").at(0).at("count") == 4);
    auto advance = [&] {
        f.db.update_player(f.uid, [](Json& state) {
            auto& job = state.at("production").at("jobs").at(0);
            job["startedAt"] = job.at("startedAt").get<std::int64_t>() - 650;
            job["pointDay"] = 0;
        });
    };
    f.send("ForgeStartReq", {{"forge_id", 1}, {"forge_count", 2}});
    advance();
    auto partial = f.send("ForgeQueueManipulateReq", {{"forge_queue_id", 2}});
    require(partial.at("output_item_list").at(0).at("count") == 1);
    f.error("_TakeAllForgeOutputReq", Json::object(), "FORGE_NOT_READY");
    advance();
    auto rest = f.send("_TakeAllForgeOutputReq");
    require(rest.at("output_item_list") == partial.at("output_item_list"));
    require(f.players.get(f.uid).state.at("production").at("jobs").empty());
}

void progression(Fixture& f) {
    f.admin("player.exp", {{"id", 1}});
    require(f.send("TakePlayerLevelRewardReq", {{"level", 2}}).at("reward_id") == 12);
    f.error("TakePlayerLevelRewardReq", {{"level", 2}}, "REWARD_ALREADY_CLAIMED");
    const Json upgrade = {{"avatar_guid", "7"}, {"item_param_list", {{{"item_id", 101}, {"count", 3}}}}};
    auto response = f.send("AvatarUpgradeReq", upgrade);
    require(response.at("old_level") == 1 && response.at("cur_level") == 3);
    require(f.send("AvatarPromoteReq", {{"guid", "7"}}).at("guid") == "7");
    f.error("AvatarUpgradeReq", {{"avatar_guid", "9"}}, "AVATAR_NOT_OWNED");
    f.error("AvatarPromoteReq", {{"guid", "4294967303"}}, "INVALID_ID");
}

void processing(Fixture& f) {
    const auto info = f.send("GetCompoundDataReq", Json::object(), false);
    require(info.at("unlock_compound_list") == Json::array({31, 32, 33}));
    f.admin("inventory.give", {{"items", {{"201", 10}}}});
    const auto start = f.send("PlayerCompoundMaterialReq", {{"compound_id", 31}, {"count", 2}});
    require(start.at("compound_que_data").at("wait_count") == 2);
    const Json take{{"compound_group_id", 1}};
    f.error("TakeCompoundOutputReq", take, "COMPOUND_NOT_READY");
    f.error("TakeCompoundOutputReq", Json::object(), "INVALID_COMPOUND_TARGET");
    f.error("TakeCompoundOutputReq", {{"compound_id", 31}, {"_is_claim_all", true}}, "INVALID_COMPOUND_TARGET");
    f.db.update_player(f.uid, [](Json& state) {
        auto& order = state.at("compounds").at("31");
        order["startedAt"] = 1;
        order["updatedAt"] = 1;
    });
    const auto ready = f.send("GetCompoundDataReq", Json::object(), false);
    require(ready.at("compound_que_data_list").at(0).at("output_count") == 2);
    const auto response = f.send("TakeCompoundOutputReq", take);
    const auto& item = response.at("item_list").at(0);
    require(item.at("item_id") == 202 && item.at("count") == 2);
    f.error("TakeCompoundOutputReq", {{"_is_claim_all", true}}, "COMPOUND_NOT_READY");
}

void use_item(Fixture& f) {
    f.admin("inventory.give", {{"items", {{"601", 2}}}});
    Json use{{"guid", "601"}, {"count", 2}};
    f.error("UseItemReq", use, "ITEM_OPTION_REQUIRED");
    use["_option_idx_list"] = {1, 2};
    f.error("UseItemReq", use, "INVALID_ITEM_OPTION");
    use["_option_idx_list"] = {2};
    use["option_idx"] = 1;
    f.error("UseItemReq", use, "INVALID_ITEM_OPTION");
    use.erase("option_idx");
    use["target_guid"] = "7";
    f.error("UseItemReq", use, "UNSUPPORTED_TARGET");
    use.erase("target_guid");
    const auto result = f.send("UseItemReq", use);
    require(result.at("item_id") == 601 && result.at("option_idx") == 2);
    const auto after = f.players.get(f.uid).state.at("inventory");
    require(after.at("603") == 4 && !after.contains("601"));
    f.error("UseItemReq", use, "INSUFFICIENT_ITEMS");
}

void training(Fixture& f) {
    const Json skill{{"avatar_guid", "7"}, {"avatar_skill_id", 701}, {"old_level", 1}};
    f.error("AvatarSkillUpgradeReq", skill, "INSUFFICIENT_ITEMS");
    f.admin("inventory.give", {{"items", {{"501", 5}, {"502", 1}, {"503", 3}}}});
    const auto first = f.send("AvatarSkillUpgradeReq", skill);
    require(first.at("cur_level") == 2 && first.at("old_level") == 1);
    f.error("AvatarSkillUpgradeReq", skill, "SKILL_LEVEL_CHANGED");
    const Json talent{{"avatar_guid", "7"}, {"talent_id", 7101}};
    f.error("UnlockAvatarTalentReq", {{"avatar_guid", "7"}, {"talent_id", 7102}}, "TALENT_OUT_OF_ORDER");
    require(f.send("UnlockAvatarTalentReq", talent) == talent);
    f.error("UnlockAvatarTalentReq", talent, "TALENT_ALREADY_UNLOCKED");
    const Json claim{{"avatar_guid", "7"}, {"fetter_level", 2}};
    f.error("AvatarFetterLevelRewardReq", claim, "FRIENDSHIP_LEVEL_REQUIRED");
    f.admin("avatar.friendship", {{"avatarId", 7}, {"exp", 10}});
    const auto result = f.send("AvatarFetterLevelRewardReq", claim);
    require(result.at("reward_id") == 7202 && result.at("_reward_id_list") == Json::array({7202}));
    f.error("AvatarFetterLevelRewardReq", claim, "REWARD_ALREADY_CLAIMED");
}

void equipment(Fixture& f) {
    f.admin("equipment.grant", {{"itemId", 501}});
    f.admin("equipment.grant", {{"itemId", 502}});
    const Json wear = {{"equip_guid", "1"}, {"avatar_guid", "7"}};
    require(f.send("WearEquipReq", wear) == wear);
    require(f.send("SetEquipLockStateReq", {{"target_equip_guid", "1"}, {"is_locked", true}}).at("is_locked"));
    f.error("SetEquipLockStateBatchReq", {{"equip_guid_list", {"1", "1"}}}, "DUPLICATE_ID");
    f.error("SetEquipLockStateBatchReq", {{"equip_guid_list", {"1", "3"}}}, "EQUIPMENT_NOT_FOUND");
    require(f.send("SetEquipLockStateBatchReq", {{"equip_guid_list", {"1", "2"}}}).empty());
    Json upgrade = {{"target_weapon_guid", "1"}, {"item_param_list", {{{"item_id", 101}, {"count", 1}}}}};
    f.error("WeaponUpgradeReq", upgrade, "EQUIPMENT_COST_MISMATCH");
    upgrade["item_param_list"][0]["count"] = 2;
    const auto enhanced = f.send("WeaponUpgradeReq", upgrade);
    require(enhanced.at("old_level") == 1 && enhanced.at("cur_level") == 2);
    const Json takeoff = {{"slot", 1}, {"avatar_guid", "7"}};
    require(f.send("TakeoffEquipReq", takeoff) == takeoff);
    f.error("TakeoffEquipReq", takeoff, "EQUIPMENT_NOT_FOUND");
}

void loadout(Fixture& f) {
    f.admin("equipment.grant", {{"itemId", 503}});
    f.admin("equipment.equip", {{"avatarId", 7}, {"id", 2}});
    f.admin("equipment.equip", {{"avatarId", 8}, {"id", 1}});
    const Json args{{"avatar_guid", "7"}, {"equip_guid_list", {"3", "1"}}};
    Json bad = args;
    bad["equip_guid_list"] = {"1", "2"};
    f.error("SetEquipBatchReq", bad, "DUPLICATE_EQUIPMENT_SLOT");
    f.error("SetEquipAvatarPreviewReq", bad, "DUPLICATE_EQUIPMENT_SLOT");
    const auto before = f.players.get(f.uid);
    auto query = args;
    query["index"] = 2;
    const auto result = f.send("SetEquipAvatarPreviewReq", query, false);
    require(result.at("index") == 2);
    require(result.at("_preview_avatar_info").at("equip_guid_list") == Json::array({"2"}));
    const auto& view = result.at("avatar_info");
    require(view.at("equip_guid_list") == Json::array({"1", "3"}) && view.at("guid") == "7");
    require(view.at("skill_level_map").at("701") == 2 && view.at("talent_id_list") == Json::array({7101}));
    require(view.at("wearing_flycloak_id") == 43 && view.at("_weapon_skin_id") == 43);
    require(f.players.get(f.uid).state == before.state);
    auto wear = args;
    wear["equip_type"] = "EquipBatchType_CUSTOM";
    require(f.send("SetEquipBatchReq", wear).empty());
    const auto items = f.players.get(f.uid).state.at("equipment").at("items");
    require(items.at("1").at("avatarId") == 7 && items.at("2").at("avatarId") == 8 && items.at("3").at("avatarId") == 7);
}

void concurrent_purchase(Fixture& f) {
    const auto before = f.players.get(f.uid);
    const auto request = f.frame("BuyGoodsReq", {{"shop_type", 1}, {"goods", {{"goods_id", 2}}}, {"buy_count", 1}});
    auto buy = [&] {
        try {
            f.dispatcher.dispatch(f.uid, request, before.version);
            return 1;
        } catch (const storage::Conflict&) {
            return 0;
        }
    };
    auto other = std::async(std::launch::async, buy);
    require(buy() + other.get() == 1);
    const auto after = f.players.get(f.uid);
    require(after.version == before.version + 1);
    require(after.state.at("inventory").at("12") == 1);
}

void frozen_rewards(Fixture& f) {
    const auto uid = f.db.create_account("another", "test password").uid;
    const auto earned = f.players.administer(uid, "achievement.progress", {{"achievementId", 2}, {"progress", 1}});
    auto updated = rules();
    updated.at("world").at("achievements").at("2")["rewards"] = {{"22", 7}};
    domain::Players players(f.db, updated);
    protocol::Dispatcher dispatcher(f.registry, players);
    auto request = f.frame("TakeAchievementRewardReq", {{"id_list", Json::array({2})}});
    rejects<storage::Conflict>([&] { dispatcher.dispatch(uid, request, earned.version - 1); });
    const auto reply = dispatcher.dispatch(uid, request, earned.version);
    auto items = f.registry.decode("TakeAchievementRewardRsp", reply.frame.body).at("item_list");
    require(items.size() == 1 && items.at(0).at("item_id") == 20 && items.at(0).at("count") == 4);
    require(players.get(uid).state.at("inventory") == Json({{"20", 4}}));
    require(!players.get(f.uid).state.at("inventory").contains("22"));
}
} // namespace

int main() {
    Fixture fixture;
    framing(fixture);
    profile(fixture);
    mail(fixture);
    economy(fixture);
    world(fixture);
    teams_and_expeditions(fixture);
    concurrent_purchase(fixture);
    frozen_rewards(fixture);
    map_pins(fixture);
    preferences(fixture);
    packet_projection_rollback(fixture);
    crafting(fixture);
    progression(fixture);
    equipment(fixture);
    appearance(fixture);
    training(fixture);
    use_item(fixture);
    processing(fixture);
    loadout(fixture);
    // The complete roundtrips for these routes live in the areas test.
    for (auto request : protocol::handlers::entry_requests) require(fixture.tested.emplace(request).second);
    for (auto request : protocol::handlers::area_requests) require(fixture.tested.emplace(request).second);
    for (auto request : protocol::handlers::navigation_requests) require(fixture.tested.emplace(request).second);
    for (auto request : protocol::handlers::season_requests) require(fixture.tested.emplace(request).second);
    for (auto request : protocol::handlers::housing_requests) require(fixture.tested.emplace(request).second);
    for (auto request : protocol::handlers::gear_requests) require(fixture.tested.emplace(request).second);
    for (auto request : protocol::handlers::tower_requests) require(fixture.tested.emplace(request).second);
    for (auto request : protocol::handlers::investigation_requests) require(fixture.tested.emplace(request).second);
    for (auto request : protocol::handlers::onboarding_requests) require(fixture.tested.emplace(request).second);
    for (auto request : protocol::handlers::supplies_requests) require(fixture.tested.emplace(request).second);
    for (auto request : protocol::handlers::story_requests) require(fixture.tested.emplace(request).second);
    for (auto request : protocol::handlers::challenge_requests) require(fixture.tested.emplace(request).second);
    for (auto request : protocol::handlers::field_requests) require(fixture.tested.emplace(request).second);
    for (auto request : protocol::handlers::civic_requests) require(fixture.tested.emplace(request).second);
    for (auto request : protocol::handlers::scenario_requests) require(fixture.tested.emplace(request).second);
    for (auto request : protocol::handlers::presets_requests) require(fixture.tested.emplace(request).second);
    for (auto request : protocol::handlers::growth_requests) require(fixture.tested.emplace(request).second);
    for (auto request : protocol::handlers::facilities_requests) require(fixture.tested.emplace(request).second);
    require(fixture.tested.emplace("UnionCmdNotify").second);
    for (auto request : protocol::handlers::residents_requests) require(fixture.tested.emplace(request).second);
    for (auto request : protocol::handlers::abilities_requests) require(fixture.tested.emplace(request).second);
    for (auto request : protocol::handlers::hazards_requests) require(fixture.tested.emplace(request).second);
    for (auto request : protocol::handlers::trials_requests) require(fixture.tested.emplace(request).second);
    for (auto request : protocol::handlers::objectives_requests) require(fixture.tested.emplace(request).second);
    for (auto request : protocol::handlers::perception_requests) require(fixture.tested.emplace(request).second);
    for (auto request : protocol::handlers::devices_requests) require(fixture.tested.emplace(request).second);
    for (auto request : protocol::handlers::bargains_requests) require(fixture.tested.emplace(request).second);
    for (auto request : protocol::handlers::journal_requests) require(fixture.tested.emplace(request).second);
    for (auto request : protocol::handlers::resonance_requests) require(fixture.tested.emplace(request).second);
    for (auto request : protocol::handlers::estates_requests) require(fixture.tested.emplace(request).second);
    for (auto request : protocol::handlers::reclamation_requests) require(fixture.tested.emplace(request).second);
    for (auto request : protocol::handlers::transit_requests) require(fixture.tested.emplace(request).second);
    for (auto request : protocol::handlers::exchange_requests) require(fixture.tested.emplace(request).second);
    for (auto request : protocol::handlers::draws_requests) require(fixture.tested.emplace(request).second);
    for (auto request : protocol::handlers::fireworks_requests) require(fixture.tested.emplace(request).second);
    for (auto request : protocol::handlers::sculpture_requests) require(fixture.tested.emplace(request).second);
    for (auto request : protocol::handlers::advisor_requests) require(fixture.tested.emplace(request).second);
    for (auto request : protocol::handlers::gallery_requests) require(fixture.tested.emplace(request).second);
    for (auto request : protocol::handlers::beacons_requests) require(fixture.tested.emplace(request).second);
    const auto routes = fixture.dispatcher.supported();
    require(routes.is_array() && routes.size() == fixture.tested.size());
    for (const auto& name : routes) require(fixture.tested.contains(name.get<std::string>()));
    std::cout << routes.size() << " packet handlers verified\n";
}
