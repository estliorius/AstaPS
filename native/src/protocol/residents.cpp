#include "residents.hpp"
#include <io/xiaohua/domain/economy.hpp>
#include <io/xiaohua/domain/rule_data.hpp>
#include <set>

namespace io::xiaohua::protocol::handlers {
namespace {
using domain::rule_data::fields;

Json summon(Context& ctx) {
    fields(ctx.in, {"avatar_id", "suit_id", "guid"});
    const Json args{{"avatarId", id(ctx.in, "avatar_id")}, {"eventId", id(ctx.in, "suit_id")},
                    {"guid", id(ctx.in, "guid")}};
    const auto& active = ctx.change("residents.summon", args).at("residents").at("active");
    if (active.at("expiresAt") > UINT32_MAX) throw Error("INVALID_TIME");
    auto record = ctx.in;
    record["event_id"] = active.at("eventId");
    record["event_over_time"] = active.at("expiresAt");
    return {{"summon_event_list", Json::array({record})}};
}

Json finish(Context& ctx) {
    fields(ctx.in, {"event_id"});
    const int event = id(ctx.in, "event_id");
    const auto& data = ctx.change("residents.finish", {{"eventId", event}}).at("residents");
    Json result{{"is_event_trigger", true}};
    for (const auto& saved : data.at("pending")) {
        Json record{{"event_id", saved.at("eventId")}, {"avatar_id", saved.at("avatarId")},
                    {"suite_id", saved.at("eventId")}, {"guid", saved.at("guid")}};
        if (saved.at("eventId") == event) result["reward_event"] = record;
        result["pending_list"].push_back(std::move(record));
    }
    return result;
}

Json talk(Context& ctx) {
    fields(ctx.in, {"avatar_id", "talk_id"});
    const int avatar = id(ctx.in, "avatar_id");
    const Json args{{"avatarId", avatar}, {"talkId", id(ctx.in, "talk_id")}};
    const auto& data = ctx.change("residents.talk", args).at("residents");
    std::set<int> ids;
    const auto today = domain::economy::period(ctx.now(), "daily");
    for (const auto& [key, record] : section(data, "daily").items()) {
        if (record.at("period") == today && record.at("avatarId") == avatar) ids.insert(identifier(key));
    }
    for (auto group : {"claimed", "pending"})
        for (const auto& record : section(data, group))
            if (record.at("avatarId") == avatar) ids.insert(positive(record.at("talkId")));
    const auto& active = section(data, "active");
    if (active.contains("talkId") && active.at("avatarId") == avatar && active.at("expiresAt") > ctx.now())
        ids.insert(positive(active.at("talkId")));
    return {{"avatar_talk_info", {{"avatar_id", avatar}, {"finish_talk_id_list", ids}}}};
}

Json claim(Context& ctx) {
    fields(ctx.in, {"avatar_id", "event_id"});
    const int event = id(ctx.in, "event_id");
    const auto& data = section(ctx.read(), "residents");
    const auto saved = section(section(data, "pending"), std::to_string(event));
    ctx.change("residents.claim", {{"avatarId", id(ctx.in, "avatar_id")}, {"eventId", event}});
    return {{"event_id", event}, {"item_list", item_list(saved.at("rewards"))}};
}

Json collect(Context& ctx) {
    fields(ctx.in, {});
    const auto& data = ctx.change("residents.collect", Json::object()).at("residents");
    const auto next = (domain::economy::period(ctx.now(), "daily") + 1) * 86400 - 14400;
    if (next > UINT32_MAX) throw Error("INVALID_TIME");
    std::int64_t balance = 0;
    for (const auto& saved : section(data, "balances")) balance += positive(saved);
    return {{"fetter_exp", {{"store_limit", ctx.players.catalog().at("residents").at("storeLimit")},
                            {"store_value", balance}, {"next_refresh_time", next}}}};
}
} // namespace

Json residents_packet(Context& ctx) {
    if (ctx.request == "HomeAvatarSummonEventReq") return summon(ctx);
    if (ctx.request == "HomeAvatarSummonFinishReq") return finish(ctx);
    if (ctx.request == "HomeAvatarTalkReq") return talk(ctx);
    if (ctx.request == "HomeAvatarRewardEventGetReq") return claim(ctx);
    if (ctx.request == "HomeResourceTakeFetterExpReq") return collect(ctx);
    throw Error("UNKNOWN_REQUEST");
}
} // namespace io::xiaohua::protocol::handlers
