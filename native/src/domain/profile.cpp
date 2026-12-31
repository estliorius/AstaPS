#include <io/xiaohua/domain/profile.hpp>

#include <algorithm>
#include <chrono>
#include <set>

namespace io::xiaohua::domain::profile {
namespace {
const Json none = Json::array();
const Json empty = Json::object();

void fields(const Json& args, std::initializer_list<std::string_view> names) {
    if (!args.is_object() || args.size() != names.size() ||
        !std::all_of(names.begin(), names.end(), [&](auto key) { return args.contains(key); })) {
        throw Error("INVALID_PARAMETERS");
    }
}

Json ids(const Json& list, std::size_t limit) {
    if (!list.is_array() || list.size() > limit) throw Error("INVALID_SELECTION");
    std::set<std::int32_t> seen;
    for (const auto& id : list) {
        if (!seen.insert(positive(id)).second) throw Error("DUPLICATE_ID");
    }
    return list;
}

bool contains(const Json& list, std::int32_t id) {
    return std::find(list.begin(), list.end(), id) != list.end();
}

void include(Json& list, std::int32_t id) {
    if (contains(list, id)) return;
    if (list.size() >= max_unlocks) throw Error("UNLOCK_LIMIT");
    list.push_back(id);
}

const Json& section(const Json& parent, std::string_view key) {
    if (!parent.contains(key)) return empty;
    const auto& object = parent.at(key);
    if (!object.is_object()) throw Error("INVALID_PROFILE");
    return object;
}

void unlock(Json& profile, const std::string& type, std::int32_t id) {
    auto list = unlocked(profile, type);
    include(list, id);
    profile["unlocks"][type] = std::move(list);
}

void edit(Json& profile, const Json& args, bool admin) {
    if (!args.is_object() || args.empty()) throw Error("INVALID_PARAMETERS");
    for (const auto& [key, value] : args.items()) {
        if (key == "nickname") profile[key] = text(value, 16);
        else if (key == "signature") profile[key] = text(value, 140, true);
        else if (key == "level" && admin) profile[key] = number(value, 1, 255);
        else if (key == "avatarId" && admin) {
            profile[key] = positive(value);
            profile.erase("pictureId");
        } else if (key == "nameCard" && admin) {
            unlock(profile, "nameCard", positive(value));
            profile[key] = value;
        } else throw Error("UNSUPPORTED_PROFILE_FIELD");
    }
}

void birthday(Json& profile, const Json& args, bool admin) {
    fields(args, {"month", "day"});
    if (profile.contains("birthday") && !admin) throw Error("BIRTHDAY_ALREADY_SET");
    const auto m = static_cast<unsigned>(number(args.at("month"), 1, 12));
    const auto d = static_cast<unsigned>(number(args.at("day"), 1, 31));
    if (!std::chrono::month_day(std::chrono::month(m), std::chrono::day(d)).ok()) throw Error("INVALID_BIRTHDAY");
    profile["birthday"] = {{"month", m}, {"day", d}};
}

bool appearance_type(std::string_view kind) {
    return kind == "flyCloak" || kind == "costume" || kind == "traceEffect" || kind == "weaponSkin";
}

bool owned(const Json& state, std::int32_t id) {
    return section(section(state, "world"), "avatars").contains(std::to_string(id));
}
} // namespace

Json unlocked(const Json& profile, std::string_view type) {
    if (type != "nameCard" && type != "picture" && type != "frame" && !appearance_type(type))
        throw Error("INVALID_UNLOCK_TYPE");
    const auto& saved = section(profile, "unlocks");
    auto list = saved.contains(type) ? ids(saved.at(type), max_unlocks) : Json::array();
    // An imported profile may have a selected card but no unlock history.
    if (type == "nameCard" && profile.value("nameCard", 0) > 0) include(list, positive(profile.at("nameCard")));
    return list;
}

Json showcase(const Json& selection) {
    if (!selection.is_object()) throw Error("INVALID_PROFILE");
    const bool visible = selection.value("showAvatars", false);
    return {{"avatarIds", visible ? ids(selection.value("avatarIds", none), 12) : none},
            {"nameCardIds", ids(selection.value("nameCardIds", none), 9)}};
}

bool apply(Json& state, std::string_view action, const Json& args, bool admin) {
    if (action == "avatar.appearance") {
        fields(args, {"avatarId", "type", "id"});
        const auto avatar = positive(args.at("avatarId"));
        const auto& type = args.at("type").get_ref<const std::string&>();
        const auto id = static_cast<std::int32_t>(number(args.at("id")));
        if (!appearance_type(type)) throw Error("INVALID_APPEARANCE_TYPE");
        if (!owned(state, avatar)) throw Error("AVATAR_NOT_OWNED");
        if (id && !contains(unlocked(state.at("profile"), type), id)) throw Error("APPEARANCE_LOCKED");
        auto& target = state.at("world").at("avatars").at(std::to_string(avatar));
        if (id) target["appearance"][type] = id;
        else if (target.contains("appearance")) target.at("appearance").erase(type);
        return true;
    }
    if (!action.starts_with("profile.")) return false;
    auto& profile = state.at("profile");
    if (action == "profile.update") {
        edit(profile, args, admin);
    } else if (action == "profile.birthday") {
        birthday(profile, args, admin);
    } else if (action == "profile.unlock") {
        if (!admin) throw Error("ADMIN_REQUIRED");
        fields(args, {"type", "id"});
        unlock(profile, args.at("type").get_ref<const std::string&>(), positive(args.at("id")));
    } else if (action == "profile.nameCard") {
        fields(args, {"nameCardId"});
        const auto id = positive(args.at("nameCardId"));
        auto list = unlocked(profile, "nameCard");
        if (!contains(list, id)) throw Error("NAME_CARD_LOCKED");
        profile["unlocks"]["nameCard"] = std::move(list);
        profile["nameCard"] = id;
    } else if (action == "profile.frame") {
        fields(args, {"frameId"});
        const auto id = static_cast<std::int32_t>(number(args.at("frameId")));
        if (id && !contains(unlocked(profile, "frame"), id)) throw Error("FRAME_LOCKED");
        profile["frameId"] = id;
    } else if (action == "profile.picture") {
        fields(args, {"pictureId"});
        const auto id = positive(args.at("pictureId"));
        if (owned(state, id) || profile.at("avatarId") == id) {
            profile["avatarId"] = id;
            profile.erase("pictureId");
        } else {
            if (!contains(unlocked(profile, "picture"), id)) throw Error("PICTURE_LOCKED");
            profile["pictureId"] = id;
        }
    } else if (action == "profile.showAvatars") {
        fields(args, {"avatarIds", "visible"});
        const bool visible = args.at("visible").get<bool>();
        auto list = ids(args.at("avatarIds"), 12);
        for (const auto& id : list) if (!owned(state, positive(id))) throw Error("AVATAR_NOT_OWNED");
        profile["showcase"]["avatarIds"] = std::move(list);
        profile["showcase"]["showAvatars"] = visible;
    } else if (action == "profile.showCards") {
        fields(args, {"nameCardIds"});
        const auto cards = unlocked(profile, "nameCard");
        auto list = ids(args.at("nameCardIds"), 9);
        for (const auto& id : list) if (!contains(cards, positive(id))) throw Error("NAME_CARD_LOCKED");
        profile["showcase"]["nameCardIds"] = std::move(list);
    } else if (action == "profile.emoji") {
        fields(args, {"emojiIds", "setIds"});
        profile["emoji"] = {{"emojiIds", ids(args.at("emojiIds"), 100)}, {"setIds", ids(args.at("setIds"), 32)}};
    } else return false;
    return true;
}
} // namespace io::xiaohua::domain::profile
