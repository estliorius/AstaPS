#include "civic.hpp"
#include <io/xiaohua/domain/civic.hpp>
#include <io/xiaohua/domain/rule_data.hpp>

#include <set>

namespace io::xiaohua::protocol::handlers {
namespace {
using domain::rule_data::fields;

Json taken(const Json& record, string_view kind) {
    auto ids = Json::array();
    for (const auto& [id, at] : section(record.at("claimed"), kind).items()) ids.push_back(identifier(id));
    return ids;
}

Json city(Context& ctx) {
    fields(ctx.in, {"city_id"});
    const auto number = id(ctx.in, "city_id");
    const auto view = domain::civic::inspect(ctx.read(), ctx.players.catalog(), number);
    const auto& config = view.at("definition");
    const bool visited = view.at("visited").get<bool>();
    Json quests{{"is_open", visited && !section(config, "quests").empty()},
                {"EOIKEGGKCNB", view.at("ready").at("quest")}, {"ALNNJOJMNCF", taken(view, "quest")}};
    Json explore{{"is_open", visited && !section(config, "explore").empty()}, {"explore_percent", view.at("percent")},
                 {"taken_explore_reward_list", taken(view, "explore")}};
    Json info{{"level", view.at("level")}, {"exp", view.at("exp")}, {"taken_level_reward_list", taken(view, "level")},
              {"quest_info", std::move(quests)}, {"explore_info", std::move(explore)}};
    return {{"city_id", number}, {"city_reputation_info", std::move(info)}};
}

Json overview(Context& ctx) {
    fields(ctx.in, {});
    const auto& state = ctx.read();
    const auto& catalog = ctx.players.catalog();
    std::set<int> cities;
    for (const auto* source : {&catalog, &state})
        for (const auto& [key, data] : section(*source, "civic").items()) cities.insert(identifier(key));
    if (cities.empty()) return Json::object();
    // Local map projection: pending and previously claimed city IDs are
    // separate lists. A city with several milestones may appear in both.
    auto list = Json::array();
    struct Group { const char* kind; const char* type; };
    constexpr Group groups[] = {
        {"level", "_CityReputationRewardType_REPUTATION_REWARD_LEVEL"},
        {"quest", "_CityReputationRewardType_REPUTATION_REWARD_QUEST"},
        {"explore", "_CityReputationRewardType_REPUTATION_REWARD_EXPLORE"}
    };
    for (const auto& group : groups) list.push_back({{"type", group.type}});
    for (int city_id : cities) {
        const auto view = domain::civic::inspect(state, catalog, city_id);
        for (std::size_t i = 0; i < std::size(groups); ++i) {
            const auto* kind = groups[i].kind;
            if (!view.at("ready").at(kind).empty()) list.at(i)["EHJFGNGHIKB"].push_back(city_id);
            if (!section(view.at("claimed"), kind).empty()) list.at(i)["FPOEMNAPIOK"].push_back(city_id);
        }
    }
    return {{"reward_info_list", std::move(list)}};
}

Json contribute(Context& ctx) {
    const bool whole = ctx.request == "PlayerOfferingReq";
    if (whole) fields(ctx.in, {"offering_id"});
    else fields(ctx.in, {"scene_id", "area_id", "item_num"});
    const auto city_id = id(ctx.in, whole ? "offering_id" : "area_id");
    if (!whole && city_id != id(ctx.in, "scene_id")) throw Error("WRONG_SCENE");
    Json args{{"cityId", city_id}};
    if (!whole) args["count"] = id(ctx.in, "item_num");
    const auto& record = ctx.change("civic.offer", args).at("civic").at(std::to_string(city_id));
    if (whole) {
        Json data{{"offering_id", city_id}, {"level", record.at("stage")},
                  {"taken_level_reward_list", taken(record, "stage")},
                  {"is_new_max_level", record.at("stage") == record.at("definition").at("stages").size()}};
        return {{"offering_data", std::move(data)}};
    }
    Json info{{"city_id", city_id}, {"level", record.at("stage")}, {"crystal_num", record.at("paid")}};
    return {{"city_info", std::move(info)}, {"scene_id", city_id}, {"area_id", city_id}};
}

Json claim(Context& ctx, const char* kind, const char* category, const char* field) {
    const bool stage = ctx.request == "TakeOfferingLevelRewardReq";
    const auto* area = stage ? "offering_id" : "city_id";
    fields(ctx.in, {area, field});
    const auto city_id = id(ctx.in, area);
    const auto ids = ctx.in.at(field).is_array() ? batch(ctx.in, field) : Json::array({id(ctx.in, field)});
    Json actions = Json::array();
    std::set<int> unique;
    for (const auto& value : ids) {
        if (!unique.insert(positive(value)).second) throw Error("DUPLICATE_ID");
        actions.push_back({{"cityId", city_id}, {"kind", kind}, {"id", value}});
    }
    const auto& record = ctx.change("civic.claim", actions).at("civic").at(std::to_string(city_id));
    const auto& rewards = record.at("definition").at(category);
    auto items = Json::object();
    for (int tier : unique) {
        for (const auto& [item, amount] : rewards.at(std::to_string(tier)).at("rewards").items()) {
            const auto sum = domain::number(items.value(item, Json(0))) + positive(amount);
            if (sum > INT32_MAX) throw Error("ITEM_COUNT_OVERFLOW");
            items[item] = sum;
        }
    }
    auto reply = ctx.in;
    if (stage) {
        reply.erase("level");
        reply["take_level"] = ids.front();
    }
    reply["item_list"] = item_list(items);
    return reply;
}
} // namespace

Json civic_packet(Context& ctx) {
    if (ctx.request == "PlayerOfferingReq" || ctx.request == "LevelupCityReq") return contribute(ctx);
    if (ctx.request == "GetCityReputationMapInfoReq") return overview(ctx);
    if (ctx.request == "GetCityReputationInfoReq") return city(ctx);
    if (ctx.request == "TakeOfferingLevelRewardReq") return claim(ctx, "stage", "stages", "level");
    if (ctx.request == "TakeCityReputationLevelRewardReq") return claim(ctx, "level", "levels", "level");
    if (ctx.request == "TakeCityReputationExploreRewardReq") return claim(ctx, "explore", "explore", "explore_id_list");
    if (ctx.request == "TakeCityReputationParentQuestReq") return claim(ctx, "quest", "quests", "parent_quest_list");
    throw Error("UNKNOWN_REQUEST");
}
} // namespace io::xiaohua::protocol::handlers
