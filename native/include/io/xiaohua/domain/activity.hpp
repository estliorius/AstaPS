#pragma once

#include <io/xiaohua/domain/rule_data.hpp>

namespace io::xiaohua::domain::activity {
inline bool battle_active(const Json& state) {
    for (const auto* key : {"combat", "tower", "field", "challenge", "trials"})
        if (rule_data::section(state, key).contains("active")) return true;
    return false;
}

inline bool starts_battle(std::string_view action) {
    return action == "combat.start" || action == "field.start" || action == "tower.select" ||
           action == "tower.enter" || action == "challenge.enter" || action == "trials.enter";
}

// An action batch retains this requirement even if a later step releases
// the avatar. Recheck the room inside the same database write transaction.
inline bool needs_free_room(std::string_view action) {
    return starts_battle(action) || action == "advisor.wear" ||
           action == "beacons.start" || action == "beacons.tap" ||
           action.starts_with("fireworks.") || action.starts_with("sculpture.") ||
           action.starts_with("transit.") || action.starts_with("hazards.") || action.starts_with("devices.") ||
           action == "resonance.attune" || action.starts_with("estates.") ||
           action == "bargains.offer" || action == "scene.move" ||
           action == "scene.tick" || action == "facilities.reserve" || action == "facilities.create" ||
           action == "facilities.sit" || action == "facilities.board";
}
} // namespace io::xiaohua::domain::activity
