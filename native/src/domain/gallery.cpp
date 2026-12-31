#include <io/xiaohua/domain/gallery.hpp>
#include <io/xiaohua/domain/rule_data.hpp>

#include <map>
#include <set>

namespace io::xiaohua::domain::gallery {
namespace {
using rule_data::fields;
using rule_data::section;
constexpr auto unchanged = "GALLERY_UNCHANGED";

std::string key(const Json& value) { return std::to_string(positive(value)); }

void reference(const Json& source, const Json& card) {
    fields(card, {"scheduleId", "itemId"});
    const auto& schedules = section(section(source, "draws"), "schedules");
    const auto& cards = section(section(schedules, key(card.at("scheduleId"))), "cards");
    if (!cards.contains(key(card.at("itemId")))) throw Error("GALLERY_UNKNOWN_CARD");
}

bool owns(const Json& state, const Json& card) {
    const auto& albums = section(section(state, "draws"), "albums");
    const auto& list = section(section(albums, key(card.at("scheduleId"))), "owned");
    return number(list.value(key(card.at("itemId")), Json(0))) > 0;
}

void check_avatar(const Json& state, const Json& id) {
    const auto& avatars = section(section(state, "world"), "avatars");
    if (!avatars.contains(key(id))) throw Error("AVATAR_NOT_OWNED");
}

std::string slot_key(const Json& config, const Json& slot) {
    return std::to_string(number(slot, 1, positive(config.at("slotCount"))));
}

void check_template(const Json& config, const Json& id) {
    if (!config.at("templates").contains(key(id))) throw Error("GALLERY_UNKNOWN_TEMPLATE");
}

Json ordered(const Json& state, const Json& config, const Json& pieces) {
    if (!pieces.is_array() || pieces.size() > 4) throw Error("GALLERY_INVALID_PIECES");
    std::map<int, int> by_slot;
    for (const auto& id : pieces) {
        const auto& parts = config.at("pieces");
        const auto ref = key(id);
        if (!parts.contains(ref)) throw Error("GALLERY_UNKNOWN_PIECE");
        const auto& item = parts.at(ref);
        if (item.contains("card") && !owns(state, item.at("card"))) throw Error("GALLERY_PIECE_LOCKED");
        if (!by_slot.emplace(positive(item.at("slot")), positive(id)).second)
            throw Error("GALLERY_DUPLICATE_SLOT");
    }
    auto list = Json::array();
    for (const auto& [slot, id] : by_slot) list.push_back(id);
    return list;
}

void choose(Json& data, const Json& config, const Json& args, bool create) {
    if (create) fields(args, {"slotId", "templateId"});
    else fields(args, {"slotId"});
    const auto& id = args.at("slotId");
    const auto key = slot_key(config, id);
    auto& slots = data.at("slots");
    if (create) {
        if (slots.contains(key)) throw Error("GALLERY_SLOT_USED");
        check_template(config, args.at("templateId"));
        slots[key] = {{"templateId", args.at("templateId")}, {"pieces", Json::array()}};
    } else {
        if (!slots.contains(key)) throw Error("GALLERY_SLOT_EMPTY");
        check_template(config, slots.at(key).at("templateId"));
    }
    // Reopening the same hall after leaving it does not revoke the exhibit.
    if (data.contains("exhibit") && data.at("exhibit").at("slotId") != id) data.erase("exhibit");
    data["activeSlot"] = id;
}

Json& current(Json& data, const Json& config) {
    if (!data.contains("activeSlot")) throw Error("GALLERY_CLOSED");
    const auto slot = slot_key(config, data.at("activeSlot"));
    if (!data.at("slots").contains(slot)) throw Error("GALLERY_SLOT_EMPTY");
    return data.at("slots").at(slot);
}

void publish(Json& data, const Json& state, const Json& rules, const Json& args) {
    fields(args, {"visible"});
    if (!args.at("visible").is_boolean()) throw Error("INVALID_PARAMETERS");
    if (args.at("visible") == false) {
        if (!data.erase("exhibit")) throw Error(unchanged);
        return;
    }
    const auto& config = rules.at("gallery");
    const auto& room = current(data, config);
    if (!room.contains("avatarId")) throw Error("GALLERY_NO_AVATAR");
    const auto& home = section(state, "housing");
    if (!home.contains("mode")) throw Error("HOME_REQUIRED");
    if (home.at("mode") != "view") throw Error("HOME_EDIT_ACTIVE");
    check_avatar(state, room.at("avatarId"));
    check_template(config, room.at("templateId"));
    Json card{{"slotId", data.at("activeSlot")}, {"templateId", room.at("templateId")},
              {"avatarId", room.at("avatarId")}, {"pieces", ordered(state, config, room.at("pieces"))}};
    if (room.contains("card")) {
        reference(rules, room.at("card"));
        if (!owns(state, room.at("card"))) throw Error("GALLERY_CARD_LOCKED");
        card["card"] = room.at("card");
    }
    if (data.contains("pictureId")) {
        check_avatar(state, data.at("pictureId"));
        card["pictureId"] = data.at("pictureId");
    }
    if (section(data, "exhibit") == card) throw Error(unchanged);
    data["exhibit"] = std::move(card);
}

void customize(Json& data, const Json& state, const Json& rules, std::string_view action, const Json& args) {
    const auto& config = rules.at("gallery");
    auto& room = current(data, config);
    if (action == "gallery.template") {
        fields(args, {"slotId", "templateId"});
        slot_key(config, args.at("slotId"));
        if (args.at("slotId") != data.at("activeSlot")) throw Error("GALLERY_STALE");
        check_template(config, args.at("templateId"));
        if (room.at("templateId") == args.at("templateId")) throw Error(unchanged);
        room["templateId"] = args.at("templateId");
    } else if (action == "gallery.avatar") {
        fields(args, {"avatarId"});
        check_avatar(state, args.at("avatarId"));
        if (room.value("avatarId", Json(0)) == args.at("avatarId")) throw Error(unchanged);
        room["avatarId"] = args.at("avatarId");
        room["pieces"] = Json::array();
    } else if (action == "gallery.picture") {
        fields(args, {"pictureId"});
        const auto id = number(args.at("pictureId"));
        if (data.value("pictureId", Json(0)) == id) throw Error(unchanged);
        if (id) {
            check_avatar(state, args.at("pictureId"));
            data["pictureId"] = id;
        } else data.erase("pictureId");
    } else if (action == "gallery.card") {
        if (args.is_object() && args.empty()) {
            if (!room.erase("card")) throw Error(unchanged);
        } else {
            reference(rules, args);
            if (!owns(state, args)) throw Error("GALLERY_CARD_LOCKED");
            if (section(room, "card") == args) throw Error(unchanged);
            room["card"] = args;
        }
    } else if (action == "gallery.outfit") {
        fields(args, {"avatarId", "sequence", "pieces"});
        if (!room.contains("avatarId")) throw Error("GALLERY_NO_AVATAR");
        check_avatar(state, args.at("avatarId"));
        const auto sequence = number(data.at("sequence"), 1, INT32_MAX - 1);
        if (args.at("avatarId") != room.at("avatarId") || positive(args.at("sequence")) != sequence)
            throw Error("GALLERY_STALE");
        auto pieces = ordered(state, config, args.at("pieces"));
        if (room.at("pieces") == pieces) throw Error(unchanged);
        room["pieces"] = std::move(pieces);
        data["sequence"] = sequence + 1;
    } else throw Error("UNKNOWN_ACTION");
    data.erase("exhibit");
}
} // namespace

void validate(const Json& rules) {
    if (!rules.contains("gallery")) return;
    const auto& config = rules.at("gallery");
    fields(config, {"slotCount", "templates", "pieces"});
    number(config.at("slotCount"), 1, 4);
    const auto& templates = section(config, "templates");
    const auto& pieces = section(config, "pieces");
    if (templates.empty() || templates.size() > 32 || pieces.empty() || pieces.size() > 256)
        throw Error("INVALID_GALLERY");
    for (const auto& [id, spec] : templates.items()) {
        identifier(id);
        fields(spec, {"name", "sceneId"});
        text(spec.at("name"), 40);
        positive(spec.at("sceneId"));
    }
    for (const auto& [id, spec] : pieces.items()) {
        identifier(id);
        fields(spec, {"name", "slot"}, {"card"});
        text(spec.at("name"), 40);
        number(spec.at("slot"), 1, 4);
        if (spec.contains("card")) reference(rules, spec.at("card"));
    }
}

Json catalog(const Json& rules) { return section(rules, "gallery"); }

bool apply(Json& state, std::string_view action, const Json& args, const Json& rules,
           std::int64_t, bool admin) {
    if (!action.starts_with("gallery.")) return false;
    if (admin) throw Error("PLAYER_ONLY");
    auto data = section(state, "gallery");
    if (data.empty()) data = {{"slots", Json::object()}, {"sequence", 1}};
    // Hiding a previously shared card remains possible after the module is
    // removed from the rules or the owner's active room has been retired.
    if (action == "gallery.publish" && args.is_object() && args.value("visible", Json(nullptr)) == false) {
        publish(data, state, rules, args);
    } else {
        if (!rules.contains("gallery")) throw Error("GALLERY_DISABLED");
        const auto& config = rules.at("gallery");
        if (action == "gallery.create" || action == "gallery.enter") {
            choose(data, config, args, action == "gallery.create");
        } else if (action == "gallery.leave") {
            fields(args, {});
            if (!data.erase("activeSlot")) throw Error("GALLERY_CLOSED");
        } else if (action == "gallery.publish") {
            publish(data, state, rules, args);
        } else {
            customize(data, state, rules, action, args);
        }
    }
    state["gallery"] = std::move(data);
    return true;
}

Json exhibit(const Json& card) {
    fields(card, {"slotId", "templateId", "avatarId", "pieces"}, {"pictureId", "card"});
    number(card.at("slotId"), 1, 4);
    positive(card.at("templateId"));
    positive(card.at("avatarId"));
    if (card.contains("pictureId")) positive(card.at("pictureId"));
    if (card.contains("card")) {
        const auto& entry = card.at("card");
        fields(entry, {"scheduleId", "itemId"});
        positive(entry.at("scheduleId"));
        positive(entry.at("itemId"));
    }
    const auto& pieces = card.at("pieces");
    if (!pieces.is_array() || pieces.size() > 4) throw Error("GALLERY_INVALID_PIECES");
    std::set<int> seen;
    for (const auto& id : pieces)
        if (!seen.insert(positive(id)).second) throw Error("GALLERY_INVALID_PIECES");
    return card;
}
} // namespace io::xiaohua::domain::gallery
