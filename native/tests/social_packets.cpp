#include "private_directory.hpp"
#include <io/xiaohua/protocol/dispatcher.hpp>
#include <io/xiaohua/social/service.hpp>

#include <sqlite3.h>

#include <iostream>
#include <random>
#include <source_location>

namespace {
using namespace io::xiaohua;
using domain::Json;
using protocol::Frame;
using std::string_view;
namespace fs = std::filesystem;

void require(bool ok, std::source_location where = std::source_location::current()) {
    if (!ok) throw std::runtime_error("Social packet check failed on line " + std::to_string(where.line()));
}

template<class Exception = domain::Error, class Action>
void rejects(Action action, string_view code = {}, std::source_location where = std::source_location::current()) {
    try {
        action();
    } catch (const Exception& error) {
        if (code.empty() || code == error.what()) return;
        throw std::runtime_error("Unexpected error on line " + std::to_string(where.line()) + ": " + error.what());
    }
    throw std::runtime_error("Request accepted on line " + std::to_string(where.line()));
}

struct Temporary {
    fs::path root = fs::temp_directory_path() / ("astaps-social-packets-" + std::to_string(std::random_device{}()));
    Temporary() { require(io::xiaohua::test::create_private_directory(root)); }
    ~Temporary() {
        std::error_code ignored;
        fs::remove_all(root, ignored);
    }
};

const Json one{{"target_uid", 1}};
const Json two{{"target_uid", 2}};
const Json accept{{"target_uid", 1}, {"deal_add_friend_result", "DealAddFriendResultType_DEAL_ADD_FRIEND_ACCEPT"}};

struct Fixture {
    Temporary temporary;
    const fs::path file = temporary.root / "test.db";
    storage::Repository db{file};
    domain::Players players{db};
    social::Service service{file};
    protocol::Registry registry;
    protocol::Dispatcher dispatcher{registry, players, &service};

    Fixture() {
        for (int uid = 1; uid <= 3; ++uid)
            db.create_account("private-name-" + std::to_string(uid), "test-only-password", uid);
        players.execute(1, "profile.update", {{"nickname", "Name"}, {"signature", "Private"}});
    }

    Frame frame(string_view name, const Json& body) const {
        const auto head = registry.encode("PacketHead", {{"client_sequence_id", 37}});
        return {registry.id(name).value(), head, registry.encode(name, body)};
    }

    Json send(int uid, string_view name, const Json& body = Json::object()) const {
        auto request = frame(name, body);
        // An unknown wire field with the ChatInfo.uid number must not change the sender.
        if (name == "PrivateChatReq") request.body += "\x58\x03";
        const auto reply = dispatcher.dispatch(uid, Frame::parse(request.serialize()), {});
        require(!reply.revision);
        const auto response = Frame::parse(reply.frame.serialize());
        const auto head = registry.decode("PacketHead", response.header);
        require(head.at("client_sequence_id") == 37 && head.contains("sent_ms"));
        const auto expected = name == "PrivateChatReq" ? "PrivateChatNotify" :
            std::string(name.substr(0, name.size() - 3)) + "Rsp";
        require(registry.name(response.opcode) == expected);
        return registry.decode(expected, response.body);
    }

    void error(int uid, string_view name, const Json& body, string_view code,
               std::source_location where = std::source_location::current()) const {
        rejects([&] { send(uid, name, body); }, code, where);
    }
};

void availability(Fixture& f) {
    const protocol::Dispatcher base(f.registry, f.players);
    auto expected = base.supported();
    require(expected.size() == protocol::Dispatcher::catalog(f.registry, false, false, false).size());
    for (auto name : {"GetPlayerFriendListReq", "GetPlayerAskFriendListReq", "GetPlayerBlacklistReq",
                      "AskAddFriendReq", "DealAddFriendReq", "DeleteFriendReq", "PrivateChatReq",
                      "PullPrivateChatReq", "PullRecentChatReq", "ReadPrivateChatReq", "GetFriendShowAvatarInfoReq",
                      "SetFriendEnterHomeOptionReq", "PlayerApplyEnterHomeResultReq", "HomeKickPlayerReq"}) {
        expected.push_back(name);
        rejects([&] { base.dispatch(1, f.frame(name, Json::object()), {}); }, "UNSUPPORTED_PACKET");
    }
    require(f.dispatcher.supported() == expected);
    auto req = f.frame("AskAddFriendReq", two);
    rejects<std::invalid_argument>([&] { f.dispatcher.dispatch(0, req, {}); });
    req.header = f.registry.encode("PacketHead", {{"_fragment_count", 2}});
    rejects<std::invalid_argument>([&] { f.dispatcher.dispatch(1, req, {}); });
    req.header.clear();
    req.body += "\x80";
    rejects<std::invalid_argument>([&] { f.dispatcher.dispatch(1, req, {}); });
    f.error(1, "AskAddFriendReq", one, "SELF_TARGET");
    f.error(1, "AskAddFriendReq", Json::object(), "OUT_OF_RANGE");
    f.error(1, "AskAddFriendReq", {{"target_uid", UINT32_MAX}}, "OUT_OF_RANGE");
    f.error(1, "AskAddFriendReq", {{"target_uid", 4}}, "ACCOUNT_UNAVAILABLE");
    f.error(4, "GetPlayerFriendListReq", Json::object(), "ACCOUNT_UNAVAILABLE");
    f.error(1, "PrivateChatNotify", Json::object(), "UNSUPPORTED_PACKET");
    require(f.service.view(1).at("outgoing").empty());
}

void friendship(Fixture& f) {
    require(f.send(1, "AskAddFriendReq", {{"target_uid", 2}, {"source_id", 3}}) == two);
    require(f.send(1, "AskAddFriendReq", two) == two);
    require(f.send(1, "GetPlayerAskFriendListReq").empty());
    require(f.send(2, "GetPlayerFriendListReq").empty());
    f.error(2, "AskAddFriendReq", one, "INCOMING_REQUEST");
    f.error(1, "DealAddFriendReq", {{"target_uid", 2}, {"deal_add_friend_result", 1}}, "NO_INCOMING_REQUEST");
    f.error(2, "DealAddFriendReq", {{"target_uid", 1}, {"deal_add_friend_result", 2}}, "INVALID_FRIEND_DECISION");
    f.error(1, "PrivateChatReq", {{"target_uid", 2}, {"text", "pending"}}, "NOT_FRIENDS");
    require(f.send(2, "GetPlayerAskFriendListReq") == Json::parse(R"({"ask_friend_list":[{"uid":1}]})"));
    require(f.send(2, "DealAddFriendReq", one) == one); // omitted enum is REJECT
    require(f.send(2, "GetPlayerAskFriendListReq").empty());
    f.send(1, "AskAddFriendReq", two);
    require(f.send(2, "DealAddFriendReq", accept) == accept);
    require(f.send(2, "DealAddFriendReq", accept) == accept);
    require(f.send(2, "GetPlayerFriendListReq") == Json::parse(R"({"friend_list":[{"uid":1}]})"));
    require(f.send(1, "GetPlayerFriendListReq") == Json::parse(R"({"friend_list":[{"uid":2}]})"));
    require(f.send(2, "ReadPrivateChatReq", one).empty());
    f.error(1, "AskAddFriendReq", two, "ALREADY_FRIENDS");
}

void chat(Fixture& f) {
    f.error(2, "PrivateChatReq", one, "UNSUPPORTED_CHAT_CONTENT");
    f.error(2, "PrivateChatReq", {{"target_uid", 1}, {"icon", 1}}, "UNSUPPORTED_CHAT_CONTENT");
    f.error(2, "PrivateChatReq", {{"target_uid", 1}, {"text", " "}}, "EMPTY_TEXT");
    f.error(2, "PrivateChatReq", {{"target_uid", 1}, {"text", std::string(257, 'a')}}, "TEXT_TOO_LONG");
    require(f.send(1, "PullPrivateChatReq", two).empty());
    const auto sent = f.send(1, "PrivateChatReq", {{"target_uid", 2}, {"text", "/你好 🍀"}}).at("chat_info");
    const auto stored = f.service.execute(2, "chat.history", {{"targetUid", 1}}).at("messages").front();
    require(sent == Json({{"uid", 1}, {"to_uid", 2}, {"text", "/你好 🍀"}, {"time", stored.at("sentAt")},
                          {"sequence", stored.at("id")}, {"is_read", true}}));
    auto received = sent;
    received.erase("is_read");
    require(f.send(2, "PullPrivateChatReq", one).at("chat_info") == Json::array({received}));
    f.error(3, "PullPrivateChatReq", one, "NOT_FRIENDS");
    f.error(3, "ReadPrivateChatReq", one, "NOT_FRIENDS");
    require(f.send(3, "PullRecentChatReq").empty());

    f.send(1, "AskAddFriendReq", {{"target_uid", 3}});
    f.send(3, "DealAddFriendReq", accept);
    auto other = f.send(3, "PrivateChatReq", {{"target_uid", 1}, {"text", "separate"}}).at("chat_info");
    auto reply = f.send(2, "PrivateChatReq", {{"target_uid", 1}, {"text", "reply"}}).at("chat_info");
    require(f.send(2, "PullRecentChatReq").at("chat_info") == Json::array({reply}));
    other.erase("is_read");
    reply.erase("is_read");
    require(f.send(1, "PullRecentChatReq").at("chat_info") == Json::array({other, reply}));
    require(f.send(1, "PullRecentChatReq", {{"pull_num", 1}}).at("chat_info") == Json::array({reply}));
    require(f.send(1, "PullRecentChatReq", {{"begin_sequence", reply.at("sequence")}}).at("chat_info") ==
            Json::array({other}));
    require(f.send(1, "PullPrivateChatReq", {{"target_uid", 2}, {"pull_num", 1}}).at("chat_info") ==
            Json::array({reply}));
    require(f.send(1, "PullPrivateChatReq", {{"target_uid", 2}, {"from_sequence", reply.at("sequence")}})
                .at("chat_info") == Json::array({sent}));
    f.error(1, "PullPrivateChatReq", {{"target_uid", 2}, {"pull_num", UINT32_MAX}}, "OUT_OF_RANGE");
    f.error(1, "PullRecentChatReq", {{"pull_num", 61}}, "OUT_OF_RANGE");
    require(f.service.view(1).at("unread") == 2 && f.service.view(2).at("unread") == 1);
    require(f.send(1, "ReadPrivateChatReq", two).empty());
    require(f.service.view(1).at("unread") == 1 && f.service.view(2).at("unread") == 1);
    reply["is_read"] = true;
    require(f.send(1, "PullPrivateChatReq", two).at("chat_info") == Json::array({sent, reply}));
    f.service.execute(2, "chat.send", {{"targetUid", 1}, {"text", "later"}});
    require(f.service.view(1).at("unread") == 2);
}

void revoke(Fixture& f) {
    f.db.set_disabled(3, true);
    require(f.send(1, "PullRecentChatReq").at("chat_info").size() == 1);
    f.error(1, "PullPrivateChatReq", {{"target_uid", 3}}, "ACCOUNT_UNAVAILABLE");
    f.error(3, "PullRecentChatReq", Json::object(), "ACCOUNT_UNAVAILABLE");
    require(f.send(1, "DeleteFriendReq", {{"target_uid", 3}}) == Json({{"target_uid", 3}}));
    f.db.set_disabled(3, false);
    f.error(3, "PullPrivateChatReq", one, "NOT_FRIENDS");
    f.service.execute(2, "friend.block", {{"targetUid", 1}});
    require(f.send(2, "GetPlayerBlacklistReq") == Json::parse(R"({"friend_brief_list":[{"uid":1}]})"));
    require(f.send(1, "GetPlayerBlacklistReq").empty());
    require(f.send(1, "GetPlayerFriendListReq").empty());
    require(f.send(1, "PullRecentChatReq").empty());
    f.error(1, "AskAddFriendReq", two, "ACCOUNT_UNAVAILABLE");
    f.error(2, "PullPrivateChatReq", one, "ACCOUNT_UNAVAILABLE");
    f.error(1, "ReadPrivateChatReq", two, "ACCOUNT_UNAVAILABLE");
    f.error(1, "PrivateChatReq", {{"target_uid", 2}, {"text", "blocked"}}, "ACCOUNT_UNAVAILABLE");
    f.service.execute(2, "friend.unblock", {{"targetUid", 1}});
    f.send(1, "AskAddFriendReq", two);
    f.send(2, "DealAddFriendReq", accept);
    require(f.send(1, "PullPrivateChatReq", two).empty());
}

void large_sequence(Fixture& f) {
    sqlite3* raw = nullptr;
    const auto path = f.file.u8string();
    const auto rc = sqlite3_open_v2(reinterpret_cast<const char*>(path.c_str()), &raw, SQLITE_OPEN_READWRITE, nullptr);
    std::unique_ptr<sqlite3, decltype(&sqlite3_close_v2)> db(raw, sqlite3_close_v2);
    require(rc == SQLITE_OK);
    require(sqlite3_exec(raw, "UPDATE sqlite_sequence SET seq=4294967294 WHERE name='social_messages'",
                         nullptr, nullptr, nullptr) == SQLITE_OK);
    const Json input{{"target_uid", 2}, {"text", "boundary"}};
    require(f.send(1, "PrivateChatReq", input).at("chat_info").at("sequence") == UINT32_MAX);
    require(!f.send(1, "PrivateChatReq", input).at("chat_info").contains("sequence"));
    require(!f.send(2, "PullRecentChatReq").at("chat_info").front().contains("sequence"));
    f.send(2, "ReadPrivateChatReq", one);
    require(f.service.view(2).at("friends").front().at("readThrough") == 4294967296LL);
}
void display(Fixture& f) {
    const Json request{{"uid", 1}};
    f.players.administer(1, "avatar.grant", {{"avatarId", 7}});
    f.players.administer(1, "profile.unlock", {{"type", "nameCard"}, {"id", 12}});
    f.players.execute(1, "profile.showCards", {{"nameCardIds", {12}}});
    f.players.execute(1, "profile.showAvatars", {{"avatarIds", {7}}, {"visible", false}});
    f.error(2, "GetFriendShowAvatarInfoReq", request, "NOT_FRIENDS");
    f.send(1, "AskAddFriendReq", two);
    f.error(2, "GetFriendShowAvatarInfoReq", request, "NOT_FRIENDS");
    f.send(2, "DealAddFriendReq", accept);
    require(f.send(2, "GetFriendShowAvatarInfoReq", request) == request);
    const Json peer{{"targetUid", 1}};
    require(f.service.execute(2, "friend.showcase", peer) == Json::parse(R"({"avatarIds":[],"nameCardIds":[12]})"));
    f.players.execute(1, "profile.showAvatars", {{"avatarIds", {7}}, {"visible", true}});
    require(f.send(2, "GetFriendShowAvatarInfoReq", request) ==
        Json::parse(R"({"uid":1,"show_avatar_info_list":[{"avatar_id":7}]})"));
    f.service.execute(1, "friend.block", {{"targetUid", 2}});
    f.error(2, "GetFriendShowAvatarInfoReq", request, "ACCOUNT_UNAVAILABLE");
}
} // namespace

int main() {
    Fixture fixture;
    const auto before = fixture.players.get(1);
    availability(fixture);
    friendship(fixture);
    chat(fixture);
    revoke(fixture);
    large_sequence(fixture);
    const auto after = fixture.players.get(1);
    require(after.version == before.version && after.state == before.state);
    require(!fixture.db.load_player(2) && !fixture.db.load_player(3));
    Fixture other;
    display(other);
    std::cout << "14 social packet handlers verified\n";
}
