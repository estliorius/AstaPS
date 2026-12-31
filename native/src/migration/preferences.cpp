#include "fields.hpp"
#include <io/xiaohua/domain/markers.hpp>
#include <io/xiaohua/domain/profile.hpp>
#include <algorithm>
#include <cmath>

namespace io::xiaohua::migration::detail {
namespace {
namespace marks = domain::markers;

double coordinate(const Json& value) {
    if (value.is_number()) return value.get<double>();
    if (!value.contains("$numberDouble")) return integer(value, INT32_MIN);
    check(value.size() == 1 && value.at("$numberDouble").is_string(), "INVALID_MAP_COORDINATE");
    const auto& text = value.at("$numberDouble").get_ref<const std::string&>();
    check(!text.empty() && text.size() <= 64, "INVALID_MAP_COORDINATE");
    double number{};
    const auto [end, ec] = std::from_chars(text.data(), text.data() + text.size(), number);
    check(ec == std::errc{} && end == text.data() + text.size() && std::isfinite(number),
          "INVALID_MAP_COORDINATE");
    return number;
}

template<std::size_t N>
Id enumeration(const Json& row, std::string_view key, const std::array<std::string_view, N>& names, Id fallback) {
    if (!row.contains(key)) return fallback;
    const auto& value = row.at(key);
    if (!value.is_string()) return integer(value, 0, static_cast<Id>(N - 1));
    const auto& name = value.get_ref<const std::string&>();
    const auto found = std::find(names.begin(), names.end(), name);
    check(found != names.end(), "INVALID_MAP_TYPE");
    return static_cast<Id>(found - names.begin());
}

Json marker(const Json& item) {
    check(item.is_object() && item.contains("position"), "INVALID_MAP_MARK");
    const auto& pos = item.at("position");
    check(pos.is_object() && pos.contains("x") && pos.contains("y") && pos.contains("z"),
          "INVALID_MAP_COORDINATE");
    // Missing enums use the Java no-argument constructor defaults.
    return {{"sceneId", field(item, "sceneId")}, {"layerId", field(item, "mapLayerId")},
            {"position", {coordinate(pos.at("x")), coordinate(pos.at("y")), coordinate(pos.at("z"))}},
            {"name", item.value("name", Json(""))}, {"monsterId", field(item, "monsterId")},
            {"questId", field(item, "questId")},
            {"type", enumeration(item, "mapMarkPointType", marks::point_types, 5)},
            {"source", enumeration(item, "mapMarkFromType", marks::sources, 1)}};
}
} // namespace

void preferences(const Json& row, Json& state) {
    if (row.contains("mapMarks") && !row.at("mapMarks").is_null()) {
        // mongoexport retains the Java map. The restricted exporter strips its
        // free-form keys at the source. Never use an old key as an identity.
        const auto& list = row.at("mapMarks");
        check((list.is_object() || list.is_array()) && list.size() <= marks::limit, "INVALID_MAP_MARKS");
        auto values = Json::array();
        for (const auto& value : list) values.push_back(marker(value));
        if (!values.empty()) {
            try {
                state["markers"] = marks::normalized_list(values);
            } catch (const domain::Error&) {
                throw Failure{"INVALID_MAP_MARKS"};
            }
        }
    }
    if (row.contains("chatEmojiIdList") && !row.at("chatEmojiIdList").is_null()) {
        const auto& list = row.at("chatEmojiIdList");
        check(list.is_array() && list.size() <= 100, "INVALID_EMOJI_LIST");
        auto ids = Json::array();
        for (const auto& value : list) ids.push_back(integer(value, 1));
        if (!ids.empty()) {
            try {
                const Json args = {{"emojiIds", std::move(ids)}, {"setIds", Json::array()}};
                check(domain::profile::apply(state, "profile.emoji", args, false), "INVALID_EMOJI_LIST");
            } catch (const domain::Error&) {
                throw Failure{"INVALID_EMOJI_LIST"};
            }
        }
    }
}
} // namespace io::xiaohua::migration::detail
