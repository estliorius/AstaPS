#include <io/xiaohua/protocol/dispatcher.hpp>
#include <io/xiaohua/domain/economy.hpp>
#include "social.hpp"
#include "visits.hpp"
#include <io/xiaohua/protocol/connection.hpp>
#include "handlers.hpp"
#include "binary.hpp"
#include <io/xiaohua/domain/rule_data.hpp>
#include "areas.hpp"
#include "beacons.hpp"
#include "gallery.hpp"
#include "advisor.hpp"
#include "sculpture.hpp"
#include "fireworks.hpp"
#include "draws.hpp"
#include "exchange.hpp"
#include "transit.hpp"
#include "reclamation.hpp"
#include "estates.hpp"
#include "resonance.hpp"
#include "journal.hpp"
#include "bargains.hpp"
#include "devices.hpp"
#include "perception.hpp"
#include "objectives.hpp"
#include "trials.hpp"
#include "hazards.hpp"
#include "abilities.hpp"
#include "residents.hpp"
#include "facilities.hpp"
#include "growth.hpp"
#include "presets.hpp"
#include "civic.hpp"
#include "field.hpp"
#include "challenge.hpp"
#include "story.hpp"
#include "scenarios.hpp"
#include "supplies.hpp"
#include "onboarding.hpp"
#include "investigation.hpp"
#include "coop.hpp"
#include "tower.hpp"
#include "gear.hpp"
#include "housing.hpp"
#include "seasons.hpp"
#include "navigation.hpp"

#include <algorithm>
#include <chrono>
#include <set>
#include <utility>

namespace io::xiaohua::protocol {
namespace {
using namespace handlers;

Json ids_to_args(const Json& list, const char* key) {
    Json args = Json::array();
    std::set<std::int32_t> unique;
    for (const auto& entry : list) {
        const auto value = positive(entry);
        if (!unique.insert(value).second) throw Error("DUPLICATE_ID");
        args.push_back({{key, value}});
    }
    return args;
}

Json ping(Context& ctx) {
    return {{"client_time", ctx.in.value("client_time", 0U)}, {"seq", ctx.in.value("seq", 0U)}};
}

Json mail_data(const Json& mail) {
    Json attachments = Json::array();
    for (auto& item : item_list(mail.at("items"), 1, "item_num"))
        attachments.push_back({{"equip_param", std::move(item)}});
    return {{"mail_id", mail.at("id")},
            {"mail_text_content", {{"title", mail.at("title")}, {"content", mail.at("content")},
                                   {"sender", mail.at("sender")}}},
            {"item_list", std::move(attachments)}, {"send_time", mail.at("sentAt")},
            {"expire_time", mail.at("expiresAt")}, {"is_read", mail.at("read")},
            {"importance", mail.value("starred", false) ? 1 : 0},
            {"is_attachment_got", mail.at("claimed")}, {"collect_state", "MailCollectState_MAIL_NOT_COLLECTIBLE"}};
}

Json inbox(Context& ctx) {
    if (ctx.in.value("is_collected", false)) throw Error("UNSUPPORTED_MAILBOX");
    const auto& state = ctx.read();
    const auto now = milliseconds_now();
    Json out = Json::object();
    if (ctx.request == "GetAllMailNotify") {
        out = {{"page_index", 1}, {"total_page_count", 1},
               {"transaction", std::to_string(ctx.uid) + "-" + std::to_string(now) + "-" +
                               std::to_string(ctx.version.value())}};
    }
    for (const auto& mail : state.at("mail"))
        if (mail.at("expiresAt") > now / 1000) out["mail_list"].push_back(mail_data(mail));
    return out;
}

Json update_mail(Context& ctx) {
    const auto& ids = batch(ctx.in, "mail_id_list");
    auto args = ids_to_args(ids, "id");
    if (ctx.request == "DelMailReq") {
        ctx.change("mail.delete", args);
        return {{"mail_id_list", ids}};
    }
    const bool claim = ctx.request == "GetMailItemReq";
    const bool star = ctx.request == "ChangeMailStarNotify";
    if (star) for (auto& arg : args) arg["starred"] = ctx.in.value("is_star", false);
    const auto& state = ctx.change(star ? "mail.star" : claim ? "mail.claim" : "mail.read", args);
    Json out = Json::object();
    if (claim) out["mail_id_list"] = ids;
    const auto& mailbox = state.at("mail");
    for (const auto& key : ids) {
        const auto mail = std::find_if(mailbox.begin(), mailbox.end(),
            [&](const auto& entry) { return entry.at("id") == key; });
        if (mail == mailbox.end()) throw std::logic_error("missing committed mail");
        if (claim) {
            for (auto& item : item_list(mail->at("items"), 1, "item_num"))
                out["item_list"].push_back(std::move(item));
        } else {
            out["mail_list"].push_back(mail_data(*mail));
        }
    }
    return out;
}

Json use_item(Context& ctx) {
    if (ctx.in.contains("target_guid") || ctx.in.value("is_enter_mp_dungeon_team", false))
        throw Error("UNSUPPORTED_TARGET");
    const auto guid = ctx.in.value("guid", "");
    const auto item = identifier(guid);
    Json args{{"id", item}, {"count", id(ctx.in, "count")}};
    Json output{{"guid", guid}, {"item_id", item}};
    auto option = domain::number(ctx.in.value("option_idx", Json(0)));
    if (ctx.in.contains("_option_idx_list")) {
        const auto& list = ctx.in.at("_option_idx_list");
        if (list.size() != 1 || (option != 0 && list.at(0) != option)) throw Error("INVALID_ITEM_OPTION");
        option = positive(list.at(0));
        output["_option_idx_list"] = list;
    }
    if (option) {
        args["option"] = option;
        output["option_idx"] = option;
    }
    ctx.change("item.use", args);
    return output;
}

Json discard(Context& ctx) {
    Json items = Json::object();
    for (const auto& material : batch(ctx.in, "material_list")) {
        const auto& guid = material.at("guid").get_ref<const std::string&>();
        identifier(guid);
        if (items.contains(guid)) throw Error("DUPLICATE_ID");
        items[guid] = id(material, "count");
    }
    ctx.change("inventory.discard", {{"items", items}});
    // DestroyMaterialRsp lists refunds only. Plain stack deletion has none.
    return Json::object();
}

Json daily(Context& ctx) {
    const auto& catalog = ctx.players.catalog();
    ctx.change("daily.claim", Json::object());
    return {{"item_list", item_list(catalog.at("economy").at("daily"))}};
}

Json combine(Context& ctx) {
    const auto recipe = id(ctx.in, "combine_id");
    const auto count = domain::number(ctx.in.value("combine_count", Json(0)), 1, 10000);
    const auto& catalog = ctx.players.catalog();
    const auto& recipes = catalog.at("economy").at("recipes");
    const auto key = std::to_string(recipe);
    if (!recipes.contains(key)) throw Error("UNKNOWN_OFFER");
    const auto& offer = recipes.at(key);
    Json out{{"combine_id", recipe}, {"combine_count", count},
             {"result_item_list", item_list(offer.at("items"))},
             {"cost_item_list", item_list(offer.at("cost"), count)}};
    if (ctx.in.contains("avatar_guid")) {
        const auto& guid = ctx.in.at("avatar_guid").get_ref<const std::string&>();
        identifier(guid);
        const auto& state = ctx.read();
        if (!section(section(state, "world"), "avatars").contains(guid)) throw Error("AVATAR_NOT_OWNED");
        out["avatar_guid"] = guid;
    }
    ctx.change("craft", {{"id", recipe}, {"count", count}});
    return out;
}

// The native economy has one catalog. ShopGoods can represent a single
// product and multiple costs. Bundles remain available through the JSON API.
constexpr std::int32_t shop_type = 1;

const Json& product(const Json& offers, const std::string& key) {
    if (!offers.contains(key)) throw Error("UNKNOWN_OFFER");
    const auto& offer = offers.at(key);
    if (offer.at("items").size() != 1) throw Error("UNSUPPORTED_BUNDLE");
    return offer;
}

Json goods(const std::string& key, const Json& offer, const Json& history, std::int64_t now) {
    const auto& output = offer.at("items");
    Json result{{"goods_id", identifier(key)}, {"cost_item_list", item_list(offer.at("cost"))},
                {"goods_item", {{"item_id", identifier(output.begin().key())}, {"count", output.front()}}}};
    if (offer.contains("limit")) {
        result["buy_limit"] = offer.at("limit");
        const auto& purchase = section(history, key);
        const auto refresh = offer.value("refresh", "never");
        if (!purchase.empty() && purchase.at("period") == domain::economy::period(now, refresh))
            result["bought_num"] = purchase.at("count");
    }
    return result;
}

Json shop(Context& ctx) {
    const bool multiple = ctx.request == "_GetShopBatchReq";
    if (multiple ? section(ctx.in, "shop_type_list") != Json::array({shop_type})
                 : section(ctx.in, "shop_type") != shop_type)
        throw Error("UNKNOWN_SHOP");

    const auto& catalog = ctx.players.catalog();
    const auto& state = ctx.read();
    const auto now = ctx.now();
    Json listing{{"shop_type", shop_type}};
    std::size_t costs = 0;
    for (const auto& [key, offer] : catalog.at("economy").at("shop").items()) {
        if (offer.at("items").size() != 1) continue;
        // Even an ItemParam with one-byte IDs and counts takes six bytes.
        // Stop before constructing huge JSON trees for oversized catalogs.
        costs += offer.at("cost").size();
        if (costs > max_body_bytes / 6) throw Error("RESPONSE_TOO_LARGE");
        listing["goods_list"].push_back(goods(key, offer, section(state, "shop"), now));
    }
    if (multiple) return {{"_shop_list", Json::array({std::move(listing)})}};
    return {{"shop_type", shop_type}, {"shop", std::move(listing)}};
}

Json purchase(Context& ctx) {
    if (section(ctx.in, "shop_type") != shop_type) throw Error("UNKNOWN_SHOP");
    const bool multiple = ctx.request == "BatchBuyGoodsReq";
    const auto& catalog = ctx.players.catalog();
    const auto& offers = catalog.at("economy").at("shop");
    auto args = Json::array();
    std::set<std::int32_t> unique;
    auto add = [&](const Json& entry) {
        if (entry.contains("shop_type") && entry.at("shop_type") != shop_type) throw Error("UNKNOWN_SHOP");
        const auto item = id(entry.at("goods"), "goods_id");
        if (!unique.insert(item).second) throw Error("DUPLICATE_ID");
        product(offers, std::to_string(item));
        args.push_back({{"id", item}, {"count", id(entry, "buy_count")}});
    };
    if (multiple) {
        for (const auto& entry : batch(ctx.in, "buy_goods_list")) add(entry);
    } else {
        add(ctx.in);
    }

    const auto& state = ctx.change("shop.buy", args);
    const auto now = ctx.now();
    Json out{{"shop_type", shop_type}};
    for (const auto& buy : args) {
        const auto key = std::to_string(positive(buy.at("id")));
        auto entry = goods(key, offers.at(key), section(state, "shop"), now);
        if (multiple) {
            out["buy_goods_list"].push_back({{"goods", entry}, {"shop_type", shop_type},
                                             {"buy_count", buy.at("count")}});
        } else {
            out["buy_count"] = buy.at("count");
        }
        out["goods_list"].push_back(std::move(entry));
    }
    return out;
}

Json scene_points(Context& ctx) {
    ctx.self("belong_uid");
    const auto scene = id(ctx.in, "scene_id");
    const auto key = std::to_string(scene);
    const auto& catalog = ctx.players.catalog();
    const auto& scenes = section(catalog.at("world"), "scenes");
    if (!scenes.contains(key)) throw Error("UNKNOWN_SCENE");
    const auto& state = ctx.read();
    const auto& visited = section(section(state, "world"), "scenes");
    const auto& unlocked = section(section(visited, key), "points");
    Json out{{"belong_uid", ctx.uid}, {"scene_id", scene}, {"is_relogin", ctx.in.value("is_relogin", false)}};
    for (const auto& [point, definition] : scenes.at(key).at("points").items()) {
        if (definition.value("locked", false)) out["locked_point_list"].push_back(identifier(point));
        else if (unlocked.contains(point)) out["unlocked_point_list"].push_back(identifier(point));
    }
    return out;
}

Json teleport(Context& ctx) {
    const auto scene = id(ctx.in, "scene_id");
    const auto point = id(ctx.in, "point_id");
    ctx.change("waypoint.teleport", {{"sceneId", scene}, {"pointId", point}});
    return {{"scene_id", scene}, {"point_id", point}};
}

Json quest(Context& ctx) {
    if (ctx.in.value("_is_enter_focus_mode", false)) throw Error("UNSUPPORTED_FOCUS_MODE");
    const auto quest_id = id(ctx.in, "quest_id");
    ctx.change("quest.accept", {{"questId", quest_id}});
    return {{"quest_id", quest_id}};
}

Json achievement(Context& ctx) {
    const auto& ids = batch(ctx.in, "id_list");
    const auto args = ids_to_args(ids, "achievementId");
    // Claim consumes the frozen reward snapshots. Read them from exactly
    // the version checked again by execute_many, never from current rules.
    const auto before = ctx.read();
    if (ctx.version != ctx.expected) throw storage::Conflict("stale version");
    const auto& goals = section(section(before, "world"), "achievements");
    Json out{{"id_list", ids}};
    for (const auto& entry : ids) {
        const auto& goal = section(goals, std::to_string(positive(entry)));
        for (auto& item : item_list(section(goal, "pendingRewards")))
            out["item_list"].push_back(std::move(item));
    }
    ctx.change("achievement.claim", args);
    return out;
}

Json setup_team(Context& ctx) {
    const auto team = id(ctx.in, "team_id");
    const auto& guids = section(ctx.in, "avatar_team_guid_list");
    if (!guids.is_array() || guids.empty() || guids.size() > 4) throw Error("INVALID_TEAM_SIZE");
    Json members = Json::array();
    for (const auto& guid : guids) members.push_back(identifier(guid.get_ref<const std::string&>()));
    const auto& state = ctx.change("team.set", {{"teamId", team}, {"avatarIds", members}});
    return {{"team_id", team}, {"avatar_team_guid_list", guids},
            {"cur_avatar_guid", state.at("world").at("activeAvatarId")}};
}

Json rename_team(Context& ctx) {
    const auto team = id(ctx.in, "team_id");
    const auto name = ctx.in.value("team_name", "");
    ctx.change("team.rename", {{"teamId", team}, {"name", name}});
    return {{"team_id", team}, {"team_name", name}};
}

Json select_team(Context& ctx) {
    const auto& state = ctx.change("team.select", {{"teamId", id(ctx.in, "team_id")}});
    return {{"cur_team_id", state.at("world").at("activeTeamId")}};
}

Json move_team(Context& ctx) {
    const auto source = id(ctx.in, "source_team_id");
    const auto target = id(ctx.in, "target_team_id");
    ctx.change("team.move", {{"sourceId", source}, {"targetId", target}});
    return {{"source_team_id", source}, {"target_team_id", target}};
}

Json backup_team(Context& ctx) {
    if (ctx.request == "AddBackupAvatarTeamReq") {
        ctx.change("team.add", Json::object());
        return Json::object();
    }
    const auto team = id(ctx.in, "backup_avatar_team_id");
    ctx.change("team.remove", {{"teamId", team}});
    return {{"backup_avatar_team_id", team}};
}

Json switch_avatar(Context& ctx) {
    if (ctx.in.contains("move_pos") || ctx.in.contains("skill_id")) throw Error("UNSUPPORTED_AVATAR_ACTION");
    const auto member = identifier(ctx.in.value("guid", ""));
    if (section(ctx.read(), "field").contains("active")) {
        domain::rule_data::fields(ctx.in, {"guid"});
        const auto& updated = ctx.change("field.switch", {{"avatarId", member}});
        const auto& run = section(section(updated, "field"), "active");
        if (!run.empty()) return {{"cur_guid", run.at("member").at("avatarId")}};
        return {{"cur_guid", updated.at("world").at("activeAvatarId")}};
    }
    const auto& state = ctx.change("team.switch", {{"avatarId", member}});
    return {{"cur_guid", state.at("world").at("activeAvatarId")}};
}

struct Route {
    string_view request;
    string_view response;
    Json (*handler)(Context&);
    bool mutates;
    bool (*read_only)(const Json&) = nullptr;
};

Json active_gallery(Context& ctx) {
    // A trial and a field encounter are mutually exclusive. They share the
    // same query opcode, including when the query runs inside a bundle.
    if (section(ctx.read(), "field").contains("active")) return resonance_packet(ctx);
    return trials_packet(ctx);
}

Json bundle(Context& ctx);

constexpr Route routes[] = {
    {"UnionCmdNotify", "UnionCmdNotify", bundle, true},
    {"PingReq", "PingRsp", ping, false},
    {"GetPlayerSocialDetailReq", "GetPlayerSocialDetailRsp", profile, false},
    {"GetOnlinePlayerInfoReq", "GetOnlinePlayerInfoRsp", profile, false},
    {"SetPlayerNameReq", "SetPlayerNameRsp", edit_profile, true},
    {"SetPlayerSignatureReq", "SetPlayerSignatureRsp", edit_profile, true},
    {"SetPlayerBirthdayReq", "SetPlayerBirthdayRsp", edit_profile, true},
    {"GetAllUnlockNameCardReq", "GetAllUnlockNameCardRsp", cosmetics, false},
    {"GetProfilePictureDataReq", "GetProfilePictureDataRsp", cosmetics, false},
    {"SetNameCardReq", "SetNameCardRsp", select_cosmetic, true},
    {"AvatarWearFlycloakReq", "AvatarWearFlycloakRsp", appearance, true},
    {"AvatarChangeCostumeReq", "AvatarChangeCostumeRsp", appearance, true},
    {"_AvatarChangeWeaponSkinReq", "_AvatarChangeWeaponSkinRsp", appearance, true},
    {"_AvatarChangeTraceEffectReq", "_AvatarChangeTraceEffectRsp", appearance, true},
    {"SetPlayerHeadImageReq", "SetPlayerHeadImageRsp", select_cosmetic, true},
    {"SetPlayerProfileFrameReq", "SetPlayerProfileFrameRsp", select_cosmetic, true},
    {"UpdatePlayerShowAvatarListReq", "UpdatePlayerShowAvatarListRsp", showcase, true},
    {"UpdatePlayerShowNameCardListReq", "UpdatePlayerShowNameCardListRsp", showcase, true},
    {"GetChatEmojiCollectionReq", "GetChatEmojiCollectionRsp", get_emoji, false},
    {"SetChatEmojiCollectionReq", "SetChatEmojiCollectionRsp", set_emoji, true},
    {"ChangeMailStarNotify", "MailChangeNotify", update_mail, true},
    {"GetAllMailReq", "GetAllMailRsp", inbox, false},
    {"GetAllMailNotify", "GetAllMailResultNotify", inbox, false},
    {"ReadMailNotify", "MailChangeNotify", update_mail, true},
    {"GetMailItemReq", "GetMailItemRsp", update_mail, true},
    {"DelMailReq", "DelMailRsp", update_mail, true},
    {"DestroyMaterialReq", "DestroyMaterialRsp", discard, true},
    {"DailyAttendanceTakeRewardReq", "DailyAttendanceTakeRewardRsp", daily, true},
    {"CombineReq", "CombineRsp", combine, true},
    {"UseItemReq", "UseItemRsp", use_item, true},
    {"GetShopReq", "GetShopRsp", shop, false},
    {"_GetShopBatchReq", "_GetShopBatchRsp", shop, false},
    {"BuyGoodsReq", "BuyGoodsRsp", purchase, true},
    {"BatchBuyGoodsReq", "BatchBuyGoodsRsp", purchase, true},
    {"MarkMapReq", "MarkMapRsp", markers, true, read_markers},
    {"PathfindingEnterSceneReq", "PathfindingEnterSceneRsp", navigation_ready, false},
    {"ToTheMoonEnterSceneReq", "ToTheMoonEnterSceneRsp", navigation_ready, false},
    {"DungeonEntryInfoReq", "DungeonEntryInfoRsp", dungeon_entry, false},
    {"GetDailyDungeonEntryInfoReq", "GetDailyDungeonEntryInfoRsp", dungeon_entry, false},
    {"GetDungeonEntryExploreConditionReq", "GetDungeonEntryExploreConditionRsp", dungeon_entry, false},
    {"ChangeGameTimeReq", "ChangeGameTimeRsp", change_game_time, true},
    {"ClientSetGameTimeReq", "ClientSetGameTimeRsp", set_game_time, true},
    {"ClientLockGameTimeNotify", "PlayerGameTimeNotify", lock_game_time, true},
    {"QueryPathReq", "QueryPathRsp", query_path, false},
    {"ToTheMoonQueryPathReq", "ToTheMoonQueryPathRsp", query_path, false},
    {"GetActivityInfoReq", "GetActivityInfoRsp", season_packet, false},
    {"ActivityTakeWatcherRewardReq", "ActivityTakeWatcherRewardRsp", season_packet, true},
    {"SetBattlePassViewedReq", "SetBattlePassViewedRsp", season_packet, true},
    {"TakeBattlePassMissionPointReq", "TakeBattlePassMissionPointRsp", season_packet, true},
    {"TakeBattlePassRewardReq", "TakeBattlePassRewardRsp", season_packet, true},
    {"_BattlePassSetRewardPlanReq", "_BattlePassSetRewardPlanRsp", season_packet, true},
    {"_TakeDailyTaskScoreRewardReq", "_TakeDailyTaskScoreRewardRsp", season_packet, true},
    {"TryEnterHomeReq", "TryEnterHomeRsp", enter_home, true},
    {"HomeChangeEditModeReq", "HomeChangeEditModeRsp", home_edit, true},
    {"HomeEnterEditModeFinishReq", "HomeEnterEditModeFinishRsp", home_edit_ready, true},
    {"HomeUpdateArrangementInfoReq", "HomeUpdateArrangementInfoRsp", update_home_layout, true},
    {"FurnitureMakeReq", "FurnitureMakeRsp", furniture_list, false},
    {"FurnitureMakeStartReq", "FurnitureMakeStartRsp", furniture_start, true},
    {"FurnitureMakeCancelReq", "FurnitureMakeCancelRsp", furniture_cancel, true},
    {"TakeFurnitureMakeReq", "TakeFurnitureMakeRsp", furniture_take, true},
    {"HomeResourceTakeHomeCoinReq", "HomeResourceTakeHomeCoinRsp", collect_home_coin, true},
    {"GetHomeLevelUpRewardReq", "GetHomeLevelUpRewardRsp", home_level_reward, true},
    {"GetFurnitureCurModuleArrangeCountReq", "FurnitureCurModuleArrangeCountNotify", furniture_counts, false},
    {"HomeGetArrangementInfoReq", "HomeGetArrangementInfoRsp", home_layout, false},
    {"HomeGetBlueprintSlotInfoReq", "HomeGetBlueprintSlotInfoRsp", blueprint_list, false},
    {"HomePreviewBlueprintReq", "HomePreviewBlueprintRsp", blueprint_preview, false},
    {"HomeCreateBlueprintReq", "HomeCreateBlueprintRsp", blueprint_save, true},
    {"HomeDeleteBlueprintReq", "HomeDeleteBlueprintRsp", blueprint_delete, true},
    {"WeaponPromoteReq", "WeaponPromoteRsp", gear_promote, true},
    {"ReliquaryPromoteReq", "ReliquaryPromoteRsp", gear_promote, true},
    {"WeaponAwakenReq", "WeaponAwakenRsp", gear_refine, true},
    {"ReliquaryUpgradeReq", "ReliquaryUpgradeRsp", gear_upgrade, true},
    {"ReliquaryDecomposeReq", "ReliquaryDecomposeRsp", gear_salvage, true},
    {"_SetReliquaryStarStateReq", "_SetReliquaryStarStateRsp", gear_star, true},
    {"SaveAvatarReliquaryFilterReq", "SaveAvatarReliquaryFilterRsp", gear_save_filter, true},
    {"SaveReliquaryWearCustomDataReq", "SaveReliquaryWearCustomDataRsp", gear_save_filter, true},
    {"DeleteReliquaryWearCustomDataReq", "DeleteReliquaryWearCustomDataRsp", gear_delete_filter, true},
    {"CalcWeaponUpgradeReturnItemsReq", "CalcWeaponUpgradeReturnItemsRsp", gear_quote, false},
    {"GetAvatarReliquaryFilterReq", "GetAvatarReliquaryFilterRsp", gear_filters, false},
    {"GetReliquaryWearCustomDataReq", "GetReliquaryWearCustomDataRsp", gear_filters, false},
    {"SelectWorktopOptionReq", "SelectWorktopOptionRsp", select_worktop, true},
    {"_ExecuteGroupInterActionReq", "_ExecuteGroupInterActionRsp", group_interaction, true},
    {"EnterTransPointRegionNotify", "ScenePointUnlockNotify", enter_waypoint_region, true},
    {"QuestTransmitReq", "QuestTransmitRsp", quest_transmit, true},
    {"GetRegionSearchReq", "RegionSearchNotify", region_search, false},
    {"TowerAllDataReq", "TowerAllDataRsp", tower_packet, false},
    {"TowerTeamSelectReq", "TowerTeamSelectRsp", tower_packet, true},
    {"TowerEnterLevelReq", "TowerEnterLevelRsp", tower_packet, true},
    {"TowerBuffSelectReq", "TowerBuffSelectRsp", tower_packet, true},
    {"TowerSurrenderReq", "TowerSurrenderRsp", tower_packet, true},
    {"TowerGetFloorStarRewardReq", "TowerGetFloorStarRewardRsp", tower_packet, true},
    {"TakeInvestigationRewardReq", "TakeInvestigationRewardRsp", investigation_packet, true},
    {"TakeInvestigationTargetRewardReq", "TakeInvestigationTargetRewardRsp", investigation_packet, true},
    {"GetInvestigationMonsterReq", "GetInvestigationMonsterRsp", investigation_packet, false},
    {"QueryCodexMonsterBeKilledNumReq", "QueryCodexMonsterBeKilledNumRsp", investigation_packet, false},
    {"SetPlayerBornDataReq", "SetPlayerBornDataRsp", onboarding_packet, true},
    {"_UiSettingInputTypeNotify", "_UiSettingInputTypeNotify", onboarding_packet, true},
    {"PushTipsReadFinishReq", "PushTipsReadFinishRsp", onboarding_packet, true},
    {"PlayerCookArgsReq", "PlayerCookArgsRsp", supplies_packet, false},
    {"PlayerCookReq", "PlayerCookRsp", supplies_packet, true},
    {"GetWidgetSlotReq", "GetWidgetSlotRsp", supplies_packet, false},
    {"_GetWidgetQuickSlotListReq", "_GetWidgetQuickSlotListRsp", supplies_packet, false},
    {"_SetWidgetQuickSlotListReq", "_SetWidgetQuickSlotListRsp", supplies_packet, true},
    {"SetWidgetSlotReq", "SetWidgetSlotRsp", supplies_packet, true},
    {"SetUpLunchBoxWidgetReq", "SetUpLunchBoxWidgetRsp", supplies_packet, true},
    {"QuickUseWidgetReq", "QuickUseWidgetRsp", supplies_packet, true},
    {"WidgetDoBagReq", "WidgetDoBagRsp", supplies_packet, true},
    {"QuestCreateEntityReq", "QuestCreateEntityRsp", scenario_packet, true},
    {"QuestDestroyEntityReq", "QuestDestroyEntityRsp", scenario_packet, true},
    {"QuestDestroyNpcReq", "QuestDestroyNpcRsp", scenario_packet, true},
    {"ClientScriptEventNotify", "ClientScriptEventNotify", scenario_packet, true},
    {"ExecuteGadgetLuaReq", "ExecuteGadgetLuaRsp", scenario_packet, true},
    {"CutSceneFinishNotify", "CutSceneFinishNotify", scenario_packet, true},
    {"PersonalLineAllDataReq", "PersonalLineAllDataRsp", story_packet, false},
    {"UnlockPersonalLineReq", "UnlockPersonalLineRsp", story_packet, true},
    {"GetQuestLackingResourceReq", "GetQuestLackingResourceRsp", story_packet, false},
    {"_AnecdoteGetDataReq", "_AnecdoteGetDataRsp", story_packet, false},
    {"_AnecdoteFinishReq", "_AnecdoteFinishRsp", story_packet, true},
    {"QuestUpdateQuestVarReq", "QuestUpdateQuestVarRsp", story_packet, true},
    {"ItemGivingReq", "ItemGivingRsp", story_packet, true},
    {"LeyLineChallengeGetDataReq", "LeyLineChallengeGetDataRsp", challenge_packet, false},
    {"LeyLineChallengeGetAvatarListReq", "LeyLineChallengeGetAvatarListRsp", challenge_packet, false},
    {"LeyLineChallengeSetTeamReq", "LeyLineChallengeSetTeamRsp", challenge_packet, true},
    {"LeyLineChallengeEnterReq", "LeyLineChallengeEnterRsp", challenge_packet, true},
    {"LeyLineChallengeSetRoundTeamReq", "LeyLineChallengeSetRoundTeamRsp", challenge_packet, true},
    {"LeyLineChallengeStartReq", "LeyLineChallengeStartRsp", challenge_packet, true},
    {"LeyLineChallengeRetryReq", "LeyLineChallengeRetryRsp", challenge_packet, true},
    {"LeyLineChallengeTerminateReq", "LeyLineChallengeTerminateRsp", challenge_packet, true},
    {"LeyLineChallengeTakeRewardReq", "LeyLineChallengeTakeRewardRsp", challenge_packet, true},
    {"EntityForceSyncReq", "EntityForceSyncRsp", field_packet, true},
    {"EvtDoSkillSuccNotify", "EvtDoSkillSuccNotify", field_packet, true},
    {"EvtAvatarEnterFocusNotify", "EvtAvatarEnterFocusNotify", field_packet, true},
    {"EvtAvatarUpdateFocusNotify", "EvtAvatarUpdateFocusNotify", field_packet, true},
    {"EvtAvatarExitFocusNotify", "EvtAvatarExitFocusNotify", field_packet, true},
    {"EvtSetAttackTargetNotify", "EvtSetAttackTargetNotify", field_packet, true},
    {"SeeMonsterReq", "SeeMonsterRsp", field_packet, true},
    {"MonsterAlertChangeNotify", "MonsterAlertChangeNotify", field_packet, true},
    {"CombatInvocationsNotify", "CombatInvocationsNotify", field_packet, true},
    {"PlayerOfferingReq", "PlayerOfferingRsp", civic_packet, true},
    {"TakeOfferingLevelRewardReq", "TakeOfferingLevelRewardRsp", civic_packet, true},
    {"LevelupCityReq", "LevelupCityRsp", civic_packet, true},
    {"GetCityReputationMapInfoReq", "GetCityReputationMapInfoRsp", civic_packet, false},
    {"GetCityReputationInfoReq", "GetCityReputationInfoRsp", civic_packet, false},
    {"TakeCityReputationLevelRewardReq", "TakeCityReputationLevelRewardRsp", civic_packet, true},
    {"TakeCityReputationExploreRewardReq", "TakeCityReputationExploreRewardRsp", civic_packet, true},
    {"TakeCityReputationParentQuestReq", "TakeCityReputationParentQuestRsp", civic_packet, true},
    {"GetReliquarySetSchemeReq", "GetReliquarySetSchemeRsp", presets_packet, false},
    {"SaveReliquarySetSchemeReq", "SaveReliquarySetSchemeRsp", presets_packet, true},
    {"SetReliquaryDefaultSchemeReq", "GetReliquaryLockGeneralOptionRsp", presets_packet, true},
    {"GetReliquaryLockGeneralOptionReq", "GetReliquaryLockGeneralOptionRsp", presets_packet, false},
    {"SetReliquaryLockGeneralOptionReq", "GetReliquaryLockGeneralOptionRsp", presets_packet, true},
    {"ReliquaryFilterStateSaveNotify", "ReliquaryFilterStateNotify", presets_packet, true},
    {"AvatarPromotionLevelReq", "AvatarPromotionLevelRsp", growth_packet, true},
    {"TakeAchievementGoalRewardReq", "TakeAchievementGoalRewardRsp", growth_packet, true},
    {"EvtAvatarLockChairReq", "EvtAvatarLockChairRsp", facilities_packet, true},
    {"EvtAvatarSitDownNotify", "EvtAvatarSitDownNotify", facilities_packet, true},
    {"EvtAvatarStandUpNotify", "EvtAvatarStandUpNotify", facilities_packet, true},
    {"HitTreeNotify", "HitTreeNotify", facilities_packet, true},
    {"GetHomeExchangeWoodInfoReq", "GetHomeExchangeWoodInfoRsp", facilities_packet, false},
    {"CreateVehicleReq", "CreateVehicleRsp", facilities_packet, true},
    {"VehicleInteractReq", "VehicleInteractRsp", facilities_packet, true},
    {"HomeAvatarSummonEventReq", "HomeAvatarSummonAllEventNotify", residents_packet, true},
    {"HomeAvatarSummonFinishReq", "HomeAvatarRewardEventNotify", residents_packet, true},
    {"HomeAvatarTalkReq", "HomeAvatarTalkRsp", residents_packet, true},
    {"HomeAvatarRewardEventGetReq", "HomeAvatarRewardEventGetRsp", residents_packet, true},
    {"HomeResourceTakeFetterExpReq", "HomeResourceTakeFetterExpRsp", residents_packet, true},
    {"ClientAbilityInitFinishNotify", "ClientAbilityInitFinishNotify", abilities_packet, true},
    {"ClientAbilitiesInitFinishCombineNotify", "ClientAbilitiesInitFinishCombineNotify", abilities_packet, true},
    {"ClientAbilityChangeNotify", "ClientAbilityChangeNotify", abilities_packet, true},
    {"AbilityInvocationsNotify", "AbilityInvocationsNotify", abilities_packet, true},
    {"EvtBulletMoveNotify", "EvtBulletMoveNotify", abilities_packet, true},
    {"EvtBulletHitNotify", "EvtBulletHitNotify", abilities_packet, true},
    {"EvtBulletDeactiveNotify", "EvtBulletDeactiveNotify", abilities_packet, true},
    {"WorldPlayerReviveReq", "ScenePlayerLocationNotify", hazards_packet, true},
    {"AvatarDieAnimationEndReq", "AvatarDieAnimationEndRsp", hazards_packet, true},
    {"SceneEntityDrownReq", "LifeStateChangeNotify", hazards_packet, true},
    {"PersonalSceneJumpReq", "PersonalSceneJumpRsp", hazards_packet, true},
    {"ExitTransPointRegionNotify", "ExitTransPointRegionNotify", hazards_packet, true},
    {"ExecuteGroupTriggerReq", "GadgetStateNotify", hazards_packet, true},
    {"EnterTrialAvatarActivityDungeonReq", "EnterTrialAvatarActivityDungeonRsp", trials_packet, true},
    {"ReceivedTrialAvatarActivityRewardReq", "ReceivedTrialAvatarActivityRewardRsp", trials_packet, true},
    {"GetAllSceneGalleryInfoReq", "GetAllSceneGalleryInfoRsp", active_gallery, false},
    {"AddQuestContentProgressReq", "AddQuestContentProgressRsp", objectives_packet, true},
    {"_AddQuestContentProgressBatchReq", "_AddQuestContentProgressBatchRsp", objectives_packet, true},
    {"WatcherEventNotify", "WatcherEventNotify", objectives_packet, true},
    {"WatcherEventStageNotify", "WatcherEventStageNotify", objectives_packet, true},
    {"WatcherEventTypeNotify", "WatcherEventTypeNotify", objectives_packet, true},
    {"CancelCoopTaskReq", "CancelCoopTaskRsp", objectives_packet, true},
    {"EntityAiSyncNotify", "EntityAiSyncNotify", perception_packet, false},
    {"EvtAiSyncCombatThreatInfoNotify", "EvtAiSyncCombatThreatInfoNotify", perception_packet, false},
    {"EvtAiSyncSkillCdNotify", "EvtAiSyncSkillCdNotify", perception_packet, false},
    {"EvtCreateGadgetNotify", "EvtCreateGadgetNotify", devices_packet, true},
    {"EvtDestroyGadgetNotify", "EvtDestroyGadgetNotify", devices_packet, true},
    {"UpdateAbilityCreatedMovingPlatformNotify", "UpdateAbilityCreatedMovingPlatformNotify", devices_packet, true},
    {"ObstacleModifyNotify", "ObstacleModifyNotify", devices_packet, true},
    {"GetAllActivatedBargainDataReq", "GetAllActivatedBargainDataRsp", bargains_packet, false},
    {"GetBargainDataReq", "GetBargainDataRsp", bargains_packet, false},
    {"BargainOfferPriceReq", "BargainOfferPriceRsp", bargains_packet, true},
    {"GetPushTipsRewardReq", "GetPushTipsRewardRsp", journal_packet, true},
    {"SetCodexPushtipsReadReq", "SetCodexPushtipsReadRsp", journal_packet, true},
    {"GetMapMarkTipsReq", "GetMapMarkTipsRsp", journal_packet, false},
    {"SetOpenStateReq", "SetOpenStateRsp", journal_packet, true},
    {"AvatarChangeElementTypeReq", "AvatarSkillDepotChangeNotify", resonance_packet, true},
    {"MassiveEntityElementOpBatchNotify", "MassiveEntityElementOpBatchNotify", resonance_packet, true},
    {"HomeChooseModuleReq", "HomeChooseModuleRsp", estates_packet, true},
    {"HomeChangeModuleReq", "HomeChangeModuleRsp", estates_packet, true},
    {"HomeModuleSeenReq", "HomeModuleSeenRsp", estates_packet, true},
    {"HomeSaveArrangementNoChangeReq", "HomeSaveArrangementNoChangeRsp", estates_packet, true},
    {"HomeSceneInitFinishReq", "HomeMarkPointNotify", estates_packet, true},
    {"HomeTransferReq", "ScenePlayerLocationNotify", estates_packet, true},
    {"HomeSceneJumpReq", "ScenePlayerLocationNotify", estates_packet, true},
    {"GetReliquaryTransferReq", "GetReliquaryTransferRsp", reclamation_packet, true},
    {"GetReliquaryOfferingReq", "GetReliquaryOfferingRsp", reclamation_packet, true},
    {"GetReliquaryPurchaseReq", "GetReliquaryPurchaseRsp", reclamation_packet, true},
    {"GetReliquaryDustReq", "GetReliquaryDustRsp", reclamation_packet, true},
    {"GetReliquaryDustSelectReq", "GetReliquaryDustSelectRsp", reclamation_packet, true},
    {"GetReliquaryRecommendationReq", "GetReliquaryRecommendationRsp", reclamation_packet, false},
    {"SnezhnayaTrainCallReq", "SnezhnayaTrainCallRsp", transit_packet, true},
    {"SnezhnayaTrainSetDestReq", "SnezhnayaTrainSetDestRsp", transit_packet, true},
    {"_EnterMapLayerReq", "EnterMapLayerRsp", transit_packet, true},
    {"GetShopmallDataReq", "GetShopmallDataRsp", exchange_packet, false},
    {"GetActivityShopSheetInfoReq", "GetActivityShopSheetInfoRsp", exchange_packet, false},
    {"BuyResinReq", "BuyResinRsp", exchange_packet, true},
    {"ReunionBriefInfoReq", "ReunionBriefInfoRsp", exchange_packet, false},
    {"GetGachaInfoReq", "GetGachaInfoRsp", draws_packet, false},
    {"GachaOpenWishNotify", "GachaOpenWishNotify", draws_packet, true},
    {"GachaWishReq", "GachaWishRsp", draws_packet, true},
    {"DoGachaReq", "DoGachaRsp", draws_packet, true},
    {"ReformFireworksReq", "FireworksReformDataNotify", fireworks_packet, true},
    {"LaunchFireworksReq", "FireworksLaunchDataNotify", fireworks_packet, true},
    {"IceCreatureSetTypeGadgetReq", "IceCreatureDataNotify", sculpture_packet, true},
    {"IceCreatureBuildReq", "IceCreatureBuildRsp", sculpture_packet, true},
    {"IceCreatureGadgetRemoveReq", "IceCreatureGadgetRemoveRsp", sculpture_packet, true},
    {"IceCreatureLikeReq", "IceCreatureLikeRsp", sculpture_packet, true},
    {"GetGameplayRecommendationReq", "GetGameplayRecommendationRsp", advisor_packet, false},
    {"WearTpsEquipReq", "WearTpsEquipRsp", advisor_packet, true},
    {"_BeyondCreateHallReq", "_BeyondCreateHallRsp", gallery_packet, true},
    {"BeyondEnterDefaultHallReq", "BeyondHallSceneInfoNotify", gallery_packet, true},
    {"BeyondHallSwitchSceneTemplateReq", "BeyondHallSwitchSceneTemplateRsp", gallery_packet, true},
    {"BeyondChangeHallAvatarReq", "BeyondChangeHallAvatarRsp", gallery_packet, true},
    {"BeyondSaveCostumeReq", "BeyondSaveCostumeRsp", gallery_packet, true},
    {"SetBeyondProfilePictureReq", "SetBeyondProfilePictureRsp", gallery_packet, true},
    {"_GetBeyondPlayerInfoReq", "_GetBeyondPlayerInfoRsp", gallery_packet, false},
    {"_GetBeyondPlayerSocialInfoReq", "_GetBeyondPlayerSocialInfoRsp", gallery_packet, false},
    {"GetBeyondGachaInfoReq", "_GetBeyondGachaInfoRsp", gallery_packet, false},
    {"_BeyondDoGachaReq", "_BeyondDoGachaRsp", gallery_packet, true},
    {"CheckUgcUpdateReq", "CheckUgcUpdateRsp", beacons_packet, false},
    {"GetUgcBriefInfoReq", "GetUgcBriefInfoRsp", beacons_packet, false},
    {"GetUgcReq", "GetUgcRsp", beacons_packet, false},
    {"MusicGameStartReq", "_MusicGameBookStartRsp", beacons_packet, true},
    {"_MusicGameBookStartReq", "_MusicGameBookStartRsp", beacons_packet, true},
    {"_MusicGameBookSettleReq", "_MusicGameBookSettleRsp", beacons_packet, true},
    {"GetSceneAreaReq", "GetSceneAreaRsp", scene_area, false},
    {"GetMapAreaReq", "GetMapAreaRsp", map_areas, false},
    {"GetAreaExplorePointReq", "GetAreaExplorePointRsp", area_exploration, false},
    {"_GetMultiAreaExplorePercentReq", "_GetMultiAreaExplorePercentRsp", area_exploration, false},
    {"GetSceneNpcPositionReq", "GetSceneNpcPositionRsp", npc_positions, false},
    {"EnterWorldAreaReq", "EnterWorldAreaRsp", enter_area, true},
    {"GadgetInteractReq", "GadgetInteractRsp", gadget_interact, true},
    {"NpcTalkReq", "NpcTalkRsp", npc_talk, true},
    {"SceneEntityMoveReq", "SceneEntityMoveRsp", move_self, true},
    {"UnlockTransPointReq", "UnlockTransPointRsp", discover_waypoint, true},
    {"GetScenePointReq", "GetScenePointRsp", scene_points, false},
    {"SceneTransToPointReq", "SceneTransToPointRsp", teleport, true},
    {"_QuestQuickLaunchReq", "_QuestQuickLaunchRsp", quest, true},
    {"TakeAchievementRewardReq", "TakeAchievementRewardRsp", achievement, true},
    {"SetUpAvatarTeamReq", "SetUpAvatarTeamRsp", setup_team, true},
    {"ChangeTeamNameReq", "ChangeTeamNameRsp", rename_team, true},
    {"ChooseCurAvatarTeamReq", "ChooseCurAvatarTeamRsp", select_team, true},
    {"ChangeAvatarReq", "ChangeAvatarRsp", switch_avatar, true},
    {"MoveTeamReq", "MoveTeamRsp", move_team, true},
    {"AddBackupAvatarTeamReq", "AddBackupAvatarTeamRsp", backup_team, true},
    {"DelBackupAvatarTeamReq", "DelBackupAvatarTeamRsp", backup_team, true},
    {"AvatarExpeditionAllDataReq", "AvatarExpeditionAllDataRsp", expedition_overview, false},
    {"AvatarExpeditionStartReq", "AvatarExpeditionStartRsp", expedition_start, true},
    {"AvatarExpeditionCallBackReq", "AvatarExpeditionCallBackRsp", expedition_recall, true},
    {"AvatarExpeditionGetRewardReq", "AvatarExpeditionGetRewardRsp", expedition_claim, true},
    {"GetCompoundDataReq", "GetCompoundDataRsp", get_compounds, false},
    {"PlayerCompoundMaterialReq", "PlayerCompoundMaterialRsp", start_compound, true},
    {"TakeCompoundOutputReq", "TakeCompoundOutputRsp", take_compound, true},
    {"ForgeStartReq", "ForgeStartRsp", start_forge, true},
    {"ForgeGetQueueDataReq", "ForgeGetQueueDataRsp", forge_queue, false},
    {"ForgeQueueManipulateReq", "ForgeQueueManipulateRsp", settle_forge, true},
    {"_TakeAllForgeOutputReq", "_TakeAllForgeOutputRsp", settle_forge, true},
    {"AvatarUpgradeReq", "AvatarUpgradeRsp", avatar_upgrade, true},
    {"AvatarPromoteReq", "AvatarPromoteRsp", avatar_promote, true},
    {"AvatarSkillUpgradeReq", "AvatarSkillUpgradeRsp", avatar_skill, true},
    {"UnlockAvatarTalentReq", "UnlockAvatarTalentRsp", avatar_talent, true},
    {"AvatarFetterLevelRewardReq", "AvatarFetterRewardGetNotify", friendship_reward, true},
    {"TakePlayerLevelRewardReq", "TakePlayerLevelRewardRsp", level_reward, true},
    {"WearEquipReq", "WearEquipRsp", equip, true},
    {"SetEquipBatchReq", "SetEquipBatchRsp", equip_batch, true},
    {"SetEquipAvatarPreviewReq", "SetEquipAvatarPreviewRsp", equip_preview, false},
    {"TakeoffEquipReq", "TakeoffEquipRsp", unequip, true},
    {"SetEquipLockStateReq", "SetEquipLockStateRsp", lock_equipment, true},
    {"SetEquipLockStateBatchReq", "SetEquipLockStateBatchRsp", lock_equipment, true},
    {"WeaponUpgradeReq", "WeaponUpgradeRsp", enhance, true},
};

Json bundle(Context& ctx) {
    using domain::rule_data::fields;
    fields(ctx.in, {"cmd_list"});
    const auto& commands = batch(ctx.in, "cmd_list");
    if (commands.size() > 16) throw Error("INVALID_BATCH");
    std::size_t in_size = 0, out_size = 0;
    Json replies = Json::array();
    for (const auto& item : commands) {
        fields(item, {"message_id"}, {"body"});
        const auto code = domain::number(item.at("message_id"), 1, UINT16_MAX);
        const auto name = ctx.registry.name(static_cast<std::uint16_t>(code)).value_or("");
        const auto route = std::ranges::find(routes, name, &Route::request);
        // Only ordinary player handlers can join this transaction. Cross-user
        // operations, connection transitions, the heartbeat and nested bundles
        // are deliberately outside this table or explicitly excluded.
        if (route == std::end(routes) || route->handler == ping || route->handler == bundle ||
            name == "BargainOfferPriceReq" || name == "DoGachaReq" || name == "_BeyondDoGachaReq")
            throw Error("INVALID_BATCH_MEMBER");
        const auto payload = item.contains("body")
            ? binary::bytes(item.at("body"), 65536, "BATCH_TOO_LARGE") : std::string{};
        if ((in_size += payload.size()) > 262144) throw Error("BATCH_TOO_LARGE");
        const auto input = ctx.registry.decode(name, payload);
        Context inner{ctx.registry, ctx.players, ctx.uid, ctx.expected, name, input, ctx.version,
                      ctx.transaction, {}};
        const auto output = ctx.registry.encode(route->response, route->handler(inner));
        if ((out_size += output.size()) > 524288) throw Error("BATCH_TOO_LARGE");
        replies.push_back({{"message_id", ctx.registry.id(route->response).value()},
                           {"body", binary::base64(output)}});
    }
    return {{"cmd_list", std::move(replies)}};
}
} // namespace

nlohmann::json Dispatcher::catalog(const Registry& registry, bool include_social, bool include_connections,
                                   bool include_rooms) {
    auto result = Json::array();
    std::set<std::uint16_t> requests;
    auto append = [&](string_view request, string_view response, string_view category, string_view match) {
        const auto req = registry.id(request);
        const auto rsp = registry.id(response);
        if (!req || !rsp || !requests.insert(*req).second) throw std::logic_error("invalid handler registration");
        result.push_back({{"request", request}, {"opcode", *req}, {"response", response}, {"responseOpcode", *rsp},
                          {"scope", category}, {"ifMatch", match}});
    };
    for (const auto& route : routes) {
        const auto* match = route.read_only || (include_social && route.request == "TryEnterHomeReq")
            ? "conditional" : route.mutates ? "required" : "none";
        append(route.request, route.response, route.handler == ping ? "heartbeat" : "player", match);
    }
    if (include_rooms)
        for (const auto& route : room_routes())
            append(route.request, route.response, "room", route.needs_revision ? "required" : "none");
    if (include_connections)
        for (const auto& route : connection_routes()) append(route.request, route.response, "connection", "none");
    if (include_social) {
        for (const auto& route : social_routes()) append(route.request, route.response, "social", "none");
    }
    return result;
}

nlohmann::json Dispatcher::supported() const {
    auto result = Json::array();
    for (const auto& route : routes) result.push_back(route.request);
    if (rooms_)
        for (const auto& route : room_routes()) result.push_back(route.request);
    if (connections_)
        for (const auto& route : connection_routes()) result.push_back(route.request);
    if (social_)
        for (const auto& route : social_routes()) result.push_back(route.request);
    return result;
}

Reply Dispatcher::dispatch(std::int32_t uid, const Frame& request, std::optional<std::int64_t> revision,
                           const Access* access) const {
    const auto name = registry_.name(request.opcode).value_or("");
    const auto route = std::ranges::find(routes, name, &Route::request);
    const auto extensions = social_ ? social_routes() : std::span<const SocialRoute>{};
    const auto extra = std::ranges::find(extensions, name, &SocialRoute::request);
    const bool is_social = extra != extensions.end();
    const auto opening = connections_ ? connection_routes() : std::span<const ConnectionRoute>{};
    const auto step = std::ranges::find(opening, name, &ConnectionRoute::request);
    const auto parties = rooms_ ? room_routes() : std::span<const RoomRoute>{};
    const auto room = std::ranges::find(parties, name, &RoomRoute::request);
    if (!is_social && route == std::end(routes) && step == opening.end() && room == parties.end())
        throw Error("UNSUPPORTED_PACKET");
    if (uid <= 0 || request.header.size() > 4096) throw std::invalid_argument("invalid packet context");
    const auto head = registry_.decode("PacketHead", request.header);
    if (head.contains("_fragment_count") || head.contains("_fragment_index") || head.contains("_raw_length"))
        throw std::invalid_argument("expected complete uncompressed packet");
    const auto input = registry_.decode(name, request.body);
    if (connections_ && access && access->uid == uid) connections_->touch(*access);
    auto header = registry_.encode("PacketHead", {{"client_sequence_id", head.value("client_sequence_id", 0U)},
                                                 {"sent_ms", std::to_string(milliseconds_now())}});
    if (room != parties.end())
        return dispatch_room(registry_, players_, *rooms_, *room, uid, input, revision, std::move(header));
    if (step != opening.end()) {
        if (!access || access->uid != uid) throw Error("SESSION_REQUIRED");
        return {connections_->answer(registry_, *access, *step, input, std::move(header), social_), {}};
    }
    // A request to visit a friend is a social operation. The personal
    // handler still requires a revision for entering one's own home.
    // Nested commands go through that personal handler and cannot visit.
    if (social_ && name == "TryEnterHomeReq" && input.contains("target_uid") && input.at("target_uid") != uid) {
        const auto response = visits::request(*social_, uid, input);
        return {Frame{registry_.id(route->response).value(), std::move(header),
                      registry_.encode(route->response, response)}, {}};
    }
    const bool write = !is_social && route->mutates && (!route->read_only || !route->read_only(input));
    if (write && !revision) throw Error("REVISION_REQUIRED");
    const auto response_name = is_social ? extra->response : route->response;
    const auto opcode = registry_.id(response_name).value();
    std::optional<domain::Players::Transaction> transaction;
    if (write) transaction.emplace(players_, uid, revision.value());
    Context ctx{registry_, players_, uid, revision, name, input, write ? revision : std::nullopt,
                write ? &transaction.value() : nullptr, {}};
    const auto response = is_social ? extra->handler(*social_, uid, input) : route->handler(ctx);
    // A projection error (including a too-large protobuf reply) must never
    // charge a player for an operation reported as unsuccessful.
    Frame frame{opcode, std::move(header), registry_.encode(response_name, response)};
    if (transaction && transaction->changed()) ctx.version = transaction->commit().version;
    return {std::move(frame), ctx.version};
}
} // namespace io::xiaohua::protocol
