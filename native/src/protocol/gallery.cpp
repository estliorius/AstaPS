#include "gallery.hpp"
#include <io/xiaohua/domain/draws.hpp>
#include <io/xiaohua/domain/rule_data.hpp>

#include <algorithm>

namespace io::xiaohua::protocol::handlers {
namespace {
using domain::rule_data::fields;

Json album(Context& ctx) {
    fields(ctx.in, {});
    const auto& catalog = ctx.players.catalog();
    const auto view = domain::draws::snapshot(ctx.read(), catalog, ctx.now());
    auto list = Json::array();
    for (const auto& [id, stats] : view.at("available").items()) {
        const auto& spec = catalog.at("draws").at("schedules").at(id);
        list.push_back({{"_beyond_gacha_type", spec.at("type")}, {"schedule_id", identifier(id)},
                        {"begin_time", spec.at("startsAt")}, {"end_time", spec.at("endsAt")},
                        {"daily_gacha_times", stats.at("today")}});
    }
    return {{"_beyond_gacha_info_list", std::move(list)}, {"verify_code", view.at("sequence")}};
}

Json collect(Context& ctx) {
    fields(ctx.in, {"schedule_id", "_beyond_gacha_type", "verify_code", "gacha_times"});
    const auto type = id(ctx.in, "_beyond_gacha_type");
    const auto schedule = id(ctx.in, "schedule_id");
    const auto sequence = id(ctx.in, "verify_code");
    const auto count = id(ctx.in, "gacha_times");
    // Both entry points share the same committed free allowance, album,
    // sequence and conflict checks. A gallery never has a second draw pool.
    const auto& state = ctx.change("draws.pull", {{"type", type}, {"scheduleId", schedule},
                                                 {"sequence", sequence}, {"count", count}});
    auto cards = Json::array();
    for (const auto& row : state.at("draws").at("history")) {
        if (row.at("sequence") != sequence) continue;
        const auto& fresh = row.at("newMaterials");
        auto materials = Json::array();
        for (const auto& [key, amount] : row.at("items").items()) {
            const auto item = identifier(key);
            materials.push_back({{"item_param", {{"item_id", item}, {"count", amount}}},
                                 {"_is_beyond_gacha_item_new", std::find(fresh.begin(), fresh.end(), item) != fresh.end()}});
        }
        cards.push_back({{"item_param", {{"item_id", row.at("itemId")}, {"count", 1}}},
                         {"_is_beyond_gacha_item_new", row.at("isNew")}, {"transfer_item_list", std::move(materials)}});
    }
    const auto stats = domain::draws::snapshot(state, ctx.players.catalog(), ctx.now());
    return {{"schedule_id", schedule}, {"_beyond_gacha_type", type}, {"gacha_times", count},
            {"daily_gacha_times", stats.at("daily")}, {"_beyond_gacha_item_list", std::move(cards)}};
}

Json player(Context& ctx, bool social) {
    if (social) fields(ctx.in, {}, {"param", "player_uid_list"});
    else fields(ctx.in, {}, {"reason", "player_uid_list"});
    if (ctx.in.contains("player_uid_list")) {
        const auto& targets = ctx.in.at("player_uid_list");
        if (!targets.is_array() || targets.size() != 1 || positive(targets.front()) != ctx.uid)
            throw Error("GALLERY_SELF_ONLY");
    }
    const auto& state = ctx.read();
    const auto& gallery = section(state, "gallery");
    if (!social) {
        Json entry{{"uid", ctx.uid}, {"online_state", "BeyondPlayerOnlineState_ONLINE"}};
        if (gallery.contains("activeSlot")) entry["world_type"] = "BeyondPlayerWorldType_BEYOND";
        return {{"_beyond_player_info", Json::array({entry})}, {"reason", ctx.in.value("reason", Json(0))}};
    }
    const auto& profile = state.at("profile");
    Json entry{{"uid", ctx.uid}, {"nickname", profile.at("nickname")},
               {"_beyond_player_level", profile.at("level")}};
    if (gallery.contains("pictureId"))
        entry["_beyond_profile_picture"] = {{"_profile_picture_id", gallery.at("pictureId")}};
    return {{"_beyond_player_social_info_list", Json::array({entry})}, {"param", ctx.in.value("param", Json(0))}};
}

Json enter(Context& ctx) {
    fields(ctx.in, {});
    const auto& config = ctx.players.catalog().at("gallery");
    const auto& slots = section(section(ctx.read(), "gallery"), "slots");
    if (slots.empty()) throw Error("GALLERY_SLOT_EMPTY");
    // Slots are numbered 1..4, so the first canonical string key is also
    // the first numeric slot. Never consult a user-supplied file or host.
    const auto slot = identifier(slots.begin().key());
    const auto& state = ctx.change("gallery.enter", {{"slotId", slot}});
    const auto& room = state.at("gallery").at("slots").at(std::to_string(slot));
    const auto& id = room.at("templateId");
    const auto& spec = config.at("templates").at(std::to_string(positive(id)));
    return {{"scene_id", spec.at("sceneId")}, {"slot", {{"basic_info", {{"slot_id", slot}, {"template_id", id}}}}}};
}

Json outfit(Context& ctx) {
    fields(ctx.in, {"avatar_guid", "save_request_id", "_costume_set_detail"});
    const auto who = identifier(ctx.in.at("avatar_guid").get_ref<const std::string&>());
    const auto seq = id(ctx.in, "save_request_id");
    const auto& set = ctx.in.at("_costume_set_detail");
    fields(set, {"_costume_set"});
    const auto& plan = set.at("_costume_set");
    fields(plan, {}, {"_piece_info"});
    auto list = Json::array();
    if (plan.contains("_piece_info")) {
        const auto& parts = plan.at("_piece_info");
        if (!parts.is_array() || parts.size() > 4) throw Error("GALLERY_INVALID_PIECES");
        const auto& catalog = ctx.players.catalog().at("gallery").at("pieces");
        for (const auto& piece : parts) {
            fields(piece, {"costume_id", "_costume_slot_index"});
            const auto ref = id(piece, "costume_id");
            const auto key = std::to_string(ref);
            if (!catalog.contains(key) || catalog.at(key).at("slot") != id(piece, "_costume_slot_index"))
                throw Error("GALLERY_INVALID_PIECES");
            list.push_back(ref);
        }
    }
    const auto& state = ctx.change("gallery.outfit", {{"avatarId", who}, {"sequence", seq}, {"pieces", list}});
    return {{"save_request_id", seq}, {"avatar_guid", std::to_string(who)},
            {"data_index", state.at("gallery").at("activeSlot")}};
}
} // namespace

Json gallery_packet(Context& ctx) {
    if (section(ctx.players.catalog(), "gallery").empty()) throw Error("GALLERY_DISABLED");
    if (ctx.request == "GetBeyondGachaInfoReq") return album(ctx);
    if (ctx.request == "_BeyondDoGachaReq") return collect(ctx);
    if (ctx.request == "_GetBeyondPlayerInfoReq") return player(ctx, false);
    if (ctx.request == "_GetBeyondPlayerSocialInfoReq") return player(ctx, true);
    if (ctx.request == "BeyondEnterDefaultHallReq") return enter(ctx);
    if (ctx.request == "BeyondSaveCostumeReq") return outfit(ctx);
    if (ctx.request == "BeyondChangeHallAvatarReq") {
        fields(ctx.in, {"avatar_guid"});
        const auto avatar = identifier(ctx.in.at("avatar_guid").get_ref<const std::string&>());
        ctx.change("gallery.avatar", {{"avatarId", avatar}});
        return {{"avatar_guid", std::to_string(avatar)}};
    }
    if (ctx.request == "SetBeyondProfilePictureReq") {
        fields(ctx.in, {}, {"profile_picture_id"});
        const auto picture = domain::number(ctx.in.value("profile_picture_id", Json(0)));
        ctx.change("gallery.picture", {{"pictureId", picture}});
        return {{"profile_picture_id", picture}};
    }
    const bool create = ctx.request == "_BeyondCreateHallReq";
    if (create) {
        fields(ctx.in, {"slot_id", "template_id"}, {"_auth_mode"});
        if (ctx.in.contains("_auth_mode") && ctx.in.at("_auth_mode") != "_BeyondHallAuthMode_HALL_AUTH_MODE_ONLY_INVITE")
            throw Error("GALLERY_PRIVATE_ONLY");
    } else if (ctx.request == "BeyondHallSwitchSceneTemplateReq") {
        fields(ctx.in, {"slot_id", "template_id"});
    } else throw Error("UNSUPPORTED_PACKET");
    const auto slot = id(ctx.in, "slot_id");
    ctx.change(create ? "gallery.create" : "gallery.template",
               {{"slotId", slot}, {"templateId", id(ctx.in, "template_id")}});
    if (!create) return Json::object();
    const auto hall = static_cast<std::int64_t>(ctx.uid) * 8 + slot;
    return {{"created_hall_guid", std::to_string(hall)}};
}
} // namespace io::xiaohua::protocol::handlers
