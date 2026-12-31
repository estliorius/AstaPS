#include "packet_fixture.hpp"
#include "../src/protocol/binary.hpp"

using namespace io::xiaohua;
using namespace io::xiaohua::testing;

int main() {
    PacketFixture<> f(empty);
    constexpr auto name = "UnionCmdNotify";
    const auto item = [&](string_view key, const Json& body = empty) {
        return Json{{"message_id", f.registry.id(key).value()},
                    {"body", protocol::binary::base64(f.registry.encode(key, body))}};
    };
    const auto decode = [&](const Json& reply, string_view key) {
        require(reply.at("message_id") == f.registry.id(key).value());
        return f.registry.decode(key, protocol::binary::bytes(reply.value("body", ""), 524288, "TEST"));
    };
    const auto read = item("GetPlayerSocialDetailReq", {{"uid", f.uid}});
    const auto change = item("SetPlayerSignatureReq", {{"signature", "First"}});
    const Json sequence{{"cmd_list", {change, read, item("SetPlayerNameReq", {{"nick_name", "小花"}}), read}}};
    const auto version = f.players.get(f.uid).version;
    const auto responses = f.send(name, sequence).at("cmd_list");
    require(responses.size() == 4);
    require(decode(responses[0], "SetPlayerSignatureRsp").at("signature") == "First");
    require(decode(responses[1], "GetPlayerSocialDetailRsp").at("detail_data").at("signature") == "First");
    require(decode(responses[2], "SetPlayerNameRsp").at("nick_name") == "小花");
    require(decode(responses[3], "GetPlayerSocialDetailRsp").at("detail_data").at("nickname") == "小花");
    try {
        f.dispatcher.dispatch(f.uid, f.frame(name, sequence), version);
        require(false);
    } catch (const storage::Conflict&) {}
    // Pure reads have the same precondition, but no persisted changes.
    const Json reads{{"cmd_list", {read, read}}};
    f.denied(name, reads, "REVISION_REQUIRED");
    const auto result = f.dispatcher.dispatch(f.uid, f.frame(name, reads), version + 1);
    require(result.revision == version + 1 && f.players.get(f.uid).version == version + 1);
    require(f.registry.decode(name, result.frame.body).at("cmd_list")[0] == responses[3]);

    // Message body omitted for an empty protobuf. Clearing must roll back if a later item fails.
    const Json clear{{"message_id", f.registry.id("SetPlayerSignatureReq").value()}};
    f.denied(name, {{"cmd_list", {clear, item("GetPlayerSocialDetailReq", {{"uid", 7}})}}}, "UID_MISMATCH");
    for (auto blocked : {"PingReq", "PlayerLoginReq", "GetPlayerTokenReq", "BargainOfferPriceReq", "UnionCmdNotify"})
        f.denied(name, {{"cmd_list", {clear, item(blocked)}}}, "INVALID_BATCH_MEMBER");
    f.denied(name, {{"cmd_list", {Json{{"message_id", 65535}}}}}, "INVALID_BATCH_MEMBER");
    Json many = Json::array();
    for (int i = 0; i < 17; ++i) many.push_back(read);
    f.denied(name, {{"cmd_list", many}}, "INVALID_BATCH");
    auto large = read;
    large["body"] = protocol::binary::base64(std::string(65537, 'x'));
    f.denied(name, {{"cmd_list", {clear, large}}}, "BATCH_TOO_LARGE");
    const auto out = f.send(name, {{"cmd_list", {clear, read}}}).at("cmd_list");
    require(!decode(out[1], "GetPlayerSocialDetailRsp").at("detail_data").contains("signature"));
}
