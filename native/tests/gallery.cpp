#include "example_rules.hpp"
#include <io/xiaohua/domain/gallery.hpp>
#include <io/xiaohua/domain/rule_data.hpp>

using namespace io::xiaohua;
using namespace io::xiaohua::testing;
namespace display = domain::gallery;

namespace {
template<class F>
void reject(string_view code, F run, std::source_location at = std::source_location::current()) {
    try {
        run();
        require(false, at);
    } catch (const domain::Error& e) {
        if (code != e.what())
            throw std::runtime_error("Line " + std::to_string(at.line()) + " received " + e.what());
    }
}

Json config() { return examples({"gallery.json", "draws.json"}); }
const Json one{{"slotId", 1}, {"templateId", 981}};
const Json select{{"avatarId", 7}};
const Json reveal{{"visible", true}};
const Json hide{{"visible", false}};
const Json piece{{"avatarId", 7}, {"sequence", 1}, {"pieces", {9803, 9802}}};
const Json badge{{"scheduleId", 931}, {"itemId", 9301}};

void configuration() {
    display::validate(empty);
    const auto rules = config();
    display::validate(rules);
    require(display::catalog(rules) == rules.at("gallery"));
    auto bad = [&](const char* path, const Json& value, string_view code) {
        auto changed = rules;
        changed[Json::json_pointer(path)] = value;
        reject(code, [&] { display::validate(changed); });
    };
    bad("/gallery/templates/981/sceneId", 0, "OUT_OF_RANGE");
    bad("/gallery/pieces/9803/card/scheduleId", 971, "GALLERY_UNKNOWN_CARD");
    bad("/gallery/pieces/9803/card/itemId", 9999, "GALLERY_UNKNOWN_CARD");
    bad("/gallery/pieces/9801/slot", 5, "OUT_OF_RANGE");
    bad("/gallery/pieces", empty, "INVALID_GALLERY");
    bad("/gallery/slotCount", 5, "OUT_OF_RANGE");
}

void exercise() {
    auto source = config();
    Json state = {{"world", {{"avatars", {{"7", empty}, {"8", empty}}}}}};
    auto call = [&](string_view action, const Json& args) {
        require(display::apply(state, action, args, source, 1000, false));
    };
    auto denied = [&](string_view action, const Json& args, string_view code) {
        const auto prior = state;
        reject(code, [&] { call(action, args); });
        require(prior == state);
    };
    require(!display::apply(state, "home.enter", empty, source, 1000, false));
    denied("gallery.enter", {{"slotId", 1}}, "GALLERY_SLOT_EMPTY");
    denied("gallery.picture", {{"pictureId", 8}}, "GALLERY_CLOSED");
    denied("gallery.create", {{"slotId", 3}, {"templateId", 7}}, "GALLERY_UNKNOWN_TEMPLATE");
    call("gallery.create", one);
    denied("gallery.create", one, "GALLERY_SLOT_USED");
    denied("gallery.publish", reveal, "GALLERY_NO_AVATAR");
    denied("gallery.avatar", {{"avatarId", 88}}, "AVATAR_NOT_OWNED");
    call("gallery.avatar", select);
    denied("gallery.publish", reveal, "HOME_REQUIRED");
    state["housing"]["mode"] = "editing";
    denied("gallery.publish", reveal, "HOME_EDIT_ACTIVE");
    state["housing"]["mode"] = "view";
    call("gallery.picture", {{"pictureId", 8}});
    denied("gallery.card", badge, "GALLERY_CARD_LOCKED");
    denied("gallery.outfit", piece, "GALLERY_PIECE_LOCKED");
    state["draws"]["albums"]["931"]["owned"]["9301"] = 1;
    call("gallery.card", badge);
    auto wrong = piece;
    wrong["pieces"] = {9801, 9803};
    denied("gallery.outfit", wrong, "GALLERY_DUPLICATE_SLOT");
    wrong["pieces"] = {9801, 9801, 9801, 9801, 9801};
    denied("gallery.outfit", wrong, "GALLERY_INVALID_PIECES");
    call("gallery.outfit", piece);
    denied("gallery.outfit", piece, "GALLERY_STALE");
    wrong["pieces"] = {9802, 9803};
    wrong["sequence"] = 2;
    denied("gallery.outfit", wrong, "GALLERY_UNCHANGED");
    call("gallery.publish", reveal);
    const auto card = display::exhibit(state.at("gallery").at("exhibit"));
    require(card.size() == 6 && card.at("card") == badge && card.at("pictureId") == 8);
    require(card.at("pieces") == Json::array({9803, 9802}));
    auto leak = card;
    leak["private"] = "irrelevant";
    reject("INVALID_FIELDS", [&] { display::exhibit(leak); });
    leak = card;
    leak["pieces"] = {1, 1};
    reject("GALLERY_INVALID_PIECES", [&] { display::exhibit(leak); });
    leak = card;
    leak["card"]["items"] = empty;
    reject("INVALID_FIELDS", [&] { display::exhibit(leak); });
    denied("gallery.publish", reveal, "GALLERY_UNCHANGED");
    call("gallery.leave", empty);
    require(state.at("gallery").at("exhibit") == card);
    call("gallery.enter", {{"slotId", 1}});
    require(state.at("gallery").at("exhibit") == card);
    denied("gallery.template", {{"slotId", 2}, {"templateId", 981}}, "GALLERY_STALE");
    call("gallery.template", {{"slotId", 1}, {"templateId", 983}});
    require(!state.at("gallery").contains("exhibit"));
    call("gallery.publish", reveal);
    call("gallery.picture", {{"pictureId", 0}});
    require(!state.at("gallery").contains("exhibit"));
    call("gallery.publish", reveal);
    call("gallery.card", empty);
    require(!state.at("gallery").contains("exhibit"));
    call("gallery.publish", reveal);
    call("gallery.outfit", {{"avatarId", 7}, {"sequence", 2}, {"pieces", Json::array()}});
    require(!state.at("gallery").contains("exhibit"));
    call("gallery.publish", reveal);
    call("gallery.avatar", {{"avatarId", 8}});
    require(!state.at("gallery").contains("exhibit"));
    call("gallery.publish", reveal);
    call("gallery.create", {{"slotId", 3}, {"templateId", 982}});
    require(!state.at("gallery").contains("exhibit"));
    call("gallery.enter", {{"slotId", 1}});
    call("gallery.publish", reveal);
    call("gallery.leave", empty);
    source.erase("gallery");
    call("gallery.publish", hide);
    require(!state.at("gallery").contains("exhibit"));
    denied("gallery.enter", {{"slotId", 1}}, "GALLERY_DISABLED");
    require(state.at("world").at("avatars").at("7") == empty && !state.contains("inventory"));
}
} // namespace

int main() {
    configuration();
    exercise();
}
