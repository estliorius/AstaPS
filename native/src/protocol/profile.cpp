#include "handlers.hpp"
#include <io/xiaohua/domain/profile.hpp>

namespace io::xiaohua::protocol::handlers {
namespace {
Json picture(const Json& fields) {
    return {{"avatar_id", fields.at("avatarId")},
            {"_profile_picture_id", fields.value("pictureId", 0)},
            {"_profile_frame_id", fields.value("frameId", 0)}};
}
} // namespace

Json profile(Context& ctx) {
    const bool social = ctx.request == "GetPlayerSocialDetailReq";
    if (!social && (ctx.in.contains("online_id") || ctx.in.contains("psn_id") ||
                    ctx.in.contains("xbox_user_id") || ctx.in.value("is_online_id", false)))
        throw Error("UNSUPPORTED_TARGET");
    ctx.self(social ? "uid" : "target_uid");
    const auto& state = ctx.read();
    const auto& p = state.at("profile");
    Json detail{{"uid", ctx.uid}, {"nickname", p.at("nickname")}, {"signature", p.at("signature")},
                {"avatar_id", p.at("avatarId")}, {"name_card_id", p.at("nameCard")},
                {social ? "level" : "player_level", p.at("level")}};
    if (p.at("avatarId") != 0 || p.contains("pictureId") || p.contains("frameId"))
        detail["profile_picture"] = picture(p);
    if (!social) return {{"target_uid", ctx.uid}, {"target_player_info", std::move(detail)}};

    if (p.contains("birthday")) detail["birthday"] = p.at("birthday");
    const auto& display = section(p, "showcase");
    const auto selected = domain::profile::showcase(display);
    detail["is_show_avatar"] = display.value("showAvatars", false);
    detail["show_name_card_id_list"] = selected.at("nameCardIds");
    for (const auto& id : selected.at("avatarIds")) {
        const auto& avatar = state.at("world").at("avatars").at(std::to_string(positive(id)));
        detail["show_avatar_info_list"].push_back({{"avatar_id", id}, {"level", avatar.value("level", 1)}});
    }
    detail["online_state"] = "FriendOnlineState_FRIEND_ONLINE";
    const auto& achievements = section(section(state, "world"), "achievements");
    detail["finish_achievement_num"] = std::count_if(achievements.begin(), achievements.end(),
        [](const Json& goal) { return goal.contains("completedAt"); });
    return {{"detail_data", std::move(detail)}, {"param", ctx.in.value("param", 0U)}};
}

Json edit_profile(Context& ctx) {
    if (ctx.request == "SetPlayerBirthdayReq") {
        const auto& state = ctx.change("profile.birthday", ctx.in.at("birthday"));
        return {{"birthday", state.at("profile").at("birthday")}};
    }
    const bool name = ctx.request == "SetPlayerNameReq";
    const auto field = name ? "nick_name" : "signature";
    const auto property = name ? "nickname" : "signature";
    const auto& state = ctx.change("profile.update", {{property, ctx.in.value(field, "")}});
    return {{field, state.at("profile").at(property)}};
}

Json cosmetics(Context& ctx) {
    const auto& fields = ctx.read().at("profile");
    if (ctx.request == "GetAllUnlockNameCardReq")
        return {{"name_card_list", domain::profile::unlocked(fields, "nameCard")}};
    return {{"special_profile_picture_list", domain::profile::unlocked(fields, "picture")},
            {"unlocked_profile_frame_list", domain::profile::unlocked(fields, "frame")}};
}

Json select_cosmetic(Context& ctx) {
    if (ctx.request == "SetNameCardReq") {
        auto card = id(ctx.in, "name_card_id");
        ctx.change("profile.nameCard", {{"nameCardId", card}});
        return {{"name_card_id", card}};
    }
    if (ctx.request == "SetPlayerHeadImageReq")
        ctx.change("profile.picture", {{"pictureId", id(ctx.in, "profile_picture_id")}});
    else
        ctx.change("profile.frame", {{"frameId", ctx.in.value("profile_frame_id", 0U)}});
    return {{"profile_picture", picture(ctx.read().at("profile"))}};
}

Json showcase(Context& ctx) {
    if (ctx.request == "UpdatePlayerShowNameCardListReq") {
        auto cards = ctx.in.value("show_name_card_id_list", Json::array());
        ctx.change("profile.showCards", {{"nameCardIds", cards}});
        return {{"show_name_card_id_list", cards}};
    }
    if (ctx.in.value("_is_show_constellation_num", false)) throw Error("UNSUPPORTED_SHOWCASE");
    auto avatars = ctx.in.value("show_avatar_id_list", Json::array());
    const bool visible = ctx.in.value("is_show_avatar", false);
    ctx.change("profile.showAvatars", {{"avatarIds", avatars}, {"visible", visible}});
    return {{"show_avatar_id_list", avatars}, {"is_show_avatar", visible}};
}

Json get_emoji(Context& ctx) {
    const auto& selection = section(ctx.read().at("profile"), "emoji");
    return {{"chat_emoji_collection_data",
            {{"emoji_id_list", selection.value("emojiIds", Json::array())},
             {"_emoji_set_id_list", selection.value("setIds", Json::array())}}}};
}

Json set_emoji(Context& ctx) {
    const auto& data = ctx.in.at("chat_emoji_collection_data");
    ctx.change("profile.emoji", {{"emojiIds", data.value("emoji_id_list", Json::array())},
                                 {"setIds", data.value("_emoji_set_id_list", Json::array())}});
    return Json::object();
}

Json appearance(Context& ctx) {
    const bool costume = ctx.request == "AvatarChangeCostumeReq";
    const bool trace = ctx.request == "_AvatarChangeTraceEffectReq";
    const bool cloak = ctx.request == "AvatarWearFlycloakReq";
    const char* field = costume ? "costume_id" : trace ? "_trace_effect_id" :
                        cloak ? "flycloak_id" : "weapon_skin_id";
    const char* kind = costume ? "costume" : trace ? "traceEffect" : cloak ? "flyCloak" : "weaponSkin";
    const auto selected = domain::number(ctx.in.value(field, Json(0)));
    Json changes = Json::array();
    auto add = [&](const std::string& guid) {
        const auto avatar = identifier(guid);
        for (const auto& change : changes) if (change.at("avatarId") == avatar) throw Error("DUPLICATE_AVATAR");
        changes.push_back({{"avatarId", avatar}, {"type", kind}, {"id", selected}});
    };
    Json output{{field, selected}};
    if (costume || trace) {
        auto guid = ctx.in.value("avatar_guid", "");
        add(guid);
        output["avatar_guid"] = std::move(guid);
    } else {
        const auto& members = batch(ctx.in, "avatar_guid_list");
        for (const auto& guid : members) add(guid.get_ref<const std::string&>());
        output["avatar_guid_list"] = members;
    }
    ctx.change("avatar.appearance", changes);
    return output;
}

} // namespace io::xiaohua::protocol::handlers
