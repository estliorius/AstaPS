#include <io/xiaohua/protocol/dispatcher.hpp>
#include <io/xiaohua/domain/economy.hpp>
#include "social.hpp"

#include <algorithm>
#include <chrono>
#include <set>
#include <utility>

namespace io::xiaohua::protocol {
namespace {
using domain::Error;
using domain::Json;
using domain::identifier;
using domain::positive;
using std::string_view;

std::int64_t milliseconds_now() {
    using namespace std::chrono;
    return duration_cast<milliseconds>(system_clock::now().time_since_epoch()).count();
}

// Proto3 omits zero-valued fields. Never narrow an unsigned wire ID to a
// signed player ID before validating the domain range.
std::int32_t id(const Json& data, string_view key) {
    return positive(data.value(key, Json(0)));
}

const Json& section(const Json& data, string_view key) {
    static const auto empty = Json::object();
    const auto it = data.find(key);
    return it == data.end() ? empty : *it;
}

const Json& batch(const Json& data, string_view key) {
    const auto& list = section(data, key);
    if (!list.is_array() || list.empty() || list.size() > 32) throw Error("INVALID_BATCH");
    return list;
}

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

struct Context {
    domain::Players& players;
    std::int32_t uid;
    std::optional<std::int64_t> expected;
    string_view request;
    const Json& in;
    std::optional<std::int64_t> version;

    std::optional<domain::Players::Transaction> transaction;

    void self(string_view field) const {
        if (in.contains(field) && in.at(field) != uid) throw Error("UID_MISMATCH");
    }

    Json read() {
        if (transaction) return transaction->state();
        auto player = players.get(uid);
        version = player.version;
        return std::move(player.state);
    }

    const Json& change(string_view action, const Json& args) {
        if (!transaction) throw Error("REVISION_REQUIRED");
        return args.is_array() ? transaction->apply_many(action, args) : transaction->apply(action, args);
    }
};

Json ping(Context& ctx) {
    return {{"client_time", ctx.in.value("client_time", 0U)}, {"seq", ctx.in.value("seq", 0U)}};
}

Json profile(Context& ctx) {
    const bool social = ctx.request == "GetPlayerSocialDetailReq";
    if (!social && (ctx.in.contains("online_id") || ctx.in.contains("psn_id") ||
                    ctx.in.contains("xbox_user_id") || ctx.in.value("is_online_id", false)))
        throw Error("UNSUPPORTED_TARGET");
    ctx.self(social ? "uid" : "target_uid");
    const auto state = ctx.read();
    const auto& p = state.at("profile");
    Json detail{{"uid", ctx.uid}, {"nickname", p.at("nickname")}, {"signature", p.at("signature")},
                {"avatar_id", p.at("avatarId")}, {"name_card_id", p.at("nameCard")},
                {social ? "level" : "player_level", p.at("level")}};
    if (p.at("avatarId") != 0) detail["profile_picture"] = {{"avatar_id", p.at("avatarId")}};
    if (!social) return {{"target_uid", ctx.uid}, {"target_player_info", std::move(detail)}};

    if (p.contains("birthday")) detail["birthday"] = p.at("birthday");
    detail["online_state"] = "FriendOnlineState_FRIEND_ONLINE";
    const auto& achievements = section(section(state, "world"), "achievements");
    detail["finish_achievement_num"] = std::count_if(achievements.begin(), achievements.end(),
        [](const Json& goal) { return goal.contains("completedAt"); });
    return {{"detail_data", std::move(detail)}, {"param", ctx.in.value("param", 0U)}};
}

Json edit_profile(Context& ctx) {
    if (ctx.request == "SetPlayerBirthdayReq") {
        auto state = ctx.change("profile.birthday", ctx.in.at("birthday"));
        return {{"birthday", state.at("profile").at("birthday")}};
    }
    const bool name = ctx.request == "SetPlayerNameReq";
    const auto field = name ? "nick_name" : "signature";
    const auto property = name ? "nickname" : "signature";
    auto state = ctx.change("profile.update", {{property, ctx.in.value(field, "")}});
    return {{field, state.at("profile").at(property)}};
}

Json item_list(const Json& items, std::int64_t multiplier = 1, const char* quantity = "count") {
    Json result = Json::array();
    for (const auto& [key, units] : items.items()) {
        const auto total = positive(units) * multiplier;
        if (total > INT32_MAX) throw Error("ITEM_COUNT_OVERFLOW");
        result.push_back({{"item_id", identifier(key)}, {quantity, total}});
    }
    return result;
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
            {"is_attachment_got", mail.at("claimed")}, {"collect_state", "MailCollectState_MAIL_NOT_COLLECTIBLE"}};
}

Json inbox(Context& ctx) {
    if (ctx.in.value("is_collected", false)) throw Error("UNSUPPORTED_MAILBOX");
    const auto state = ctx.read();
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
    const auto args = ids_to_args(ids, "id");
    if (ctx.request == "DelMailReq") {
        ctx.change("mail.delete", args);
        return {{"mail_id_list", ids}};
    }
    const bool claim = ctx.request == "GetMailItemReq";
    const auto& state = ctx.change(claim ? "mail.claim" : "mail.read", args);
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
        const auto state = ctx.read();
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
    const auto state = ctx.read();
    const auto now = milliseconds_now() / 1000;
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
    const auto now = milliseconds_now() / 1000;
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
    const auto state = ctx.read();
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

Json switch_avatar(Context& ctx) {
    if (ctx.in.contains("move_pos") || ctx.in.contains("skill_id")) throw Error("UNSUPPORTED_AVATAR_ACTION");
    const auto member = identifier(ctx.in.value("guid", ""));
    const auto& state = ctx.change("team.switch", {{"avatarId", member}});
    return {{"cur_guid", state.at("world").at("activeAvatarId")}};
}

struct Route {
    string_view request;
    string_view response;
    Json (*handler)(Context&);
    bool mutates;
};

constexpr Route routes[] = {
    {"PingReq", "PingRsp", ping, false},
    {"GetPlayerSocialDetailReq", "GetPlayerSocialDetailRsp", profile, false},
    {"GetOnlinePlayerInfoReq", "GetOnlinePlayerInfoRsp", profile, false},
    {"SetPlayerNameReq", "SetPlayerNameRsp", edit_profile, true},
    {"SetPlayerSignatureReq", "SetPlayerSignatureRsp", edit_profile, true},
    {"SetPlayerBirthdayReq", "SetPlayerBirthdayRsp", edit_profile, true},
    {"GetAllMailReq", "GetAllMailRsp", inbox, false},
    {"GetAllMailNotify", "GetAllMailResultNotify", inbox, false},
    {"ReadMailNotify", "MailChangeNotify", update_mail, true},
    {"GetMailItemReq", "GetMailItemRsp", update_mail, true},
    {"DelMailReq", "DelMailRsp", update_mail, true},
    {"DestroyMaterialReq", "DestroyMaterialRsp", discard, true},
    {"DailyAttendanceTakeRewardReq", "DailyAttendanceTakeRewardRsp", daily, true},
    {"CombineReq", "CombineRsp", combine, true},
    {"GetShopReq", "GetShopRsp", shop, false},
    {"_GetShopBatchReq", "_GetShopBatchRsp", shop, false},
    {"BuyGoodsReq", "BuyGoodsRsp", purchase, true},
    {"BatchBuyGoodsReq", "BatchBuyGoodsRsp", purchase, true},
    {"GetScenePointReq", "GetScenePointRsp", scene_points, false},
    {"SceneTransToPointReq", "SceneTransToPointRsp", teleport, true},
    {"_QuestQuickLaunchReq", "_QuestQuickLaunchRsp", quest, true},
    {"TakeAchievementRewardReq", "TakeAchievementRewardRsp", achievement, true},
    {"SetUpAvatarTeamReq", "SetUpAvatarTeamRsp", setup_team, true},
    {"ChangeTeamNameReq", "ChangeTeamNameRsp", rename_team, true},
    {"ChooseCurAvatarTeamReq", "ChooseCurAvatarTeamRsp", select_team, true},
    {"ChangeAvatarReq", "ChangeAvatarRsp", switch_avatar, true},
};
} // namespace

nlohmann::json Dispatcher::supported() const {
    auto result = Json::array();
    for (const auto& route : routes) result.push_back(route.request);
    if (social_)
        for (const auto& route : social_routes()) result.push_back(route.request);
    return result;
}

Reply Dispatcher::dispatch(std::int32_t uid, const Frame& request, std::optional<std::int64_t> revision) const {
    const auto name = registry_.name(request.opcode).value_or("");
    const auto route = std::ranges::find(routes, name, &Route::request);
    const auto extensions = social_ ? social_routes() : std::span<const SocialRoute>{};
    const auto extra = std::ranges::find(extensions, name, &SocialRoute::request);
    const bool is_social = extra != extensions.end();
    if (!is_social && route == std::end(routes)) throw Error("UNSUPPORTED_PACKET");
    if (uid <= 0 || request.header.size() > 4096) throw std::invalid_argument("invalid packet context");
    const auto head = registry_.decode("PacketHead", request.header);
    if (head.contains("_fragment_count") || head.contains("_fragment_index") || head.contains("_raw_length"))
        throw std::invalid_argument("expected complete uncompressed packet");
    const auto input = registry_.decode(name, request.body);
    if (!is_social && route->mutates && !revision) throw Error("REVISION_REQUIRED");
    const auto response_name = is_social ? extra->response : route->response;
    const auto opcode = registry_.id(response_name).value();
    Context ctx{players_, uid, revision, name, input, {}, {}};
    if (!is_social && route->mutates) {
        ctx.transaction.emplace(players_, uid, revision.value());
        ctx.version = revision;
    }
    const auto response = is_social ? extra->handler(*social_, uid, input) : route->handler(ctx);
    const auto header = registry_.encode("PacketHead", {{"client_sequence_id", head.value("client_sequence_id", 0U)},
                                                         {"sent_ms", std::to_string(milliseconds_now())}});
    // A projection error (including a too-large protobuf reply) must never
    // charge a player for an operation reported as unsuccessful.
    Frame frame{opcode, header, registry_.encode(response_name, response)};
    if (ctx.transaction) ctx.version = ctx.transaction->commit().version;
    return {std::move(frame), ctx.version};
}
} // namespace io::xiaohua::protocol
