#include <io/xiaohua/domain/players.hpp>
#include <io/xiaohua/domain/beacons.hpp>
#include <io/xiaohua/domain/gallery.hpp>
#include <io/xiaohua/domain/advisor.hpp>
#include <io/xiaohua/domain/sculpture.hpp>
#include <io/xiaohua/domain/fireworks.hpp>
#include <io/xiaohua/domain/draws.hpp>
#include <io/xiaohua/domain/exchange.hpp>
#include <io/xiaohua/domain/transit.hpp>
#include <io/xiaohua/domain/reclamation.hpp>
#include <io/xiaohua/domain/estates.hpp>
#include <io/xiaohua/domain/resonance.hpp>
#include <io/xiaohua/domain/journal.hpp>
#include <io/xiaohua/domain/bargains.hpp>
#include <io/xiaohua/domain/devices.hpp>
#include <io/xiaohua/domain/objectives.hpp>
#include <io/xiaohua/domain/trials.hpp>
#include <io/xiaohua/domain/hazards.hpp>
#include <io/xiaohua/domain/residents.hpp>
#include <io/xiaohua/domain/activity.hpp>
#include <io/xiaohua/domain/facilities.hpp>
#include <io/xiaohua/domain/presets.hpp>
#include <io/xiaohua/domain/civic.hpp>
#include <io/xiaohua/domain/challenge.hpp>
#include <io/xiaohua/domain/supplies.hpp>
#include <io/xiaohua/domain/onboarding.hpp>
#include <io/xiaohua/domain/combat.hpp>
#include <io/xiaohua/domain/dungeons.hpp>
#include <io/xiaohua/domain/economy.hpp>
#include <io/xiaohua/domain/equipment.hpp>
#include <io/xiaohua/domain/expeditions.hpp>
#include <io/xiaohua/domain/field.hpp>
#include <io/xiaohua/domain/gear.hpp>
#include <io/xiaohua/domain/housing.hpp>
#include <io/xiaohua/domain/investigation.hpp>
#include <io/xiaohua/domain/markers.hpp>
#include <io/xiaohua/domain/navigation.hpp>
#include <io/xiaohua/domain/production.hpp>
#include <io/xiaohua/domain/profile.hpp>
#include <io/xiaohua/domain/progression.hpp>
#include <io/xiaohua/domain/scenes.hpp>
#include <io/xiaohua/domain/seasons.hpp>
#include <io/xiaohua/domain/stories.hpp>
#include <io/xiaohua/domain/tower.hpp>
#include <io/xiaohua/domain/training.hpp>
#include <io/xiaohua/domain/world.hpp>

#include <algorithm>
#include <string_view>

namespace io::xiaohua::domain {
namespace {
// The same table controls allowed rule sections, startup validation and
// public configuration. Validation order matters for cross-module references.
// Private event conditions are indexed by events::Events instead.
struct Section {
    std::string_view name;
    void (*validate)(const Json&);
    Json (*catalog)(const Json&);
};

constexpr Section sections[] = {
    {"economy", economy::validate, economy::catalog},
    {"world", world::validate, world::catalog},
    {"production", production::validate, production::catalog},
    {"expeditions", expeditions::validate, expeditions::catalog},
    {"equipment", equipment::validate, equipment::catalog},
    {"progression", progression::validate, progression::catalog},
    {"training", training::validate, training::catalog},
    {"combat", combat::validate, combat::catalog},
    {"scenes", scenes::validate, scenes::catalog},
    {"facilities", facilities::validate, facilities::catalog},
    {"field", field::validate, field::catalog},
    {"resonance", resonance::validate, resonance::catalog},
    {"dungeons", dungeons::validate, dungeons::catalog},
    {"stories", stories::validate, stories::catalog},
    {"tower", tower::validate, tower::catalog},
    {"onboarding", onboarding::validate, onboarding::catalog},
    {"supplies", supplies::validate, supplies::catalog},
    {"challenge", challenge::validate, challenge::catalog},
    {"civic", civic::validate, civic::catalog},
    {"residents", residents::validate, residents::catalog},
    {"hazards", hazards::validate, hazards::catalog},
    {"trials", trials::validate, trials::catalog},
    {"objectives", objectives::validate, objectives::catalog},
    {"devices", devices::validate, devices::catalog},
    {"bargains", bargains::validate, bargains::catalog},
    {"journal", journal::validate, journal::catalog},
    {"estates", estates::validate, estates::catalog},
    {"reclamation", reclamation::validate, reclamation::catalog},
    {"transit", transit::validate, transit::catalog},
    {"exchange", exchange::validate, exchange::catalog},
    {"draws", draws::validate, draws::catalog},
    {"fireworks", fireworks::validate, fireworks::catalog},
    {"sculpture", sculpture::validate, sculpture::catalog},
    {"gallery", gallery::validate, gallery::catalog},
    {"beacons", beacons::validate, beacons::catalog},
    {"investigation", investigation::validate, investigation::catalog},
    {"gear", gear::validate, gear::catalog},
    {"housing", housing::validate, housing::catalog},
    {"seasons", seasons::validate, seasons::catalog},
    {"navigation", navigation::validate, navigation::catalog},
};

struct Action {
    Json& state;
    std::string_view name;
    const Json& args;
    const Json& rules;
    std::int64_t now;
    bool admin;
    Signals& signals;
};

using RuleHandler = bool (*)(Json&, std::string_view, const Json&, const Json&, std::int64_t, bool);
template<RuleHandler fn> bool apply(const Action& cmd) {
    return fn(cmd.state, cmd.name, cmd.args, cmd.rules, cmd.now, cmd.admin);
}

using SignalHandler = bool (*)(Json&, std::string_view, const Json&, const Json&, std::int64_t, bool, Signals&);
template<SignalHandler fn> bool emit(const Action& cmd) {
    return fn(cmd.state, cmd.name, cmd.args, cmd.rules, cmd.now, cmd.admin, cmd.signals);
}

bool profile_action(const Action& cmd) {
    return profile::apply(cmd.state, cmd.name, cmd.args, cmd.admin);
}

bool avatar_action(const Action& cmd) {
    return profile_action(cmd) || apply<world::apply>(cmd) ||
           training::apply(cmd.state, cmd.name, cmd.args, cmd.rules, cmd.admin) || apply<progression::apply>(cmd);
}

struct Route {
    std::string_view prefix;
    bool (*run)(const Action&);
};

// Dispatch by the first component only. Each module still checks the full
// verb, exact arguments, authorization and limits before changing anything.
constexpr Route routes[] = {
    {"achievement", apply<world::apply>},
    {"advisor", apply<advisor::apply>},
    {"avatar", avatar_action},
    {"bargains", emit<bargains::apply>},
    {"beacons", emit<beacons::apply>},
    {"challenge", apply<challenge::apply>},
    {"civic", apply<civic::apply>},
    {"clock", apply<navigation::apply>},
    {"combat", emit<combat::apply>},
    {"compound", apply<production::apply>},
    {"craft", apply<economy::apply>},
    {"daily", apply<economy::apply>},
    {"devices", emit<devices::apply>},
    {"draws", apply<draws::apply>},
    {"dungeon", [](const Action& a) { return dungeons::apply(a.state, a.name, a.args, a.rules); }},
    {"equipment", apply<equipment::apply>},
    {"estates", apply<estates::apply>},
    {"exchange", emit<exchange::apply>},
    {"expedition", [](const Action& a) { return expeditions::apply(a.state, a.name, a.args, a.rules, a.now); }},
    {"facilities", emit<facilities::apply>},
    {"field", emit<field::apply>},
    {"fireworks", emit<fireworks::apply>},
    {"forge", apply<production::apply>},
    {"gallery", apply<gallery::apply>},
    {"gear", apply<gear::apply>},
    {"hazards", emit<hazards::apply>},
    {"home", apply<housing::apply>},
    {"inventory", apply<economy::apply>},
    {"investigation", apply<investigation::apply>},
    {"item", apply<economy::apply>},
    {"journal", apply<journal::apply>},
    {"mail", apply<economy::apply>},
    {"map", [](const Action& a) { return markers::apply(a.state, a.name, a.args); }},
    {"objective", apply<objectives::apply>},
    {"onboarding", apply<onboarding::apply>},
    {"player", apply<progression::apply>},
    {"presets", apply<presets::apply>},
    {"profile", profile_action},
    {"quest", apply<world::apply>},
    {"reclamation", apply<reclamation::apply>},
    {"residents", apply<residents::apply>},
    {"resonance", apply<resonance::apply>},
    {"scene", emit<scenes::apply>},
    {"sculpture", emit<sculpture::apply>},
    {"season", apply<seasons::apply>},
    {"shop", apply<economy::apply>},
    {"story", apply<stories::apply>},
    {"supplies", apply<supplies::apply>},
    {"team", apply<world::apply>},
    {"tower", emit<tower::apply>},
    {"transit", emit<transit::apply>},
    {"trials", apply<trials::apply>},
    {"waypoint", apply<world::apply>},
};

static_assert([] {
    for (std::size_t i = 1; i < std::size(routes); ++i)
        if (routes[i - 1].prefix >= routes[i].prefix) return false;
    for (std::size_t i = 0; i < std::size(sections); ++i)
        for (std::size_t j = 0; j < i; ++j)
            if (sections[i].name == sections[j].name) return false;
    return true;
}(), "action prefixes must be sorted and unique, rule sections must be unique");

// Convert successful legacy actions into the same trusted inputs used by
// the scene interpreter. No generic "progress" endpoint can forge a signal.
void progress(Json& state, std::string_view action, const Json& args, const Json& rules,
              std::int64_t now, Signals& signals) {
    if (action == "shop.buy" || action == "craft" || action == "item.use")
        signals.push_back({std::string(action), positive(args.at("id")), positive(args.value("count", Json(1)))});
    else if (action == "daily.claim") signals.push_back({"daily.claim", 1});
    else if (action == "story.claim") signals.push_back({"story.claim", positive(args.at("storyId"))});
    else if (action == "quest.claim") signals.push_back({"quest.claim", positive(args.at("questId"))});
    else if (action == "achievement.claim")
        signals.push_back({"achievement.claim", positive(args.at("achievementId"))});
    else if (action == "waypoint.teleport") signals.push_back({"waypoint.teleport", positive(args.at("pointId"))});

    const auto original = signals.size();
    for (std::size_t i = 0; i < original; ++i) {
        // The interpreter may append a flag event and reallocate the array.
        // Only the original domain events can invoke hooks in this action.
        const auto trigger = signals[i];
        scenes::react(state, trigger, rules, now, signals);
    }
    if (!signals.empty()) {
        objectives::after(state, signals, now);
        stories::after(state, signals, rules, now);
        progression::after(state, signals, rules, now);
        seasons::after(state, signals, rules, now);
        investigation::after(state, signals, rules, now);
    }
}
} // namespace

Rules::Rules(Json data) : data_(scenes::expand_scenarios(std::move(data))), events_(data_) {
    if (!data_.is_object()) throw Error("INVALID_RULES");
    for (const auto& [key, value] : data_.items()) {
        if (key != "events" && std::ranges::find(sections, key, &Section::name) == std::end(sections))
            throw Error("UNKNOWN_RULE_SECTION");
    }
    for (const auto& section : sections) section.validate(data_);
}

void Rules::apply(Json& state, std::string_view action, const Json& args, std::int64_t now, bool admin) const {
    if (!args.is_object() || action.empty() || action.size() > 64) throw Error("INVALID_ACTION");
    const auto prefix = action.substr(0, action.find('.'));
    hazards::before(state, action, args, data_, now);
    transit::before(state, action, args, data_, now);
    const bool starting = activity::starts_battle(action);
    if ((prefix == "scene" || prefix == "waypoint" || action == "story.deliver" ||
         (starting && action != "trials.enter")) && rule_data::section(state, "trials").contains("active"))
        throw Error("TRIAL_IN_PROGRESS");
    if (action == "quest.progress" && admin && args.contains("questId") &&
        objectives::managed(data_, state, args.at("questId"))) throw Error("OBJECTIVE_MANAGED");
    if ((starting || prefix == "team" || action == "scene.move" || action == "scene.interact" ||
         action == "scene.choose" || action == "scene.spawn") && facilities::occupied(state))
        throw Error("FACILITY_OCCUPIED");
    if (prefix == "facilities" && action != "facilities.stand" && action != "facilities.leave" &&
        action != "facilities.dismiss" && action != "facilities.exchange" && activity::battle_active(state))
        throw Error("BATTLE_IN_PROGRESS");
    if ((action == "tower.select" || action == "tower.enter") &&
        rule_data::section(state, "combat").contains("active")) throw Error("BATTLE_IN_PROGRESS");
    if (action == "combat.start" && rule_data::section(state, "tower").contains("active"))
        throw Error("BATTLE_IN_PROGRESS");
    if ((action == "combat.start" || action == "field.start" ||
         action == "tower.select" || action == "tower.enter") &&
        rule_data::section(state, "challenge").contains("active"))
        throw Error("CHALLENGE_IN_PROGRESS");
    if ((prefix == "scene" || prefix == "waypoint" || prefix == "team" || action == "combat.start" ||
         action == "tower.select" || action == "tower.enter" || action == "story.deliver") &&
        rule_data::section(state, "field").contains("active"))
        throw Error("FIELD_IN_PROGRESS");
    const auto route = std::ranges::lower_bound(routes, prefix, {}, &Route::prefix);
    Signals signals;
    // Restrict a temporary obstacle projection to actions that consume scene
    // geometry. Never mutate the shared configuration or another player's map.
    const bool needs_geometry = prefix == "scene" || prefix == "facilities" || prefix == "hazards" ||
                                prefix == "field" || prefix == "waypoint" || prefix == "resonance";
    const auto adjusted = needs_geometry ? devices::overlay(state, data_, now) : std::nullopt;
    if (route == std::end(routes) || route->prefix != prefix ||
        !route->run({state, action, args, adjusted ? *adjusted : data_, now, admin, signals}))
        throw Error("UNKNOWN_ACTION");
    if (action == "quest.accept") objectives::accept(state, args.at("questId"), data_, now);
    hazards::after(state, action, args, data_, now);
    facilities::after(state, action, signals);
    estates::after(state, action, data_, now);
    reclamation::after(state, action, data_, now, args);
    if (!admin) {
        events_.after(state, action, args, data_, now);
        progress(state, action, args, data_, now, signals);
    }
}

void Rules::clear_dungeon(Json& state, std::int32_t id, const Json& definition, std::int64_t room_id,
                          std::int64_t attempt, std::int32_t turns, std::int64_t now) const {
    dungeons::settle(state, id, definition, room_id, attempt, turns, data_, now);
    Signals signals{{"dungeon.clear", id}};
    if (definition.value("earnedRaid", false)) signals.push_back({"raid.perfect", id});
    if (definition.contains("earnedCoopPoint")) signals.push_back({"dungeon.coop", id});
    progress(state, {}, Json::object(), data_, now, signals);
}

Json Rules::catalog() const {
    auto result = Json::object();
    for (const auto& section : sections) result[section.name] = section.catalog(data_);
    return result;
}
} // namespace io::xiaohua::domain
