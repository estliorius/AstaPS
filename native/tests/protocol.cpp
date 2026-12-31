#include <io/xiaohua/protocol/frame.hpp>
#include <io/xiaohua/protocol/registry.hpp>
#include <future>
#include <iostream>
#include <stdexcept>
#include <vector>

using namespace io::xiaohua::protocol;
namespace {
void require(bool yes) {
    if (!yes) throw std::runtime_error("protocol check failed");
}
template<class Fn> void rejects(Fn fn) {
    try { fn(); } catch (const std::invalid_argument&) { return; }
    throw std::runtime_error("invalid packet accepted");
}
} // namespace

int main() {
    Registry registry;
    require(registry.file_count() == 6733 && registry.command_count() == 2199);
    require(registry.id("PingReq") == 7921 && registry.name(25922) == "PingRsp");
    require(!registry.name(0) && !registry.id("unassigned"));
    require(registry.describe("PingReq").at("name") == "io.xiaohua.protocol.PingReq");
    auto payload = registry.encode("PingReq", {{"seq", 11}, {"client_time", 37}});
    require(payload == std::string("\x60\x0b\x68\x25", 4));
    auto header = registry.encode("PacketHead", {{"client_sequence_id", 57}, {"sent_ms", "5000000000"}});
    require(registry.decode("PacketHead", header).at("sent_ms") == "5000000000");
    const auto wire = Frame{7921, header, payload}.serialize();
    const auto frame = Frame::parse(wire);
    require(frame.opcode == 7921 && frame.header == header && frame.body == payload);
    require(registry.decode("PingReq", frame.body).at("seq") == 11);
    auto high = Frame{65535, {}, std::string(70000, 'a')};
    require(Frame::parse(high.serialize()).body == high.body && Frame::parse(high.serialize()).opcode == 65535);
    for (std::size_t size = 0; size < wire.size(); ++size) {
        rejects([&]{ (void)Frame::parse(wire.substr(0, size)); });
    }
    for (std::size_t i : std::vector<std::size_t>{0,1,4,5,6,7,8,9,wire.size()-2,wire.size()-1}) {
        auto invalid = wire;
        invalid[i] ^= 1;
        rejects([&]{ (void)Frame::parse(invalid); });
    }
    rejects([&]{ (void)Frame::parse(wire + wire); });
    rejects([]{ (void)Frame{0, {}, {}}.serialize(); });
    rejects([]{ (void)Frame{1, std::string(4097, 'a'), {}}.serialize(); });
    rejects([]{ (void)Frame{1, {}, std::string(max_body_bytes+1, 'a')}.serialize(); });
    rejects([&]{ registry.encode("PingReq", {{"invalid_field", 1}}); });
    rejects([&]{ registry.decode("PingReq", "\x80"); });
    rejects([&]{ registry.decode("NotRegistered", {}); });
    std::vector<std::future<void>> workers;
    for (int i = 0; i < 4; ++i) workers.emplace_back(std::async(std::launch::async, [&] {
        for (int n = 1; n <= 100; ++n) {
            auto encoded = registry.encode("PlayerDataNotify", {{"nick_name", "测试"}, {"server_time", n}});
            require(registry.decode("PlayerDataNotify", encoded).at("nick_name") == "测试");
        }
    }));
    for (auto& worker : workers) worker.get();
    registry.verify_all();
    auto entries = registry.list();
    unsigned high_ids = 0;
    for (const auto& entry : entries) {
        const auto type = entry.at("name").get<std::string>();
        const auto opcode = entry.at("opcode").get<unsigned>();
        if (opcode > 32767) ++high_ids;
        require(registry.id(type) == opcode);
        require(registry.decode(type, registry.encode(type, nlohmann::json::object())).is_object());
    }
    require(high_ids == 16);
    std::cout << registry.file_count() << " schemas verified and " << entries.size() << " command round trips\n";
}
