#pragma once
#include <string_view>

namespace io::xiaohua::domain::scenes {
struct Hook {
    std::string_view signal;
    const char* name;
    const char* section;
    const char* table = nullptr;
};

// Keep validation, private scripts, declared flags and execution aligned.
// These scripts consume validated domain events and cannot emit more of
// these events, so no script-to-script recursion or unbounded loop is possible.
inline constexpr Hook hooks[]{
    {"combat.win", "onWin", "combat", "encounters"},
    {"field.clear", "onFieldClear", "field"},
    {"dungeon.clear", "onClear", "dungeons"},
    {"field.react", "onReaction", "field"},
    {"dungeon.coop", "onCoop", "dungeons"},
    {"raid.perfect", "onRaid", "dungeons"},
    {"bargain.complete", "onDeal", "bargains"},
    {"device.activate", "onDevice", "devices"},
    {"beacons.pass", "onCourse", "beacons", "courses"},
    {"sculpture.build", "onSculpture", "sculpture", "models"},
    {"fireworks.launch", "onFireworks", "fireworks", "schemes"},
    {"transit.arrive", "onArrive", "transit", "stations"}
};
} // namespace io::xiaohua::domain::scenes
