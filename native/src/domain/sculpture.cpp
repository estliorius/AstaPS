#include <io/xiaohua/domain/sculpture.hpp>
#include <io/xiaohua/domain/activity.hpp>
#include <io/xiaohua/domain/devices.hpp>
#include <io/xiaohua/domain/economy.hpp>
#include <io/xiaohua/domain/transit.hpp>
#include "collision.hpp"

#include <algorithm>
#include <set>
#include <tuple>

namespace io::xiaohua::domain::sculpture {
namespace {
using rule_data::fields;
using rule_data::section;
using collision::point;
constexpr std::int64_t first_handle = 1500000000;
constexpr std::int64_t last_handle = 1599999999;
constexpr std::size_t history_limit = 512;

std::string key(const Json& value) { return std::to_string(positive(value)); }
std::int64_t stamp(const Json& value) { return number(value, 0, UINT32_MAX); }

void validate_site(const Json& rules, const Json& site) {
    fields(site, {"name", "sceneId", "layerId", "position", "range"});
    text(site.at("name"), 48);
    const auto& scene = section(section(rules, "scenes"), key(site.at("sceneId")));
    if (scene.empty()) throw Error("UNKNOWN_SCENE");
    number(site.at("range"), 1, positive(scene.at("maxStep")));
    const auto& layers = section(section(rules, "transit"), "layers");
    const auto layer = key(site.at("layerId"));
    if (!layers.contains(layer) || layers.at(layer).at("sceneId") != site.at("sceneId")) throw Error("SCULPTURE_LAYER");
    const auto& position = site.at("position");
    const auto target = point(position);
    if (collision::distance_squared(point(scene.at("spawn")), target) > collision::square(positive(scene.at("radius"))))
        throw Error("OUTSIDE_SCENE");
    collision::Obstacles(scene).require_free(position);
    auto reserve = [&](const Json& pos) {
        if (pos == position) throw Error("SCULPTURE_SITE");
    };
    reserve(scene.at("spawn"));
    for (const auto& actor : section(scene, "entities")) reserve(actor.at("position"));
    for (const auto& area : section(section(rules, "hazards"), "water")) {
        if (area.at("sceneId") != site.at("sceneId")) continue;
        const collision::Box box{point(area.at("min")), point(area.at("max"))};
        if (box.intersects(target, target)) throw Error("SCULPTURE_SITE");
    }
    const auto& facilities = section(rules, "facilities");
    for (const auto& line : section(facilities, "vehicles"))
        if (line.at("sceneId") == site.at("sceneId"))
            for (const auto& stop : line.at("stations")) reserve(stop.at("position"));
    for (const auto* table : {&section(facilities, "chairs"), &section(facilities, "trees"), &section(rules, "bargains"),
                              &section(section(rules, "fireworks"), "schemes"), &section(rules, "devices")})
        for (const auto& item : *table)
            if (item.at("sceneId") == site.at("sceneId")) reserve(item.at("position"));
}

void check_actor(const Json& state, std::int64_t now) {
    if (now < 0 || now > UINT32_MAX) throw Error("INVALID_TIME");
    for (auto name : {"scene", "sculpture", "devices", "transit"})
        if (stamp(section(state, name).value("lastAt", Json(0))) > now) throw Error("CLOCK_ROLLBACK");
    if (!section(state, "scene").contains("sceneId")) throw Error("WRONG_SCENE");
    if (activity::battle_active(state)) throw Error("BATTLE_IN_PROGRESS");
    if (section(state, "hazards").contains("active")) throw Error("WATER_ACTIVE");
    const auto& facilities = section(state, "facilities");
    if (section(facilities, "chair").value("sitting", false) || section(facilities, "vehicle").value("aboard", false))
        throw Error("FACILITY_OCCUPIED");
}

const Json& model_for(const Json& state, const Json& config, const Json& model_id, std::int64_t now) {
    const auto id = key(model_id);
    const auto& models = config.at("models");
    if (!models.contains(id)) throw Error("UNKNOWN_MODEL");
    const auto& model = models.at(id);
    const auto& scene = state.at("scene");
    if (scene.at("sceneId") != model.at("sceneId")) throw Error("WRONG_SCENE");
    if (model.contains("requiresFlag") && section(scene, "flags").value(key(model.at("requiresFlag")), Json(false)) != true)
        throw Error("SCULPTURE_LOCKED");
    if (model.contains("requiresBuild")) {
        const auto& built = section(section(state, "sculpture"), "built");
        const auto required = key(model.at("requiresBuild"));
        if (!built.contains(required) || stamp(built.at(required)) > now) throw Error("SCULPTURE_LOCKED");
    }
    return model;
}

void reach(const Json& state, const Json& source, const Json& site, std::int64_t now) {
    const auto& scene = state.at("scene");
    if (scene.at("sceneId") != site.at("sceneId")) throw Error("WRONG_SCENE");
    if (transit::visible(state, source, now).value("layerId", Json(0)) != site.at("layerId"))
        throw Error("SCULPTURE_LAYER");
    const auto from = point(scene.at("position")), to = point(site.at("position"));
    if (collision::distance_squared(from, to) > collision::square(positive(site.at("range")))) throw Error("ENTITY_TOO_FAR");
    const auto overlay = devices::overlay(state, source, now);
    const auto& local = (overlay ? *overlay : source).at("scenes").at(key(site.at("sceneId")));
    if (collision::Obstacles(local).blocked(from, to)) throw Error("SCENE_OBSTRUCTED");
}

void select(Json& state, const Json& args, const Json& config, std::int64_t now) {
    fields(args, {"type", "modelId", "autoReplace"}, {"version"});
    const auto& model = model_for(state, config, args.at("modelId"), now);
    if (!args.at("autoReplace").is_boolean() || positive(args.at("type")) != model.at("type"))
        throw Error("INVALID_SCULPTURE");
    const auto type = key(model.at("type"));
    auto& selected = state.at("sculpture").at("selected");
    const Json entry{{"modelId", args.at("modelId")}, {"autoReplace", args.at("autoReplace")}};
    if (selected.contains(type) && selected.at(type) == entry) throw Error("SCULPTURE_UNCHANGED");
    selected[type] = entry;
}

std::string locate(const Json& config, const Json& scene, const Json& args) {
    const auto pos = point(args.at("position"));
    const auto layer = positive(args.at("layerId"));
    for (const auto& [id, site] : config.at("sites").items()) {
        if (scene.at("sceneId") == site.at("sceneId") && layer == site.at("layerId") &&
            point(site.at("position")) == pos) return id;
    }
    throw Error("SCULPTURE_SITE");
}

std::int64_t next_handle(const Json& state, const Json& rules) {
    const auto& data = state.at("sculpture");
    auto handle = number(data.value("lastEntityId", Json(first_handle)), first_handle, last_handle);
    const auto& scene = rules.at("scenes").at(key(state.at("scene").at("sceneId")));
    const auto& vehicle = section(section(state, "facilities"), "vehicle");
    do {
        if (handle == last_handle) throw Error("HISTORY_FULL");
        ++handle;
    } while (section(scene, "entities").contains(std::to_string(handle)) ||
             vehicle.value("entityId", Json(0)) == handle);
    return handle;
}

void build(Json& state, const Json& args, const Json& rules, const Json& config, std::int64_t now, Signals& signals) {
    fields(args, {"modelId", "layerId", "position", "iconId", "direction"}, {"replaceId", "version"});
    const auto& model = model_for(state, config, args.at("modelId"), now);
    const auto& icons = model.at("icons");
    if (number(args.at("direction"), 0, 270) % 90 ||
        std::find(icons.begin(), icons.end(), positive(args.at("iconId"))) == icons.end())
        throw Error("INVALID_SCULPTURE");
    auto& data = state.at("sculpture");
    const auto& selection = section(data.at("selected"), key(model.at("type")));
    if (selection.value("modelId", Json(0)) != args.at("modelId")) throw Error("SCULPTURE_NOT_SELECTED");
    const auto id = locate(config, state.at("scene"), args);
    const auto& site = config.at("sites").at(id);
    reach(state, rules, site, now);
    auto& works = data.at("works");
    if (works.contains(id)) {
        const auto& prior = works.at(id);
        if (!selection.at("autoReplace").get<bool>() || !args.contains("replaceId")) throw Error("SCULPTURE_OCCUPIED");
        if (positive(args.at("replaceId")) != prior.at("entityId")) throw Error("SCULPTURE_STALE");
        if (prior.at("modelId") == args.at("modelId") && prior.at("iconId") == args.at("iconId") &&
            prior.at("direction") == args.at("direction")) throw Error("SCULPTURE_UNCHANGED");
    } else if (args.contains("replaceId")) {
        throw Error("SCULPTURE_STALE");
    }
    if (stamp(data.value("readyAt", Json(0))) > now) throw Error("SCULPTURE_COOLDOWN");
    const auto ready = now + positive(config.at("cooldownSeconds"));
    if (ready > UINT32_MAX) throw Error("INVALID_TIME");
    auto& daily = data.at("daily");
    if (number(daily.at("count")) >= positive(config.at("dailyLimit"))) throw Error("LIMIT_REACHED");
    const auto model_id = key(args.at("modelId"));
    auto& built = data.at("built");
    if (!built.contains(model_id) && built.size() >= history_limit) throw Error("HISTORY_FULL");
    const auto handle = next_handle(state, rules);
    economy::consume(state, model.at("cost"));
    data["lastEntityId"] = handle;
    data["readyAt"] = ready;
    daily["count"] = number(daily.at("count")) + 1;
    works[id] = {{"version", config.at("version")}, {"siteId", identifier(id)}, {"entityId", handle},
                 {"modelId", args.at("modelId")}, {"sceneId", site.at("sceneId")}, {"layerId", site.at("layerId")},
                 {"position", site.at("position")}, {"direction", args.at("direction")}, {"iconId", args.at("iconId")},
                 {"createdAt", now}, {"liked", false}};
    if (!built.contains(model_id)) {
        built[model_id] = now;
        signals.push_back({"sculpture.build", identifier(model_id)});
    }
}

void interact(Json& state, const Json& args, const Json& rules, const Json& config, std::int64_t now, bool like) {
    if (like) fields(args, {"entityId"});
    else {
        fields(args, {"entityId", "sceneId"});
        if (positive(args.at("sceneId")) != state.at("scene").at("sceneId")) throw Error("WRONG_SCENE");
    }
    const auto id = positive(args.at("entityId"));
    auto& works = state.at("sculpture").at("works");
    const auto it = std::find_if(works.begin(), works.end(), [&](const auto& work) { return work.at("entityId") == id; });
    if (it == works.end()) throw Error("UNKNOWN_SCULPTURE");
    reach(state, rules, config.at("sites").at(it.key()), now);
    if (like) {
        if (it->at("liked").get<bool>()) throw Error("SCULPTURE_LIKED");
        (*it)["liked"] = true;
    } else {
        works.erase(it);
    }
}

void prepare(Json& data, const Json& config, std::int64_t now, bool selecting) {
    if (data.empty()) data = {{"built", Json::object()}};
    if (data.contains("definition") && data.at("definition") != config) {
        if (!selecting || positive(data.at("version")) >= positive(config.at("version"))) throw Error("SCULPTURE_STALE");
    }
    if (!data.contains("definition") || data.at("definition") != config) {
        // A new exhibition retires the old layout. Handles, collection
        // milestones, cooldown and daily usage always remain monotonic.
        data["definition"] = config;
        data["version"] = config.at("version");
        data["selected"] = Json::object();
        data["works"] = Json::object();
    }
    const auto day = economy::period(now, "daily");
    if (data.contains("daily") && number(data.at("daily").at("period")) > day) throw Error("CLOCK_ROLLBACK");
    if (!data.contains("daily") || data.at("daily").at("period") != day)
        data["daily"] = {{"period", day}, {"count", 0}};
    data["lastAt"] = now;
}
} // namespace

void validate(const Json& rules) {
    const auto& config = section(rules, "sculpture");
    if (config.empty()) return;
    fields(config, {"version", "dailyLimit", "cooldownSeconds", "sites", "models"});
    positive(config.at("version"));
    number(config.at("dailyLimit"), 1, 64);
    number(config.at("cooldownSeconds"), 1, 86400);
    const auto& sites = section(config, "sites");
    const auto& models = section(config, "models");
    if (sites.empty() || sites.size() > 32 || models.empty() || models.size() > 64) throw Error("INVALID_SCULPTURE");
    std::set<std::tuple<int, int, collision::Point>> positions;
    std::set<int> scenes;
    for (const auto& [id, site] : sites.items()) {
        identifier(id);
        validate_site(rules, site);
        const auto scene = positive(site.at("sceneId"));
        scenes.insert(scene);
        if (!positions.emplace(scene, positive(site.at("layerId")), point(site.at("position"))).second)
            throw Error("SCULPTURE_SITE");
    }
    const SignalSources sources(rules);
    for (const auto& [id, model] : models.items()) {
        identifier(id);
        fields(model, {"type", "name", "sceneId", "cost", "icons"}, {"requiresBuild", "requiresFlag"});
        text(model.at("name"), 48);
        positive(model.at("type"));
        if (!scenes.contains(positive(model.at("sceneId")))) throw Error("SCULPTURE_SITE");
        economy::validate_bundle(model.at("cost"), rules);
        if (model.contains("requiresFlag") && !sources.contains("scene.flag", positive(model.at("requiresFlag"))))
            throw Error("UNKNOWN_SCENE_FLAG");
        std::set<int> accepted;
        const auto& icons = model.at("icons");
        if (!icons.is_array() || icons.empty() || icons.size() > 3) throw Error("INVALID_SCULPTURE");
        for (const auto& icon : icons)
            if (!accepted.insert(static_cast<int>(number(icon, 1, 3))).second) throw Error("INVALID_SCULPTURE");
    }
    for (const auto& [id, model] : models.items()) {
        auto current = id;
        std::set<std::string> visited;
        while (models.at(current).contains("requiresBuild")) {
            if (!visited.insert(current).second) throw Error("SCULPTURE_CYCLE");
            current = key(models.at(current).at("requiresBuild"));
            if (!models.contains(current)) throw Error("UNKNOWN_MODEL");
        }
    }
}

Json catalog(const Json& rules) { return section(rules, "sculpture"); }

Json visible(const Json& state, const Json& source, std::int64_t now) {
    auto result = Json::array();
    const auto& data = section(state, "sculpture");
    const auto& config = section(source, "sculpture");
    const auto& scene = section(state, "scene");
    if (config.empty() || data.empty() || scene.empty() || data.at("definition") != config ||
        stamp(data.at("lastAt")) > now || stamp(scene.at("lastAt")) > now) return result;
    const auto layer = transit::visible(state, source, now).value("layerId", Json(0));
    for (const auto& work : data.at("works")) {
        if (work.at("sceneId") != scene.at("sceneId") || work.at("layerId") != layer) continue;
        const auto& model = config.at("models").at(key(work.at("modelId")));
        auto item = work;
        item["id"] = work.at("entityId");
        item["name"] = model.at("name");
        result.push_back(std::move(item));
    }
    return result;
}

bool apply(Json& state, std::string_view action, const Json& args, const Json& rules,
           std::int64_t now, bool admin, Signals& signals) {
    const bool selecting = action == "sculpture.select";
    if (!selecting && action != "sculpture.build" && action != "sculpture.remove" && action != "sculpture.like")
        return false;
    if (admin) throw Error("PLAYER_ONLY");
    const auto& config = section(rules, "sculpture");
    if (config.empty()) throw Error("SCULPTURE_DISABLED");
    if (args.contains("version") && positive(args.at("version")) != config.at("version")) throw Error("SCULPTURE_STALE");
    check_actor(state, now);
    auto next = state;
    prepare(next["sculpture"], config, now, selecting);
    if (selecting) select(next, args, config, now);
    else if (action == "sculpture.build") build(next, args, rules, config, now, signals);
    else interact(next, args, rules, config, now, action == "sculpture.like");
    state.swap(next);
    return true;
}
} // namespace io::xiaohua::domain::sculpture
