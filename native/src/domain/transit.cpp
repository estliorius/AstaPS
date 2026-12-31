#include <io/xiaohua/domain/transit.hpp>
#include <io/xiaohua/domain/activity.hpp>
#include <io/xiaohua/domain/devices.hpp>
#include <io/xiaohua/domain/facilities.hpp>
#include "collision.hpp"

#include <algorithm>
#include <map>
#include <set>

namespace io::xiaohua::domain::transit {
namespace {
using rule_data::fields;
using rule_data::section;
constexpr std::int64_t last_second = 253402300799;
constexpr std::size_t max_history = 1024;

std::string key(const Json& value) { return std::to_string(positive(value)); }

const Json& track(const Json& config, const std::string& id) {
    const auto& tracks = config.at("tracks");
    if (!tracks.contains(id)) throw Error("UNKNOWN_TRACK");
    return tracks.at(id);
}

const Json& stops(const Json& source, const std::string& id) {
    const auto& routes = section(section(source, "facilities"), "vehicles");
    if (!routes.contains(id)) throw Error("UNKNOWN_TRACK");
    return routes.at(id).at("stations");
}

const Json& layer(const Json& config, const Json& value) {
    const auto id = key(value);
    const auto& layers = config.at("layers");
    if (!layers.contains(id)) throw Error("UNKNOWN_MAP_LAYER");
    return layers.at(id);
}

bool unlocked(const Json& state, const Json& definition, std::int64_t now) {
    if (!definition.contains("requiresArrival")) return true;
    const auto& record = section(section(state, "transit"), "arrived");
    const auto station = key(definition.at("requiresArrival"));
    return record.contains(station) && number(record.at(station), 0, last_second) <= now;
}

void accessible(const Json& state, const Json& config, const Json& id, std::int64_t now) {
    const auto& definition = layer(config, id);
    if (state.at("scene").at("sceneId") != definition.at("sceneId")) throw Error("WRONG_SCENE");
    if (!unlocked(state, definition, now)) throw Error("MAP_LAYER_LOCKED");
}

void select_layer(Json& state, const Json& id) {
    auto& data = state["transit"];
    const auto scene = key(state.at("scene").at("sceneId"));
    const auto& selected = section(data, "selected");
    if (!selected.contains(scene) && selected.size() >= 128) throw Error("HISTORY_FULL");
    data["selected"][scene] = id;
}

// Return a zero-based offset into both the public station IDs and the
// corresponding vehicle positions. Never take this offset from the caller.
std::size_t offset(const Json& state, const Json& source, const std::string& id) {
    const auto& positions = stops(source, id);
    const auto& scene = state.at("scene");
    const auto current = collision::point(scene.at("position"));
    for (std::size_t n = 0; n < positions.size(); ++n)
        if (current == collision::point(positions.at(n).at("position"))) return n;
    throw Error("STATION_REQUIRED");
}

std::size_t verify_car(const Json& state, const Json& source, const Json& car, const std::string& id) {
    const auto& route = source.at("facilities").at("vehicles").at(id);
    const auto& scene = state.at("scene");
    if (car.at("sceneId") != scene.at("sceneId") || car.at("position") != scene.at("position"))
        throw Error("TRANSFER_REQUIRED");
    const auto from = offset(state, source, id);
    if (car.at("sceneId") != route.at("sceneId") || number(car.at("stationId"), 1, 16) != static_cast<int>(from + 1))
        throw Error("STALE_VEHICLE");
    if (car.at("aboard") == true && car.at("avatarId") != section(state, "world").value("activeAvatarId", Json(0)))
        throw Error("NOT_ABOARD");
    return from;
}

void call(Json& state, const Json& args, const Json& rules, std::int64_t now, bool admin, Signals& pending) {
    fields(args, {"trackId"}, {"stationId", "startIndex"});
    const auto& config = rules.at("transit");
    const auto id = key(args.at("trackId"));
    const auto& line = track(config, id);
    accessible(state, config, line.at("layerId"), now);
    const auto from = offset(state, rules, id);
    const auto& station = line.at("stations").at(from);
    if ((args.contains("stationId") && positive(args.at("stationId")) != station) ||
        (args.contains("startIndex") && number(args.at("startIndex"), 0, 15) != static_cast<int>(from)))
        throw Error("STATION_REQUIRED");

    // facilities::apply swaps its candidate on every action. Keep the old car
    // by value so no references into the swapped player survive a transfer.
    const auto car = section(section(state, "facilities"), "vehicle");
    bool create = true;
    if (!car.empty()) {
        const auto old = key(car.at("vehicleId"));
        if (!config.at("tracks").contains(old)) throw Error("VEHICLE_EXISTS");
        const auto before = verify_car(state, rules, car, old);
        if (old == id) {
            if (car.at("aboard") == true) throw Error("VEHICLE_EXISTS");
            create = false;
        } else {
            if (track(config, old).at("stations").at(before) != station) throw Error("TRANSFER_REQUIRED");
            facilities::apply(state, "facilities.dismiss", {{"entityId", car.at("entityId")}}, rules, now, admin, pending);
        }
    }
    if (create) {
        facilities::apply(state, "facilities.create", {{"vehicleId", args.at("trackId")}, {"stationId", from + 1}},
                          rules, now, admin, pending);
    }
    const auto handle = state.at("facilities").at("vehicle").at("entityId");
    facilities::apply(state, "facilities.board", {{"entityId", handle}}, rules, now, admin, pending);
    select_layer(state, line.at("layerId"));
}

void compare_path(const Json& args, const char* field, const Json& expected) {
    if (!args.contains(field)) return;
    const auto& supplied = args.at(field);
    if (!supplied.is_array() || supplied.size() != expected.size()) throw Error("INVALID_TRANSIT_PATH");
    for (std::size_t i = 0; i < expected.size(); ++i)
        if (positive(supplied.at(i)) != expected.at(i)) throw Error("INVALID_TRANSIT_PATH");
}

void ride(Json& state, const Json& args, const Json& rules, std::int64_t now, bool admin, Signals& pending) {
    fields(args, {"sourceId", "destId"}, {"stations", "curves"});
    const auto& config = rules.at("transit");
    const auto car = section(section(state, "facilities"), "vehicle");
    if (car.empty() || car.at("aboard") != true) throw Error("NOT_ABOARD");
    const auto id = key(car.at("vehicleId"));
    const auto& line = track(config, id);
    accessible(state, config, line.at("layerId"), now);
    const auto& stops_on_line = line.at("stations");
    const auto from = verify_car(state, rules, car, id);
    if (positive(args.at("sourceId")) != stops_on_line.at(from)) throw Error("STATION_REQUIRED");
    const auto destination = positive(args.at("destId"));
    const auto end = std::find(stops_on_line.begin(), stops_on_line.end(), destination);
    if (end == stops_on_line.end()) throw Error("UNKNOWN_STATION");
    const auto to = static_cast<std::size_t>(end - stops_on_line.begin());
    if (to == from) throw Error("SAME_STATION");
    auto stations = Json::array({stops_on_line.at(from)}), curves = Json::array();
    for (auto index = from; index != to;) {
        const auto next = index < to ? index + 1 : index - 1;
        curves.push_back(line.at("curves").at(std::min(index, next)));
        stations.push_back(stops_on_line.at(next));
        index = next;
    }
    compare_path(args, "stations", stations);
    compare_path(args, "curves", curves);
    // The vehicle engine traverses EVERY intervening station via scene.move
    // and applies its own cooldown. No clock advance or direct position write.
    facilities::apply(state, "facilities.ride", {{"entityId", car.at("entityId")}, {"stationId", to + 1}},
                      rules, now, admin, pending);
    const auto& stopped = state.at("facilities").at("vehicle");
    if (std::any_of(pending.begin(), pending.end(), [](const Signal& event) { return event.type == "scene.enter"; }) ||
        stopped.at("aboard") != true || stopped.at("entityId") != car.at("entityId") || stopped.at("sceneId") != car.at("sceneId") ||
        verify_car(state, rules, stopped, id) != to) throw Error("STALE_VEHICLE");
    select_layer(state, line.at("layerId"));
    auto& data = state.at("transit");
    for (std::size_t i = 1; i < stations.size(); ++i) {
        const auto station = key(stations.at(i));
        const auto& arrived = section(data, "arrived");
        if (arrived.contains(station)) continue;
        if (arrived.size() >= max_history) throw Error("HISTORY_FULL");
        data["arrived"][station] = now;
        pending.push_back({"transit.arrive", identifier(station)});
    }
    data["lastTrip"] = {{"trackId", identifier(id)}, {"sourceId", args.at("sourceId")}, {"destId", destination},
                        {"stations", stations}, {"curves", curves}, {"at", now}};
}
} // namespace

void validate(const Json& rules) {
    const auto& config = section(rules, "transit");
    if (config.empty()) return;
    fields(config, {"stations", "layers", "tracks"});
    const auto& stations = section(config, "stations");
    const auto& layers = section(config, "layers");
    const auto& tracks = section(config, "tracks");
    if (stations.empty() || stations.size() > 256 || layers.empty() || layers.size() > 32 ||
        tracks.empty() || tracks.size() > 32) throw Error("INVALID_TRANSIT_NETWORK");
    for (const auto& [id, station] : stations.items()) {
        identifier(id);
        fields(station, {"name"});
        text(station.at("name"), 48);
    }
    for (const auto& [id, entry] : layers.items()) {
        identifier(id);
        fields(entry, {"sceneId", "name"}, {"requiresArrival"});
        text(entry.at("name"), 48);
        if (!section(rules, "scenes").contains(key(entry.at("sceneId")))) throw Error("UNKNOWN_SCENE");
        if (entry.contains("requiresArrival") && !stations.contains(key(entry.at("requiresArrival"))))
            throw Error("UNKNOWN_STATION");
    }
    using Place = std::pair<int, collision::Point>;
    std::map<int, Place> coordinates;
    std::map<Place, int> names;
    std::set<int> curves, used;
    for (const auto& [id, line] : tracks.items()) {
        identifier(id);
        fields(line, {"layerId", "stations", "curves"});
        const auto& linked = layer(config, line.at("layerId"));
        const auto& positions = stops(rules, id);
        const auto scene = positive(linked.at("sceneId"));
        if (rules.at("facilities").at("vehicles").at(id).at("sceneId") != scene) throw Error("WRONG_SCENE");
        used.insert(positive(line.at("layerId")));
        const auto& sequence = line.at("stations");
        const auto& legs = line.at("curves");
        if (!sequence.is_array() || sequence.size() != positions.size() || sequence.size() < 2 || sequence.size() > 16 ||
            !legs.is_array() || legs.size() + 1 != sequence.size()) throw Error("INVALID_TRANSIT_PATH");
        for (const auto& curve : legs)
            if (!curves.insert(positive(curve)).second) throw Error("INVALID_TRANSIT_PATH");
        std::set<int> seen;
        for (std::size_t i = 0; i < sequence.size(); ++i) {
            const auto station = positive(sequence.at(i));
            if (!stations.contains(std::to_string(station))) throw Error("UNKNOWN_STATION");
            const Place place{scene, collision::point(positions.at(i).at("position"))};
            if (!seen.insert(station).second || (coordinates.contains(station) && coordinates.at(station) != place) ||
                (names.contains(place) && names.at(place) != station)) throw Error("INVALID_TRANSIT_NETWORK");
            coordinates.emplace(station, place);
            names.emplace(place, station);
        }
    }
    if (used.size() != layers.size() || coordinates.size() != stations.size()) throw Error("INVALID_TRANSIT_NETWORK");
    // Every locked layer must be reachable without riding its own hidden
    // tracks first. Arrival at a shared stop can expose multiple branches.
    std::set<int> reachable;
    for (std::size_t pass = 0; pass < layers.size(); ++pass) {
        const auto before = reachable.size();
        for (const auto& line : tracks) {
            const auto& linked = layer(config, line.at("layerId"));
            if (linked.contains("requiresArrival") && !reachable.contains(positive(linked.at("requiresArrival")))) continue;
            for (const auto& station : line.at("stations")) reachable.insert(positive(station));
        }
        if (reachable.size() == before) break;
    }
    for (const auto& entry : layers) {
        if (!entry.contains("requiresArrival")) continue;
        const auto id = positive(entry.at("requiresArrival"));
        if (!reachable.contains(id) || coordinates.at(id).first != entry.at("sceneId"))
            throw Error("INVALID_TRANSIT_NETWORK");
    }
}

Json catalog(const Json& rules) {
    return section(rules, "transit");
}

Json visible(const Json& state, const Json& source, std::int64_t now) {
    const auto& config = section(source, "transit");
    const auto& scene = section(state, "scene");
    if (config.empty() || !scene.contains("sceneId")) return Json::object();
    const auto& data = section(state, "transit");
    const auto selection = section(data, "selected").value(key(scene.at("sceneId")), Json(0));
    auto layers = Json::array();
    int active = 0;
    for (const auto& [id, definition] : config.at("layers").items()) {
        if (definition.at("sceneId") != scene.at("sceneId") || !unlocked(state, definition, now)) continue;
        const auto layer_id = identifier(id);
        layers.push_back({{"id", layer_id}, {"name", definition.at("name")}});
        if (!active || selection == layer_id) active = layer_id;
    }
    if (!active) return Json::object();
    auto stations = Json::array(), tracks = Json::array();
    std::set<int> drawn;
    // Only transit points are projected. Scene actors, chests, scripts and
    // still-locked branch IDs are not included in this map overlay.
    for (const auto& [id, line] : config.at("tracks").items()) {
        if (line.at("layerId") != active) continue;
        const auto& route = source.at("facilities").at("vehicles").at(id);
        tracks.push_back({{"id", identifier(id)}, {"name", route.at("name")}, {"stations", line.at("stations")},
                          {"curves", line.at("curves")}});
        for (std::size_t i = 0; i < line.at("stations").size(); ++i) {
            const auto station = positive(line.at("stations").at(i));
            if (!drawn.insert(station).second) continue;
            const auto& pos = route.at("stations").at(i).at("position");
            const auto& label = config.at("stations").at(std::to_string(station)).at("name");
            stations.push_back({{"id", station}, {"name", label}, {"position", pos}, {"here", pos == scene.at("position")}});
        }
    }
    return {{"layerId", active}, {"layers", layers}, {"tracks", tracks}, {"stations", stations},
            {"readyAt", section(state, "facilities").value("rideReadyAt", Json(0))}};
}

void before(const Json& state, std::string_view action, const Json& args, const Json& rules, std::int64_t now) {
    if (action != "facilities.create" && action != "facilities.board" && action != "facilities.ride") return;
    const auto& config = section(rules, "transit");
    if (config.empty() || !section(state, "scene").contains("sceneId")) return;
    const auto& input = action == "facilities.create" ? args : section(section(state, "facilities"), "vehicle");
    if (!input.contains("vehicleId")) return;
    const auto id = key(input.at("vehicleId"));
    if (!config.at("tracks").contains(id)) return;
    const auto& layer_id = track(config, id).at("layerId");
    if (layer(config, layer_id).contains("requiresArrival")) accessible(state, config, layer_id, now);
}

bool apply(Json& state, std::string_view action, const Json& args, const Json& rules,
           std::int64_t now, bool admin, Signals& signals) {
    if (action != "transit.call" && action != "transit.ride" && action != "transit.layer") return false;
    const auto& config = section(rules, "transit");
    if (config.empty()) throw Error("TRANSIT_DISABLED");
    if (now < 0 || now > last_second) throw Error("INVALID_TIME");
    for (auto part : {"scene", "devices", "facilities", "transit"})
        if (number(section(state, part).value("lastAt", Json(0)), 0, last_second) > now) throw Error("CLOCK_ROLLBACK");
    if (!section(state, "scene").contains("sceneId")) throw Error("NO_ACTIVE_SCENE");
    if (activity::battle_active(state)) throw Error("BATTLE_IN_PROGRESS");
    if (section(state, "hazards").contains("active")) throw Error("WATER_ACTIVE");
    if (section(section(state, "facilities"), "chair").value("sitting", false)) throw Error("FACILITY_OCCUPIED");
    auto next = state;
    Signals pending;
    if (action == "transit.layer") {
        fields(args, {"layerId"});
        accessible(state, config, args.at("layerId"), now);
        select_layer(next, args.at("layerId"));
    } else {
        const auto adjusted = devices::overlay(state, rules, now);
        const auto& network = adjusted ? *adjusted : rules;
        if (action == "transit.call") call(next, args, network, now, admin, pending);
        else ride(next, args, network, now, admin, pending);
    }
    next["transit"]["lastAt"] = now;
    if (!admin) signals.insert(signals.end(), pending.begin(), pending.end());
    state.swap(next);
    return true;
}
} // namespace io::xiaohua::domain::transit
