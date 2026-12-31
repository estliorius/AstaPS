#include <io/xiaohua/domain/onboarding.hpp>
#include <io/xiaohua/domain/economy.hpp>
#include <io/xiaohua/domain/profile.hpp>
#include <io/xiaohua/domain/rule_data.hpp>
#include <io/xiaohua/domain/world.hpp>

namespace io::xiaohua::domain::onboarding {
namespace {
using rule_data::fields;
using rule_data::section;
constexpr std::size_t max_starters = 16, max_tutorials = 128, max_receipts = 1024;

void start(Json& state, const Json& args, const Json& config, std::int64_t now, const Json& rules) {
    fields(args, {"avatarId"}, {"nickname"});
    const auto avatar = positive(args.at("avatarId"));
    const auto& starters = section(config, "starters");
    if (starters.empty()) throw Error("ONBOARDING_DISABLED");
    const auto choice = starters.find(std::to_string(avatar));
    if (choice == starters.end()) throw Error("UNKNOWN_STARTER");

    // Existing rosters may predate onboarding. Never replace an old team,
    // even if an incomplete import left it without an avatar record.
    const auto& saved = section(state, "onboarding");
    const auto& roster = section(state, "world");
    if (saved.contains("startedAt") || saved.contains("avatarId") || !section(roster, "avatars").empty() ||
        !section(roster, "teams").empty() || roster.contains("activeTeamId") || roster.contains("activeAvatarId"))
        throw Error("ALREADY_STARTED");

    // Keep even direct domain calls atomic if the bag is full or the name
    // fails validation. Only the selected ID crosses the privileged boundary.
    auto next = state;
    if (args.contains("nickname")) profile::apply(next, "profile.update", {{"nickname", args.at("nickname")}}, false);
    world::apply(next, "avatar.grant", {{"avatarId", avatar}}, rules, now, true);
    const auto& profile_data = next.at("profile");
    if (!profile_data.contains("pictureId") && profile_data.value("avatarId", Json(0)) == 0)
        profile::apply(next, "profile.picture", {{"pictureId", avatar}}, false);
    if (choice->contains("items")) economy::grant(next, choice->at("items"), rules);
    next["onboarding"]["avatarId"] = avatar;
    next["onboarding"]["startedAt"] = now;
    state.swap(next);
}

void tutorial(Json& state, const Json& args, const Json& config, std::int64_t now) {
    fields(args, {"tutorialId"});
    const auto key = std::to_string(positive(args.at("tutorialId")));
    if (!section(config, "tutorials").contains(key)) throw Error("UNKNOWN_TUTORIAL");
    if (section(section(state, "world"), "avatars").empty()) throw Error("EMPTY_ROSTER");
    const auto& receipts = section(section(state, "onboarding"), "tutorials");
    if (receipts.contains(key)) return;
    if (receipts.size() >= max_receipts) throw Error("TUTORIAL_HISTORY_FULL");
    state["onboarding"]["tutorials"][key] = now;
}
} // namespace

void validate(const Json& rules) {
    if (!rules.is_object()) throw Error("INVALID_RULES");
    const auto& config = section(rules, "onboarding");
    fields(config, {}, {"starters", "tutorials"});
    const auto& starters = section(config, "starters");
    const auto& tutorials = section(config, "tutorials");
    if (starters.size() > max_starters || tutorials.size() > max_tutorials) throw Error("ONBOARDING_LIMIT");
    for (const auto& [key, choice] : starters.items()) {
        identifier(key);
        fields(choice, {"name"}, {"items"});
        text(choice.at("name"), 64);
        if (choice.contains("items")) economy::validate_bundle(choice.at("items"), rules);
    }
    for (const auto& [key, tip] : tutorials.items()) {
        identifier(key);
        fields(tip, {"title", "text"});
        text(tip.at("title"), 64);
        text(tip.at("text"), 512);
    }
}

Json catalog(const Json& rules) {
    return section(rules, "onboarding");
}

bool apply(Json& state, std::string_view action, const Json& args, const Json& rules, std::int64_t now, bool) {
    if (action != "onboarding.start" && action != "onboarding.tutorial" && action != "onboarding.input") return false;
    if (now < 0 || now > 253402300799) throw Error("INVALID_TIME");
    const auto& config = section(rules, "onboarding");
    if (action == "onboarding.start") start(state, args, config, now, rules);
    else if (action == "onboarding.tutorial") tutorial(state, args, config, now);
    else {
        fields(args, {"inputType"});
        const auto& type = args.at("inputType");
        if (type != "keyboard" && type != "controller" && type != "touchscreen") throw Error("INVALID_INPUT_TYPE");
        section(state, "onboarding");
        state["onboarding"]["inputType"] = type;
    }
    return true;
}
} // namespace io::xiaohua::domain::onboarding
