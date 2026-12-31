#include "play_commands.hpp"

namespace io::xiaohua::client::detail::commands {
namespace {
constexpr std::int64_t max_safe = 9007199254740991LL;

std::int64_t visit_id(const std::string& word) {
    std::int64_t value{};
    const auto end = word.data() + word.size();
    const auto [pos, ec] = std::from_chars(word.data(), end, value);
    if (pos != end || ec != std::errc{} || value < 1 || value > max_safe || std::to_string(value) != word) invalid();
    return value;
}

std::int64_t natural(const Json& value, std::int64_t upper = INT32_MAX) {
    require(value.is_number_unsigned() && value > 0 && value <= upper);
    return value.get<std::int64_t>();
}

// Rebuild the complete list of shareable fields. Never echo the source
// object, including its nested card, into a terminal or confirmation.
Json design(const Json& row) {
    Json out{{"templateId", natural(row.at("templateId"))}, {"pieces", Json::array()}};
    if (row.contains("avatarId")) out["avatarId"] = natural(row.at("avatarId"));
    const auto& pieces = row.at("pieces");
    require(pieces.is_array() && pieces.size() <= 4 && (pieces.empty() || out.contains("avatarId")));
    std::set<std::int64_t> seen;
    for (const auto& piece : pieces) {
        const auto id = natural(piece);
        require(seen.insert(id).second);
        out["pieces"].push_back(id);
    }
    if (row.contains("card")) {
        const auto& card = row.at("card");
        out["card"] = {{"scheduleId", natural(card.at("scheduleId"))}, {"itemId", natural(card.at("itemId"))}};
    }
    return out;
}

Json exhibit(const Json& row) {
    auto out = design(row);
    require(out.contains("avatarId"));
    out["slotId"] = natural(row.at("slotId"), 4);
    if (row.contains("pictureId")) out["pictureId"] = natural(row.at("pictureId"));
    return out;
}

Json visit_row(const Json& row, const char* expected = nullptr) {
    const auto& status = row.at("status");
    require((status == "pending" || status == "visiting") && (!expected || status == expected));
    return {{"uid", natural(row.at("uid"))}, {"visitId", natural(row.at("visitId"), max_safe)},
            {"expiresAt", natural(row.at("expiresAt"), max_safe)}, {"status", status}};
}
} // namespace

Command gallery(const std::vector<std::string>& words) {
    const auto& name = words.front();
    const auto n = words.size();
    auto slot = [&] { return integer(words.at(1), 1, 4); };
    if (n == 1 && name == "home.enter") return {name, "home.enter", Json::object()};
    if (n == 1 && name == "gallery.review") return {name, "player", Json::object(), false, false};
    if (n == 1 && name == "gallery.leave") return {name, "gallery.leave", Json::object()};
    if (n == 2 && name == "gallery.enter") return {name, "gallery.enter", {{"slotId", slot()}}};
    if (n == 3 && (name == "gallery.create" || name == "gallery.template"))
        return {name, name == "gallery.create" ? "gallery.create" : "gallery.template",
                {{"slotId", slot()}, {"templateId", integer(words[2])}}};
    if (n == 2 && name == "gallery.avatar") return {name, "gallery.avatar", {{"avatarId", integer(words[1])}}};
    if (n == 2 && name == "gallery.picture") return {name, "gallery.picture", {{"pictureId", integer(words[1], 0)}}};
    if (n == 2 && name == "gallery.card" && words[1] == "clear") return {name, "gallery.card", Json::object()};
    if (n == 3 && name == "gallery.card")
        return {name, "gallery.card", {{"scheduleId", integer(words[1])}, {"itemId", integer(words[2])}}};
    if (n >= 4 && n <= 7 && name == "gallery.outfit") {
        auto pieces = Json::array();
        if (n != 4 || words[3] != "clear") {
            std::set<std::int32_t> seen;
            for (std::size_t i = 3; i < n; ++i) {
                const auto id = integer(words[i]);
                if (!seen.insert(id).second) invalid();
                pieces.push_back(id);
            }
        }
        return {name, "gallery.outfit", {{"avatarId", integer(words[1])}, {"sequence", integer(words[2], 1, INT32_MAX - 1)},
                                        {"pieces", pieces}}};
    }
    if (n == 3 && name == "gallery.publish" && words[2] == "confirm")
        return {name, "gallery.publish", {{"visible", true}}, false, true, slot()};
    if (n == 1 && name == "gallery.hide") return {name, "gallery.publish", {{"visible", false}}};
    if (n == 1 && name == "visit.list") return {name, "visit.list", Json::object(), false, false};
    if (n == 2 && name == "visit.request") return {name, "visit.request", {{"targetUid", integer(words[1])}}};
    if (n == 3 && (name == "visit.layout" || name == "visit.leave" || name == "visit.kick")) {
        const auto* op = name == "visit.layout" ? "visit.layout" : name == "visit.leave" ? "visit.leave" : "visit.kick";
        return {name, op, {{"targetUid", integer(words[1])}, {"visitId", visit_id(words[2])}}, false,
                name != "visit.layout"};
    }
    if (n == 4 && name == "visit.respond" && (words[3] == "accept" || words[3] == "reject"))
        return {name, "visit.respond", {{"targetUid", integer(words[1])}, {"visitId", visit_id(words[2])},
                                        {"accept", words[3] == "accept"}}};
    invalid();
}

Json gallery_result(const Command& cmd, const Json& state) {
    const bool ready = state.contains("housing") && state.at("housing").at("mode") == "view";
    if (cmd.name == "home.enter") return {{"homeReady", ready}};
    if (cmd.name == "gallery.review" && !state.contains("gallery"))
        return {{"homeReady", ready}, {"canPublish", false}, {"slots", Json::object()}, {"sequence", 1}};
    const auto& data = state.at("gallery");
    const auto& slots = data.at("slots");
    require(slots.is_object() && slots.size() <= 4);
    Json out{{"sequence", natural(data.at("sequence"))}, {"slots", Json::object()}, {"homeReady", ready}};
    for (const auto& [key, row] : slots.items()) {
        require(key.size() == 1 && key[0] >= '1' && key[0] <= '4');
        out["slots"][key] = design(row);
    }
    if (data.contains("exhibit")) out["exhibit"] = exhibit(data.at("exhibit"));
    if (data.contains("pictureId")) out["pictureId"] = natural(data.at("pictureId"));
    if (data.contains("activeSlot")) {
        const auto slot = natural(data.at("activeSlot"), 4);
        const auto key = std::to_string(slot);
        require(slots.contains(key));
        auto draft = out.at("slots").at(key);
        draft["slotId"] = slot;
        if (out.contains("pictureId")) draft["pictureId"] = out.at("pictureId");
        out["draft"] = std::move(draft);
        if (out.contains("exhibit")) require(out.at("exhibit") == out.at("draft"));
    }
    out["canPublish"] = ready && out.contains("draft") && out.at("draft").contains("avatarId") &&
                        !out.contains("exhibit");
    if (cmd.name == "gallery.review" || cmd.name == "gallery.publish") return out;
    if (cmd.name == "gallery.leave") require(!out.contains("draft"));
    else if (cmd.name == "gallery.hide") require(!out.contains("exhibit"));
    else {
        const auto& draft = out.at("draft");
        for (const auto* key : {"slotId", "templateId", "avatarId"})
            if (cmd.args.contains(key)) require(draft.at(key) == cmd.args.at(key));
        if (cmd.name != "gallery.enter") require(!out.contains("exhibit"));
        if (cmd.name == "gallery.avatar") require(draft.at("pieces").empty());
        if (cmd.name == "gallery.picture") require(draft.value("pictureId", Json(0)) == cmd.args.at("pictureId"));
        if (cmd.name == "gallery.card") require(draft.value("card", Json::object()) == cmd.args);
        if (cmd.name == "gallery.outfit") {
            const auto& actual = draft.at("pieces");
            const auto& expected = cmd.args.at("pieces");
            require(std::is_permutation(actual.begin(), actual.end(), expected.begin(), expected.end()) &&
                    out.at("sequence") == cmd.args.at("sequence").get<std::int64_t>() + 1);
        }
    }
    return out;
}

Json visit_result(const Command& cmd, const Json& data) {
    if (cmd.name == "visit.list") {
        Json out = Json::object();
        for (const auto* key : {"incoming", "visitors"}) {
            const bool pending = std::string_view(key) == "incoming";
            const auto& rows = data.at(key);
            require(rows.is_array() && rows.size() <= (pending ? 16U : 4U));
            out[key] = Json::array();
            for (const auto& row : rows) out[key].push_back(visit_row(row, pending ? "pending" : "visiting"));
        }
        if (data.contains("outgoing")) out["outgoing"] = visit_row(data.at("outgoing"));
        return out;
    }
    const auto& peer = cmd.args.at("targetUid");
    if (cmd.name == "visit.request") {
        auto row = visit_row(data);
        require(row.at("uid") == peer);
        return row;
    }
    const auto& id = cmd.args.at("visitId");
    if (cmd.name == "visit.layout") {
        require(natural(data.at("ownerUid")) == peer && natural(data.at("visitId"), max_safe) == id);
        return {{"exhibit", data.contains("exhibit") ? exhibit(data.at("exhibit")) : Json(nullptr)}};
    }
    require(natural(data.at("targetUid")) == peer);
    const char* status = "ended";
    if (cmd.name == "visit.respond") {
        require(natural(data.at("visitId"), max_safe) == id);
        status = cmd.args.at("accept") == true ? "visiting" : "declined";
    } else require(cmd.name == "visit.leave" || cmd.name == "visit.kick");
    require(data.at("status") == status);
    return {{"uid", peer}, {"visitId", id}, {"status", status}};
}

} // namespace io::xiaohua::client::detail::commands
