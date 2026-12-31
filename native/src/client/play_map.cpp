#include "play.hpp"
#include <io/xiaohua/support/json.hpp>

#include <set>

namespace io::xiaohua::client::detail {
namespace {
using Json = nlohmann::json;

std::uint32_t id(const Json& value) {
    require(value.is_number_unsigned() && value > 0 && value <= INT32_MAX, "INVALID_MAP_ID");
    return value.get<std::uint32_t>();
}

std::int64_t timestamp(const Json& value) {
    require(value.is_number_unsigned() && value <= 253402300799LL, "INVALID_MAP_TIME");
    return value.get<std::int64_t>();
}

const Json& point(const Json& value) {
    require(value.is_array() && value.size() == 3, "INVALID_MAP_POSITION");
    for (const auto& n : value)
        require(n.is_number_integer() && n <= 1'000'000 && (n.is_number_unsigned() || n >= -1'000'000),
                "INVALID_MAP_POSITION");
    return value;
}

const Json& rows(const Json& data, const char* key, std::size_t maximum) {
    const auto& value = data.at(key);
    require(value.is_array() && value.size() <= maximum, "INVALID_MAP_DATA");
    return value;
}

using Ids = std::set<std::uint32_t>;
std::uint32_t distinct(Ids& ids, const Json& value) {
    const auto result = id(value);
    require(ids.insert(result).second, "DUPLICATE_MAP_ID");
    return result;
}

// Never accept display text, scripts, item bundles or a client-defined path.
void validate_route(const Json& route) {
    const auto& stations = rows(route, "stations", 16);
    const auto& curves = rows(route, "curves", 15);
    require(stations.size() >= 2 && curves.size() + 1 == stations.size(), "INVALID_TRANSIT_PATH");
    Ids visited;
    for (const auto& stop : stations) distinct(visited, stop);
    visited.clear();
    for (const auto& curve : curves) distinct(visited, curve);
}

Json network(const Json& transit, const Json& here) {
    require(transit.is_object(), "INVALID_TRANSIT_NETWORK");
    if (transit.empty()) return Json::object();
    const auto layer = id(transit.at("layerId"));
    Json out{{"layerId", layer}, {"readyAt", timestamp(transit.at("readyAt"))}};
    Ids layers, tracks, stations, drawn, curves;
    for (const auto& row : rows(transit, "layers", 32))
        out["layers"].push_back(distinct(layers, row.at("id")));
    require(layers.contains(layer), "INVALID_TRANSIT_NETWORK");
    for (const auto& row : rows(transit, "stations", 256)) {
        const auto stop = distinct(stations, row.at("id"));
        const auto& pos = point(row.at("position"));
        require(row.at("here").is_boolean() && row.at("here") == (pos == here), "INVALID_TRANSIT_NETWORK");
        out["stations"].push_back({{"id", stop}, {"position", pos}, {"here", pos == here}});
    }
    for (const auto& route : rows(transit, "tracks", 32)) {
        const auto track = distinct(tracks, route.at("id"));
        validate_route(route);
        for (const auto& stop : route.at("stations")) drawn.insert(id(stop));
        for (const auto& curve : route.at("curves")) distinct(curves, curve);
        out["tracks"].push_back({{"id", track}, {"stations", route.at("stations")}});
    }
    require(!tracks.empty() && drawn == stations, "INVALID_TRANSIT_NETWORK");
    return out;
}

Json interactable(const Json& list, bool devices, Ids& seen) {
    auto available = Json::array();
    for (const auto& row : list) {
        const auto handle = distinct(seen, row.at("id"));
        point(row.at("position"));
        id(row.at("state"));
        if (devices) id(row.at("deviceId"));
        require(row.at("available").is_boolean(), "INVALID_MAP_DATA");
        if (row.at("available").get<bool>()) available.push_back(handle);
    }
    return available;
}

Json offers(const Json& list) {
    auto result = Json::array();
    Ids seen;
    for (const auto& row : list) {
        result.push_back({{"id", distinct(seen, row.at("bargainId"))}, {"version", id(row.at("version"))},
                          {"quote", id(row.at("quote"))}});
    }
    return result;
}
} // namespace

Json map_view(std::uint32_t uid, const kcp::Response& reply, std::int64_t revision) {
    try {
        require(reply.status == 200 && reply.revision && *reply.revision >= 0, "INVALID_REVISION");
        const auto response = support::document(reply.body, 4 * protocol::max_body_bytes);
        const auto& data = response.at("data");
        require(response.at("retcode").is_number_integer() && response.at("retcode") == 0 && data.is_object(),
                "INVALID_MAP_DATA");
        require(id(data.at("uid")) == uid, "MAP_UID_MISMATCH");
        require(data.at("version").is_number_unsigned() && data.at("version") == *reply.revision, "INVALID_REVISION");
        if (*reply.revision != revision) throw Rejected{"VERSION_CHANGED", true};
        const auto& position = point(data.at("position"));
        const auto& entities = rows(data, "entities", 1024);
        const auto& devices = rows(data, "devices", 16);
        Ids seen;
        auto actors = interactable(entities, false, seen);
        auto controls = interactable(devices, true, seen);
        Json out{{"scene", id(data.at("sceneId"))}, {"at", timestamp(data.at("at"))}, {"position", position},
                {"entityCount", entities.size()}, {"deviceCount", devices.size()},
                {"interactions", std::move(actors)}, {"controls", std::move(controls)},
                {"offers", offers(rows(data, "offers", 128))}, {"transit", network(data.at("transit"), position)}};
        project_lights(out, data);
        return out;
    } catch (const Failure& error) {
        throw Rejected{error.code};
    } catch (const Json::exception&) {
        throw Rejected{"INVALID_MAP_DATA"};
    } catch (const std::invalid_argument&) {
        throw Rejected{"INVALID_MAP_DATA"};
    }
}

void project_transit(Json& event, const Json& state, std::string_view command, const Json& args) {
    auto& out = event["transit"] = Json::object();
    const bool leave = command == "transit.leave", dismiss = command == "transit.dismiss";
    if (!leave && !dismiss) {
        const auto scene = std::to_string(id(state.at("scene").at("sceneId")));
        out["layerId"] = id(state.at("transit").at("selected").at(scene));
        if (command == "transit.layer") require(out.at("layerId") == args.at("layerId"));
    }
    if (!state.contains("facilities")) {
        require(command == "transit.layer");
        return;
    }
    const auto& facilities = state.at("facilities");
    if (facilities.contains("rideReadyAt")) out["readyAt"] = timestamp(facilities.at("rideReadyAt"));
    if (!facilities.contains("vehicle")) {
        require(dismiss || command == "transit.layer");
        if (dismiss) out["dismissed"] = true;
        return;
    }
    const auto& car = facilities.at("vehicle");
    require(!dismiss && car.at("aboard").is_boolean());
    out["entityId"] = id(car.at("entityId"));
    out["vehicleId"] = id(car.at("vehicleId"));
    out["aboard"] = car.at("aboard");
    if (leave) require(out.at("entityId") == args.at("entityId") && out.at("aboard") == false);
    if (leave || command == "transit.layer") return;
    require(out.at("aboard") == true && car.at("position") == state.at("scene").at("position") &&
            car.at("sceneId") == state.at("scene").at("sceneId"));
    if (command == "transit.call") {
        require(out.at("vehicleId") == args.at("trackId"));
        return;
    }
    const auto& trip = state.at("transit").at("lastTrip");
    validate_route(trip);
    const auto& path = trip.at("stations");
    require(trip.at("trackId") == out.at("vehicleId") && trip.at("sourceId") == args.at("sourceId") &&
            trip.at("destId") == args.at("destId") && path.front() == args.at("sourceId") &&
            path.back() == args.at("destId"), "INVALID_TRANSIT_PATH");
    out["stations"] = path;
    out["curves"] = trip.at("curves");
}
} // namespace io::xiaohua::client::detail
