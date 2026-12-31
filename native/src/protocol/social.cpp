#include "social.hpp"
#include "visits.hpp"
#include <io/xiaohua/domain/values.hpp>

#include <map>
#include <utility>

namespace io::xiaohua::protocol {
namespace {
using domain::Error;
using domain::Json;
using social::Service;
using Uid = std::int32_t;

Uid target(const Json& in) {
    return domain::positive(in.value("target_uid", Json(0)));
}

// Project only UIDs. Even an accepted friend cannot see another user's
// player save, inbox, username, read position or other relationships.
Json contacts(const Json& view, const char* list, const char* field) {
    Json out = Json::object();
    for (const auto& item : view.at(list)) out[field].push_back({{"uid", item.at("uid")}});
    return out;
}

Json friends(Service& service, Uid uid, const Json&) {
    return contacts(service.view(uid), "friends", "friend_list");
}

Json applications(Service& service, Uid uid, const Json&) {
    return contacts(service.view(uid), "incoming", "ask_friend_list");
}

Json blacklist(Service& service, Uid uid, const Json&) {
    return contacts(service.view(uid), "blocked", "friend_brief_list");
}

Json ask(Service& service, Uid uid, const Json& in) {
    const auto result = service.execute(uid, "friend.request", {{"targetUid", target(in)}});
    // A crossed request still requires an explicit decision by its recipient.
    if (result.at("status") == "incoming") throw Error("INCOMING_REQUEST");
    return {{"target_uid", result.at("targetUid")}};
}

Json decide(Service& service, Uid uid, const Json& in) {
    constexpr auto accept = "DealAddFriendResultType_DEAL_ADD_FRIEND_ACCEPT";
    constexpr auto reject = "DealAddFriendResultType_DEAL_ADD_FRIEND_REJECT";
    // Proto3 omits REJECT (zero). Unknown enum values decode as integers.
    const auto decision = in.value("deal_add_friend_result", Json(reject));
    if (decision != accept && decision != reject) throw Error("INVALID_FRIEND_DECISION");
    const auto result = service.execute(uid, decision == accept ? "friend.accept" : "friend.decline",
                                        {{"targetUid", target(in)}});
    return {{"target_uid", result.at("targetUid")}, {"deal_add_friend_result", decision}};
}

Json remove_friend(Service& service, Uid uid, const Json& in) {
    const auto result = service.execute(uid, "friend.remove", {{"targetUid", target(in)}});
    return {{"target_uid", result.at("targetUid")}};
}

Json chat_info(const Json& message, Uid viewer, std::int64_t read_through) {
    Json info{{"uid", message.at("senderUid")}, {"to_uid", message.at("targetUid")},
              {"text", message.at("text")},
              {"is_read", message.at("senderUid") == viewer || message.at("id") <= read_through}};
    // SQLite uses 64-bit IDs. Never wrap a cursor or report a failed send
    // after the service has committed a message outside the wire range.
    if (message.at("id") <= UINT32_MAX) info["sequence"] = message.at("id");
    const auto& time = message.at("sentAt");
    if (time >= 0 && time <= UINT32_MAX) info["time"] = time;
    return info;
}

Json send(Service& service, Uid uid, const Json& in) {
    if (!in.contains("text")) throw Error("UNSUPPORTED_CHAT_CONTENT");
    const auto message = service.execute(uid, "chat.send", {{"targetUid", target(in)}, {"text", in.at("text")}});
    return {{"chat_info", chat_info(message, uid, 0)}};
}

Json history(Service& service, Uid uid, const Json& in) {
    Json args{{"targetUid", target(in)}};
    if (in.contains("pull_num")) args["limit"] = in.at("pull_num");
    if (in.contains("from_sequence")) args["beforeId"] = in.at("from_sequence");
    const auto page = service.execute(uid, "chat.history", args);
    const auto cursor = page.at("readThrough").get<std::int64_t>();
    Json out = Json::object();
    for (const auto& message : page.at("messages"))
        out["chat_info"].push_back(chat_info(message, uid, cursor));
    return out;
}

Json recent(Service& service, Uid uid, const Json& in) {
    const auto limit = domain::number(in.value("pull_num", Json(60)), 1, 60);
    const auto before = in.value("begin_sequence", 0U);
    const auto view = service.view(uid);
    std::map<std::int64_t, Json> latest;
    for (const auto& peer : view.at("friends")) {
        // Membership alone grants no access. Recheck both accounts and blocks
        // in chat.history, including if a contact changed since view().
        Json page;
        try {
            page = service.execute(uid, "chat.history", {{"targetUid", peer.at("uid")}, {"limit", 1}});
        } catch (const Error& error) {
            const std::string_view code = error.what();
            if (code == "NOT_FRIENDS" || code == "ACCOUNT_UNAVAILABLE") continue;
            throw;
        }
        if (page.at("messages").empty()) continue;
        const auto& message = page.at("messages").front();
        const auto id = message.at("id").get<std::int64_t>();
        if (before && id >= before) continue;
        latest.emplace(id, chat_info(message, uid, page.at("readThrough").get<std::int64_t>()));
        if (latest.size() > static_cast<std::size_t>(limit)) latest.erase(latest.begin());
    }
    Json out = Json::object();
    for (auto& item : latest) out["chat_info"].push_back(std::move(item.second));
    return out;
}

Json read(Service& service, Uid uid, const Json& in) {
    // This request has no sequence. Mark through the latest message in this
    // snapshot only. A later arrival must remain unread.
    const auto peer = target(in);
    const auto page = service.execute(uid, "chat.history", {{"targetUid", peer}, {"limit", 1}});
    const auto& messages = page.at("messages");
    if (!messages.empty())
        service.execute(uid, "chat.read", {{"targetUid", peer}, {"messageId", messages.back().at("id")}});
    return Json::object();
}

Json show_avatars(Service& service, Uid uid, const Json& in) {
    const auto peer = domain::positive(in.value("uid", Json(0)));
    const auto view = service.execute(uid, "friend.showcase", {{"targetUid", peer}});
    Json result{{"uid", peer}};
    for (const auto& avatar : view.at("avatarIds"))
        result["show_avatar_info_list"].push_back({{"avatar_id", avatar}});
    return result;
}

constexpr SocialRoute routes[] = {
    {"GetPlayerFriendListReq", "GetPlayerFriendListRsp", friends},
    {"GetPlayerAskFriendListReq", "GetPlayerAskFriendListRsp", applications},
    {"GetPlayerBlacklistReq", "GetPlayerBlacklistRsp", blacklist},
    {"AskAddFriendReq", "AskAddFriendRsp", ask},
    {"DealAddFriendReq", "DealAddFriendRsp", decide},
    {"DeleteFriendReq", "DeleteFriendRsp", remove_friend},
    {"PrivateChatReq", "PrivateChatNotify", send},
    {"PullPrivateChatReq", "PullPrivateChatRsp", history},
    {"PullRecentChatReq", "PullRecentChatRsp", recent},
    {"ReadPrivateChatReq", "ReadPrivateChatRsp", read},
    {"GetFriendShowAvatarInfoReq", "GetFriendShowAvatarInfoRsp", show_avatars},
    {"SetFriendEnterHomeOptionReq", "PlayerHomeCompInfoNotify", visits::configure},
    {"PlayerApplyEnterHomeResultReq", "PlayerApplyEnterHomeResultRsp", visits::decide},
    {"HomeKickPlayerReq", "HomeKickPlayerRsp", visits::kick},
};
} // namespace

std::span<const SocialRoute> social_routes() { return routes; }

} // namespace io::xiaohua::protocol
