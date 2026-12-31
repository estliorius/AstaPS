#include "presets.hpp"
#include <io/xiaohua/domain/presets.hpp>
#include <io/xiaohua/domain/rule_data.hpp>

namespace io::xiaohua::protocol::handlers {
namespace {
using domain::rule_data::fields;

Json options(const Json& state) {
    const auto& prefs = section(state, "presets");
    auto reply = Json::object();
    for (const auto& [key, value] : section(prefs, "options").items())
        if (value == true) reply["enabled_option_id_list"].push_back(identifier(key));
    for (const auto& [key, value] : section(prefs, "disabledSets").items())
        if (value == true) reply["disabled_reliquary_set_id_list"].push_back(identifier(key));
    return reply;
}

Json save_filters(Context& ctx) {
    constexpr auto field = "reliquary_filter_state_map";
    fields(ctx.in, {}, {field});
    auto slots = Json::object();
    if (ctx.in.contains(field)) {
        for (const auto& row : batch(ctx.in, field)) {
            fields(row, {"key", "value"});
            const auto slot = std::to_string(id(row, "key"));
            if (slots.contains(slot)) throw Error("DUPLICATE_ID");
            slots[slot] = id(row, "value");
        }
    }
    const auto& saved = ctx.change("presets.filter", {{"slots", slots}}).at("presets").at("filters");
    auto pairs = Json::array();
    for (const auto& [key, mode] : saved.items()) pairs.push_back({{"key", identifier(key)}, {"value", mode}});
    return {{field, std::move(pairs)}};
}

Json save_scheme(Context& ctx) {
    fields(ctx.in, {"reliquary_set_id", "scheme"});
    const auto& scheme = ctx.in.at("scheme");
    fields(scheme, {"scheme_id"}, {"main_prop_filter_list", "append_prop_filter_list", "version", "is_default"});
    if (scheme.value("is_default", false) || scheme.value("version", Json(1)) != 1)
        throw Error("INVALID_LOCK_SCHEME");
    Json main = Json::array(), append = Json::array();
    for (const auto& row : section(scheme, "main_prop_filter_list")) {
        fields(row, {"equip_type", "main_prop_type_list"});
        main.push_back({{"slot", id(row, "equip_type")}, {"properties", row.at("main_prop_type_list")}});
    }
    for (const auto& row : section(scheme, "append_prop_filter_list")) {
        fields(row, {"equip_type"}, {"min_count", "required_append_prop_list", "optional_append_prop_list"});
        append.push_back({{"slot", id(row, "equip_type")}, {"minimum", row.value("min_count", Json(0))},
                          {"required", row.value("required_append_prop_list", Json::array())},
                          {"optional", row.value("optional_append_prop_list", Json::array())}});
    }
    ctx.change("presets.scheme", {{"setId", id(ctx.in, "reliquary_set_id")}, {"index", id(scheme, "scheme_id")},
                                   {"main", std::move(main)}, {"append", std::move(append)}});
    return Json::object();
}

Json to_wire(const Json& record) {
    Json scheme{{"version", 1}, {"scheme_id", record.at("index")}};
    for (const auto& row : record.at("main"))
        scheme["main_prop_filter_list"].push_back({{"equip_type", row.at("slot")},
                                                  {"main_prop_type_list", row.at("properties")}});
    for (const auto& row : record.at("append")) {
        scheme["append_prop_filter_list"].push_back({{"equip_type", row.at("slot")}, {"min_count", row.at("minimum")},
            {"required_append_prop_list", row.at("required")}, {"optional_append_prop_list", row.at("optional")}});
    }
    return scheme;
}

Json schemes(Context& ctx) {
    constexpr auto field = "reliquary_set_id_list";
    fields(ctx.in, {}, {field});
    const auto& saved = section(section(ctx.read(), "presets"), "schemes");
    const auto known = domain::presets::artifact_sets(ctx.players.catalog());
    auto result = Json::array();
    auto append = [&](int set_id) {
        Json entry{{"reliquary_set_id", set_id}};
        for (const auto& record : section(saved, std::to_string(set_id)))
            entry["custom_scheme_list"].push_back(to_wire(record));
        result.push_back(std::move(entry));
    };
    if (ctx.in.contains(field)) {
        std::set<int> seen;
        for (const auto& value : batch(ctx.in, field)) {
            const auto set_id = positive(value);
            if (!known.contains(set_id)) throw Error("UNKNOWN_GEAR_SET");
            if (!seen.insert(set_id).second) throw Error("DUPLICATE_ID");
            append(set_id);
        }
    } else {
        for (const auto& [key, group] : saved.items()) append(identifier(key));
    }
    return {{"set_scheme_list", std::move(result)}};
}
} // namespace

Json presets_packet(Context& ctx) {
    if (ctx.request == "GetReliquarySetSchemeReq") return schemes(ctx);
    if (ctx.request == "SaveReliquarySetSchemeReq") return save_scheme(ctx);
    if (ctx.request == "ReliquaryFilterStateSaveNotify") return save_filters(ctx);
    if (ctx.request == "GetReliquaryLockGeneralOptionReq") {
        fields(ctx.in, {});
        return options(ctx.read());
    }
    if (ctx.request == "SetReliquaryDefaultSchemeReq") {
        fields(ctx.in, {"reliquary_set_id"}, {"is_open"});
        return options(ctx.change("presets.default", {{"setId", id(ctx.in, "reliquary_set_id")},
                                                       {"enabled", ctx.in.value("is_open", false)}}));
    }
    if (ctx.request == "SetReliquaryLockGeneralOptionReq") {
        fields(ctx.in, {"option_id"}, {"is_open"});
        return options(ctx.change("presets.option", {{"optionId", id(ctx.in, "option_id")},
                                                      {"enabled", ctx.in.value("is_open", false)}}));
    }
    throw Error("UNKNOWN_REQUEST");
}
} // namespace io::xiaohua::protocol::handlers
