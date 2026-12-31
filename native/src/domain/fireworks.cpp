#include <io/xiaohua/domain/fireworks.hpp>
#include <io/xiaohua/domain/activity.hpp>
#include <io/xiaohua/domain/devices.hpp>
#include <io/xiaohua/domain/economy.hpp>
#include "collision.hpp"
#include "quantities.hpp"

#include <algorithm>
#include <set>

namespace io::xiaohua::domain::fireworks {
namespace {
using rule_data::fields;
using rule_data::section;
using collision::point;
constexpr std::int64_t last_second = 253402300799;
constexpr std::size_t max_history = 512;

std::string key(const Json& value) { return std::to_string(positive(value)); }
std::int64_t stamp(const Json& value) { return number(value, 0, last_second); }

std::set<int> choices(const Json& list, int max) {
    if (!list.is_array() || list.empty() || list.size() > static_cast<std::size_t>(max))
        throw Error("INVALID_EFFECT");
    std::set<int> result;
    for (const auto& n : list)
        if (!result.insert(static_cast<int>(number(n, 1, max))).second) throw Error("INVALID_EFFECT");
    return result;
}

void validate_slots(const Json& slots, std::set<int>& effects) {
    if (!slots.is_array() || slots.size() < 2 || slots.size() > 6) throw Error("INVALID_EFFECT");
    // The lowest reachable height leaves every feasible next height open.
    // A single reachable color forces the next slot to use a different one.
    int height = 0;
    std::set<int> reachable;
    for (const auto& slot : slots) {
        fields(slot, {"effectId", "name", "colors", "heights", "sizes"});
        if (!effects.insert(positive(slot.at("effectId"))).second) throw Error("INVALID_EFFECT");
        text(slot.at("name"), 32);
        choices(slot.at("sizes"), 3);
        auto colors = choices(slot.at("colors"), 6);
        if (reachable.size() == 1) colors.erase(*reachable.begin());
        if (colors.empty()) throw Error("FIREWORKS_PATTERN");
        reachable.swap(colors);
        const auto heights = choices(slot.at("heights"), 6);
        const auto next = heights.upper_bound(height);
        if (next == heights.end()) throw Error("FIREWORKS_PATTERN");
        height = *next;
    }
}

void validate_site(const Json& rules, const Json& spec) {
    const auto& scene = section(section(rules, "scenes"), key(spec.at("sceneId")));
    if (scene.empty()) throw Error("UNKNOWN_SCENE");
    number(spec.at("range"), 1, positive(scene.at("maxStep")));
    const auto target = point(spec.at("position"));
    if (collision::distance_squared(point(scene.at("spawn")), target) > collision::square(positive(scene.at("radius"))))
        throw Error("OUTSIDE_SCENE");
    collision::Obstacles(scene).require_free(spec.at("position"));
    for (const auto& entity : section(scene, "entities"))
        if (entity.at("position") == spec.at("position")) throw Error("FIREWORKS_SITE_CONFLICT");
    for (const auto& area : section(section(rules, "hazards"), "water")) {
        if (area.at("sceneId") != spec.at("sceneId")) continue;
        const collision::Box water{point(area.at("min")), point(area.at("max"))};
        if (water.intersects(target, target)) throw Error("FIREWORKS_SITE_CONFLICT");
    }
}

void check_site(const Json& state, const Json& source, const Json& spec, std::int64_t now) {
    if (now < 0 || now > last_second) throw Error("INVALID_TIME");
    for (auto name : {"fireworks", "scene", "devices"})
        if (stamp(section(state, name).value("lastAt", Json(0))) > now) throw Error("CLOCK_ROLLBACK");
    const auto& scene = section(state, "scene");
    if (scene.value("sceneId", Json(0)) != spec.at("sceneId")) throw Error("WRONG_SCENE");
    if (activity::battle_active(state)) throw Error("BATTLE_IN_PROGRESS");
    if (section(state, "hazards").contains("active")) throw Error("WATER_ACTIVE");
    const auto& facilities = section(state, "facilities");
    if (section(facilities, "chair").value("sitting", false) || section(facilities, "vehicle").value("aboard", false))
        throw Error("FACILITY_OCCUPIED");
    if (spec.contains("requiresFlag") && section(scene, "flags").value(key(spec.at("requiresFlag")), Json(false)) != true)
        throw Error("FIREWORKS_LOCKED");
    const auto from = point(scene.at("position")), to = point(spec.at("position"));
    if (collision::distance_squared(from, to) > collision::square(positive(spec.at("range")))) throw Error("ENTITY_TOO_FAR");
    const auto adjusted = devices::overlay(state, source, now);
    const auto& local = (adjusted ? *adjusted : source).at("scenes").at(key(spec.at("sceneId")));
    if (collision::Obstacles(local).blocked(from, to)) throw Error("SCENE_OBSTRUCTED");
    const auto& show = section(section(state, "fireworks"), "show");
    if (!show.empty() && stamp(show.at("endsAt")) > now) throw Error("FIREWORKS_ACTIVE");
}

std::string scheme_for(const Json& schemes, int effect) {
    for (const auto& [id, scheme] : schemes.items())
        for (const auto& slot : scheme.at("slots"))
            if (effect == slot.at("effectId")) return id;
    throw Error("UNKNOWN_EFFECT");
}

void allowed(const Json& list, const Json& value) {
    if (std::find(list.begin(), list.end(), positive(value)) == list.end()) throw Error("INVALID_EFFECT");
}

void reform(Json& record, const Json& spec, const Json& args) {
    const auto id = key(args.at("effectId"));
    const auto& slots = spec.at("slots");
    const auto slot = std::find_if(slots.begin(), slots.end(), [&](const auto& s) {
        return s.at("effectId") == args.at("effectId");
    });
    if (slot == slots.end()) throw Error("UNKNOWN_EFFECT");
    allowed(slot->at("colors"), args.at("color"));
    allowed(slot->at("heights"), args.at("height"));
    allowed(slot->at("sizes"), args.at("size"));
    auto effect = args;
    effect.erase("version");
    auto& saved = record.at("slots");
    if (saved.contains(id) && saved.at(id) == effect) throw Error("FIREWORKS_UNCHANGED");
    saved[id] = std::move(effect);
}

// The wire list only confirms the operator-defined order. A caller cannot
// insert extra effects, submit a different palette or replay individual steps.
Json frames(const Json& record, const Json& spec, const Json& supplied) {
    const auto& slots = spec.at("slots");
    const auto& saved = record.at("slots");
    if (!supplied.is_array() || supplied.size() != slots.size()) throw Error("FIREWORKS_ORDER");
    auto result = Json::array();
    int color = 0, height = 0;
    for (std::size_t i = 0; i < slots.size(); ++i) {
        const auto& slot = slots.at(i);
        const auto id = key(slot.at("effectId"));
        if (key(supplied.at(i)) != id) throw Error("FIREWORKS_ORDER");
        if (!saved.contains(id)) throw Error("FIREWORKS_INCOMPLETE");
        const auto& effect = saved.at(id);
        if (effect.at("effectId") != slot.at("effectId")) throw Error("FIREWORKS_STALE");
        allowed(slot.at("colors"), effect.at("color"));
        allowed(slot.at("heights"), effect.at("height"));
        allowed(slot.at("sizes"), effect.at("size"));
        if (color == effect.at("color") || height >= positive(effect.at("height"))) throw Error("FIREWORKS_PATTERN");
        color = positive(effect.at("color"));
        height = positive(effect.at("height"));
        result.push_back(effect);
    }
    return result;
}

void launch(Json& state, Json& record, const Json& spec, const Json& args, std::int64_t now, Signals& signals) {
    if (stamp(record.value("readyAt", Json(0))) > now) throw Error("FIREWORKS_COOLDOWN");
    auto& daily = record.at("daily");
    if (number(daily.at("count")) >= positive(spec.at("dailyLimit"))) throw Error("LIMIT_REACHED");
    const auto repeat = number(args.at("repeat"), 1, positive(spec.at("maxRepeat")));
    allowed(spec.at("intervals"), args.at("interval"));
    const auto interval = positive(args.at("interval"));
    const auto sequence = frames(record, spec, args.at("effectIds"));
    const auto duration = repeat * interval * static_cast<std::int64_t>(sequence.size());
    const auto ready = now + duration + positive(spec.at("cooldownSeconds"));
    if (ready > last_second) throw Error("INVALID_TIME");
    const auto total = number(record.at("total"));
    if (total == INT32_MAX) throw Error("HISTORY_FULL");
    economy::consume(state, quantities::total(spec.at("cost"), repeat));
    state["fireworks"]["show"] = {{"schemeId", args.at("schemeId")}, {"sceneId", spec.at("sceneId")},
                                  {"position", spec.at("position")}, {"startedAt", now}, {"endsAt", now + duration},
                                  {"interval", interval}, {"repeat", repeat}, {"frames", sequence}};
    daily["count"] = number(daily.at("count")) + 1;
    record["total"] = total + 1;
    record["readyAt"] = ready;
    if (!record.contains("firstAt")) {
        record["firstAt"] = now;
        signals.push_back({"fireworks.launch", positive(args.at("schemeId"))});
    }
}
} // namespace

void validate(const Json& rules) {
    const auto& config = section(rules, "fireworks");
    if (config.empty()) return;
    fields(config, {"schemes"});
    const auto& schemes = section(config, "schemes");
    if (schemes.empty() || schemes.size() > 64) throw Error("INVALID_SCHEME");
    const SignalSources sources(rules);
    std::set<int> effects;
    for (const auto& [id, spec] : schemes.items()) {
        identifier(id);
        fields(spec, {"name", "version", "sceneId", "position", "range", "cost", "maxRepeat", "intervals",
                      "dailyLimit", "cooldownSeconds", "slots"}, {"requiresFlag"});
        text(spec.at("name"), 48);
        positive(spec.at("version"));
        validate_site(rules, spec);
        if (spec.contains("requiresFlag") && !sources.contains("scene.flag", positive(spec.at("requiresFlag"))))
            throw Error("UNKNOWN_SCENE_FLAG");
        number(spec.at("dailyLimit"), 1, 32);
        number(spec.at("cooldownSeconds"), 1, 86400);
        const auto repeats = number(spec.at("maxRepeat"), 1, 3);
        economy::validate_bundle(spec.at("cost"), rules);
        economy::validate_bundle(quantities::total(spec.at("cost"), repeats), rules);
        choices(spec.at("intervals"), 5);
        validate_slots(spec.at("slots"), effects);
    }
}

Json catalog(const Json& rules) { return section(rules, "fireworks"); }

Json visible(const Json& state, const Json& source, std::int64_t now) {
    const auto& data = section(state, "fireworks");
    const auto& show = section(data, "show");
    const auto& scene = section(state, "scene");
    if (show.empty() || scene.value("sceneId", Json(0)) != show.at("sceneId") ||
        now < stamp(data.at("lastAt")) || now < stamp(scene.at("lastAt")) ||
        now < stamp(show.at("startedAt")) || now >= stamp(show.at("endsAt"))) return Json::object();
    const auto& schemes = section(section(source, "fireworks"), "schemes");
    const auto id = key(show.at("schemeId"));
    if (!schemes.contains(id) || section(section(data, "records"), id).at("definition") != schemes.at(id))
        return Json::object();
    const auto offset = (now - stamp(show.at("startedAt"))) / positive(show.at("interval"));
    const auto& sequence = show.at("frames");
    if (!sequence.is_array() || sequence.empty() || sequence.size() > 6) throw Error("INVALID_EFFECT");
    const auto index = static_cast<std::size_t>(offset) % sequence.size();
    return {{"schemeId", show.at("schemeId")}, {"position", show.at("position")}, {"slot", index + 1},
            {"frame", sequence.at(index)}, {"endsAt", show.at("endsAt")}};
}

bool apply(Json& state, std::string_view action, const Json& args, const Json& rules,
           std::int64_t now, bool admin, Signals& signals) {
    const bool edit = action == "fireworks.reform";
    if (edit) fields(args, {"effectId", "color", "height", "size"}, {"version"});
    else if (action == "fireworks.launch") fields(args, {"schemeId", "effectIds", "repeat", "interval"}, {"version"});
    else return false;
    if (admin) throw Error("PLAYER_ONLY");
    const auto& schemes = section(section(rules, "fireworks"), "schemes");
    if (schemes.empty()) throw Error("FIREWORKS_DISABLED");
    const auto id = edit ? scheme_for(schemes, positive(args.at("effectId"))) : key(args.at("schemeId"));
    if (!schemes.contains(id)) throw Error("UNKNOWN_SCHEME");
    const auto& spec = schemes.at(id);
    if (args.contains("version") && positive(args.at("version")) != spec.at("version")) throw Error("FIREWORKS_STALE");
    check_site(state, rules, spec, now);
    auto next = state;
    auto& data = next["fireworks"];
    auto& records = data["records"];
    if (!records.contains(id) && records.size() >= max_history) throw Error("HISTORY_FULL");
    auto& record = records[id];
    if (record.empty()) {
        record = {{"total", 0}};
    } else if (record.at("definition") != spec &&
               (!edit || positive(record.at("version")) >= positive(spec.at("version")))) {
        throw Error("FIREWORKS_STALE");
    }
    // Updating the program clears only the editable palette, never the
    // first-launch receipt, quota or cooldown.
    if (!record.contains("definition") || record.at("definition") != spec) {
        record["version"] = spec.at("version");
        record["definition"] = spec;
        record["slots"] = Json::object();
    }
    const auto day = economy::period(now, "daily");
    if (record.contains("daily") && number(record.at("daily").at("period")) > day) throw Error("CLOCK_ROLLBACK");
    if (!record.contains("daily") || record.at("daily").at("period") != day)
        record["daily"] = {{"count", 0}, {"period", day}};
    data["lastAt"] = now;
    if (edit) reform(record, spec, args);
    else launch(next, record, spec, args, now, signals);
    state.swap(next);
    return true;
}
} // namespace io::xiaohua::domain::fireworks
