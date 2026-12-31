#include <io/xiaohua/domain/bargains.hpp>
#include <io/xiaohua/domain/activity.hpp>
#include <io/xiaohua/domain/devices.hpp>
#include <io/xiaohua/domain/economy.hpp>
#include "collision.hpp"

#include <algorithm>
#include <set>

namespace io::xiaohua::domain::bargains {
namespace {
using rule_data::fields;
using rule_data::section;
using collision::point;
constexpr std::int64_t last_second = 253402300799;
constexpr std::size_t max_records = 1024;

std::string key(const Json& value) {
    return std::to_string(positive(value));
}

// Use the same allowlist for the public catalog and pending contract. A change
// to the merchandise or payment unit cannot silently retarget an open offer.
Json terms(const Json& spec) {
    auto result = Json::object();
    for (auto name : {"name", "merchant", "sceneId", "position", "range", "currencyId", "ask",
                      "attempts", "seconds", "cooldownSeconds", "version", "items", "requiresFlag",
                      "requiresBargain"})
        if (spec.contains(name)) result[name] = spec.at(name);
    return result;
}

void validate_site(const Json& rules, const Json& spec) {
    const auto& scene = section(section(rules, "scenes"), key(spec.at("sceneId")));
    if (scene.empty()) throw Error("UNKNOWN_SCENE");
    const auto& position = spec.at("position");
    const auto target = point(position);
    number(spec.at("range"), 1, positive(scene.at("maxStep")));
    if (collision::distance_squared(point(scene.at("spawn")), target) > collision::square(positive(scene.at("radius"))))
        throw Error("OUTSIDE_SCENE");
    collision::Obstacles(scene).require_free(position);
    for (const auto& actor : section(scene, "entities"))
        if (actor.at("position") == position) throw Error("BARGAIN_SITE_CONFLICT");
    for (const auto& barrier : section(rules, "devices")) {
        if (barrier.at("sceneId") != spec.at("sceneId") || barrier.at("kind") != "barrier") continue;
        const auto center = point(barrier.at("position")), half = point(barrier.at("extents"));
        collision::Box box{center, center};
        for (std::size_t i = 0; i < 3; ++i) {
            box.low[i] -= half[i];
            box.high[i] += half[i];
        }
        if (box.intersects(target, target)) throw Error("BARGAIN_SITE_CONFLICT");
    }
}

// Reading a quote never starts a session or extends the seller's deadline.
const char* unavailable(const Json& state, const Json& market, const Json& spec,
                        const Json& records, const Json& previous, std::int64_t now) {
    if (previous.contains("completedAt")) return "BARGAIN_COMPLETED";
    const auto& scene = section(state, "scene");
    if (scene.value("sceneId", Json(0)) != spec.at("sceneId")) return "WRONG_SCENE";
    if (activity::battle_active(state)) return "BATTLE_IN_PROGRESS";
    if (section(state, "hazards").contains("active")) return "WATER_ACTIVE";
    const auto& facilities = section(state, "facilities");
    if (section(facilities, "chair").value("sitting", false) || section(facilities, "vehicle").value("aboard", false))
        return "FACILITY_OCCUPIED";
    if (spec.contains("requiresFlag") && !section(scene, "flags").contains(key(spec.at("requiresFlag"))))
        return "BARGAIN_LOCKED";
    if (spec.contains("requiresBargain") &&
        !section(records, key(spec.at("requiresBargain"))).contains("completedAt")) return "BARGAIN_LOCKED";
    const auto from = point(scene.at("position")), to = point(spec.at("position"));
    if (collision::distance_squared(from, to) > collision::square(positive(spec.at("range")))) return "ENTITY_TOO_FAR";
    const auto& local = market.at("scenes").at(key(spec.at("sceneId")));
    if (collision::Obstacles(local).blocked(from, to)) return "SCENE_OBSTRUCTED";
    if (previous.empty()) {
        if (records.size() >= max_records) return "BARGAIN_LIMIT";
    } else if (now < number(previous.at("readyAt"), 0, last_second)) {
        if (previous.at("status") == "cooldown" || now >= number(previous.at("expiresAt"), 0, last_second))
            return "BARGAIN_COOLDOWN";
        if (previous.at("terms") != terms(spec)) return "BARGAIN_TERMS_CHANGED";
    }
    return nullptr;
}

Json quote(const Json& spec, const Json& previous, std::int32_t id, std::int64_t now) {
    if (!previous.empty() && now < number(previous.at("readyAt"), 0, last_second)) {
        auto result = previous;
        result.erase("terms");
        return result;
    }
    const auto expires = now + positive(spec.at("seconds"));
    const auto ready = expires + positive(spec.at("cooldownSeconds"));
    if (ready > last_second) throw Error("INVALID_TIME");
    return {{"bargainId", id}, {"version", spec.at("version")}, {"round", 0}, {"startedAt", now},
            {"expiresAt", expires}, {"readyAt", ready}, {"quote", spec.at("ask")}, {"mood", 100}, {"lastOffer", 0}};
}
} // namespace

void validate(const Json& rules) {
    const auto& config = section(rules, "bargains");
    if (config.empty()) return;
    if (config.size() > 128) throw Error("BARGAIN_LIMIT");
    const SignalSources sources(rules);
    for (const auto& [id, spec] : config.items()) {
        identifier(id);
        fields(spec, {"name", "merchant", "sceneId", "position", "range", "currencyId", "ask", "reserve",
                      "items", "attempts", "seconds", "cooldownSeconds", "version"},
               {"requiresFlag", "requiresBargain"});
        text(spec.at("name"), 64);
        text(spec.at("merchant"), 64);
        positive(spec.at("version"));
        validate_site(rules, spec);
        number(spec.at("seconds"), 1, 3600);
        number(spec.at("cooldownSeconds"), 1, 86400);
        const auto attempts = number(spec.at("attempts"), 1, 8);
        const auto ask = positive(spec.at("ask"));
        // All scheduled public counteroffers must stay above the private floor.
        number(spec.at("reserve"), 2, ask - attempts);
        const auto currency = key(spec.at("currencyId"));
        economy::validate_bundle({{currency, ask}}, rules);
        economy::validate_bundle(spec.at("items"), rules);
        if (spec.at("items").contains(currency)) throw Error("BARGAIN_INVALID_PAYMENT");
        if (spec.contains("requiresFlag") && !sources.contains("scene.flag", positive(spec.at("requiresFlag"))))
            throw Error("UNKNOWN_SCENE_FLAG");
    }
    for (const auto& [id, spec] : config.items()) {
        auto current = id;
        std::set<std::string> visited;
        while (config.at(current).contains("requiresBargain")) {
            if (!visited.insert(current).second) throw Error("BARGAIN_CYCLE");
            current = key(config.at(current).at("requiresBargain"));
            if (!config.contains(current)) throw Error("UNKNOWN_BARGAIN");
        }
    }
}

Json catalog(const Json& rules) {
    auto result = Json::object();
    for (const auto& [id, spec] : section(rules, "bargains").items()) result[id] = terms(spec);
    return result;
}

Json available(const Json& state, const Json& source, std::int64_t now, std::optional<std::int32_t> bargain_id) {
    if (now < 0 || now > last_second) throw Error("INVALID_TIME");
    for (auto name : {"bargains", "scene", "devices"})
        if (number(section(state, name).value("lastAt", Json(0)), 0, last_second) > now) throw Error("CLOCK_ROLLBACK");
    const auto& config = section(source, "bargains");
    if (bargain_id && !config.contains(std::to_string(*bargain_id))) throw Error("UNKNOWN_BARGAIN");
    const auto& records = section(section(state, "bargains"), "records");
    const auto adjusted = devices::overlay(state, source, now);
    auto result = Json::array();
    for (const auto& [id, spec] : config.items()) {
        const auto index = identifier(id);
        if (bargain_id && *bargain_id != index) continue;
        const auto& previous = section(records, id);
        if (const auto* code = unavailable(state, adjusted ? *adjusted : source, spec, records, previous, now)) {
            if (bargain_id) throw Error(code);
            continue;
        }
        result.push_back(quote(spec, previous, index, now));
    }
    return result;
}

bool apply(Json& state, std::string_view action, const Json& args, const Json& rules,
           std::int64_t now, bool admin, Signals& signals) {
    if (action != "bargains.offer") return false;
    fields(args, {"bargainId", "price"}, {"version"});
    const auto id = positive(args.at("bargainId")), price = positive(args.at("price"));
    auto result = available(state, rules, now, id).at(0);
    const auto index = std::to_string(id);
    const auto& spec = rules.at("bargains").at(index);
    if (args.contains("version") && positive(args.at("version")) != spec.at("version")) throw Error("BARGAIN_TERMS_CHANGED");
    if (price <= number(result.at("lastOffer"))) throw Error("BARGAIN_RAISE_REQUIRED");
    const auto paid = std::min(price, positive(result.at("quote")));
    // Preflight both sides on every bid. A full bag must not reveal which
    // offers the seller would accept or burn an attempt on an invalid trade.
    auto next = state;
    economy::consume(next, {{key(spec.at("currencyId")), paid}});
    economy::grant(next, spec.at("items"), rules);
    const auto round = number(result.at("round"), 0, 7) + 1;
    result["round"] = round;
    result["lastOffer"] = price;
    const bool accepted = paid >= positive(spec.at("reserve"));
    if (accepted) {
        result["status"] = "complete";
        result["completedAt"] = now;
        result["paid"] = paid;
        result["currencyId"] = spec.at("currencyId");
        result["items"] = spec.at("items");
    } else {
        next.at("inventory") = state.at("inventory");
        const auto attempts = positive(spec.at("attempts"));
        result["mood"] = (attempts - round) * 100 / attempts;
        if (round == attempts) {
            result["status"] = "cooldown";
            result["readyAt"] = now + positive(spec.at("cooldownSeconds"));
        } else {
            result["status"] = "counter";
            result["quote"] = positive(spec.at("ask")) - round;
            result["terms"] = terms(spec);
        }
    }
    next["bargains"]["records"][index] = std::move(result);
    next["bargains"]["lastAt"] = now;
    if (accepted && !admin) signals.push_back({"bargain.complete", id});
    state.swap(next);
    return true;
}
} // namespace io::xiaohua::domain::bargains
