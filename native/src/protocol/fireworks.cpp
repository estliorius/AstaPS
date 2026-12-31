#include "fireworks.hpp"
#include <io/xiaohua/domain/rule_data.hpp>

#include <algorithm>

namespace io::xiaohua::protocol::handlers {
namespace {
using domain::rule_data::fields;
struct Parameter {
    const char* type;
    const char* field;
};
constexpr Parameter palette[] = {
    {"FireworksReformParamType_FIREWORKS_REFORM_PARAM_COLOR", "color"},
    {"FireworksReformParamType_FIREWORKS_REFORM_PARAM_HEIGHT", "height"},
    {"FireworksReformParamType_FIREWORKS_REFORM_PARAM_SIZE", "size"}
};
constexpr Parameter timing[] = {
    {"FireworksLaunchParamType_FIREWORKS_LAUNCH_PARAM_REPEAT", "repeat"},
    // INTEVAL is the exact identifier used in the local schema.
    {"FireworksLaunchParamType_FIREWORKS_LAUNCH_PARAM_INTEVAL", "interval"}
};

template<std::size_t N>
Json parse(const Json& list, const Parameter (&allowed)[N]) {
    if (!list.is_array() || list.size() != N) throw Error("INVALID_EFFECT");
    auto args = Json::object();
    for (const auto& item : list) {
        fields(item, {"type", "value"});
        const auto param = std::find_if(std::begin(allowed), std::end(allowed), [&](const auto& p) {
            return item.at("type") == p.type;
        });
        if (param == std::end(allowed) || args.contains(param->field)) throw Error("INVALID_EFFECT");
        args[param->field] = positive(item.at("value"));
    }
    return args;
}

template<std::size_t N>
Json encode(const Json& data, const Parameter (&allowed)[N]) {
    auto list = Json::array();
    for (const auto& param : allowed)
        list.push_back({{"type", param.type}, {"value", data.at(param.field)}});
    return list;
}
} // namespace

Json fireworks_packet(Context& ctx) {
    if (ctx.request == "ReformFireworksReq") {
        fields(ctx.in, {"fireworks_reform_data"});
        const auto& data = ctx.in.at("fireworks_reform_data");
        fields(data, {"id", "reform_param_list"});
        auto args = parse(data.at("reform_param_list"), palette);
        args["effectId"] = id(data, "id");
        const auto& state = ctx.change("fireworks.reform", args);
        const auto& records = state.at("fireworks").at("records");
        const auto effect = std::to_string(positive(args.at("effectId")));
        const auto& schemes = ctx.players.catalog().at("fireworks").at("schemes");
        for (const auto& [key, record] : records.items()) {
            if (!record.at("slots").contains(effect) || !schemes.contains(key) ||
                record.at("definition") != schemes.at(key)) continue;
            const auto& saved = record.at("slots").at(effect);
            const Json entry{{"id", saved.at("effectId")}, {"reform_param_list", encode(saved, palette)}};
            return {{"fireworks_reform_data_list", Json::array({entry})}};
        }
        throw Error("FIREWORKS_STALE");
    }
    if (ctx.request != "LaunchFireworksReq") throw Error("UNSUPPORTED_PACKET");
    fields(ctx.in, {"scheme_data"});
    const auto& data = ctx.in.at("scheme_data");
    fields(data, {"scheme_id", "fireworks_id_list", "launch_param_list"});
    auto args = parse(data.at("launch_param_list"), timing);
    args["schemeId"] = id(data, "scheme_id");
    args["effectIds"] = batch(data, "fireworks_id_list");
    const auto& state = ctx.change("fireworks.launch", args);
    const auto& show = state.at("fireworks").at("show");
    auto ids = Json::array();
    for (const auto& effect : show.at("frames")) ids.push_back(effect.at("effectId"));
    const Json scheme{{"scheme_id", show.at("schemeId")}, {"fireworks_id_list", ids},
                      {"launch_param_list", encode(show, timing)}};
    return {{"scheme_data_list", Json::array({scheme})}, {"last_use_scheme_id", show.at("schemeId")}};
}
} // namespace io::xiaohua::protocol::handlers
