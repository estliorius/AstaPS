#pragma once
#include <io/xiaohua/protocol/dispatcher.hpp>

#include <filesystem>
#include <fstream>
#include <set>
#include <source_location>

namespace io::xiaohua::testing {
using domain::Json;
using std::string_view;
inline const Json empty = Json::object();

inline void require(bool ok, std::source_location at = std::source_location::current()) {
    if (!ok) throw std::runtime_error(std::string(at.file_name()) + ":" + std::to_string(at.line()));
}

inline Json examples(std::initializer_list<const char*> files) {
    Json data = empty;
    for (auto file : files) {
        std::ifstream stream(std::filesystem::path(__FILE__).parent_path().parent_path() / "examples" / file);
        require(stream.good());
        data.update(Json::parse(stream));
    }
    return data;
}

// One fixture exercises frame encoding, authentication context, conditional
// writes and responses. Rejections must preserve both storage and version.
template<bool write_default = true>
struct PacketFixture {
    explicit PacketFixture(Json rules) : players(db, std::move(rules)) {}
    protocol::Registry registry;
    storage::Repository db{":memory:"};
    domain::Players players;
    protocol::Dispatcher dispatcher{registry, players};
    std::int32_t uid = db.create_account("courier", "test password", 42).uid;
    std::set<std::string, std::less<>> tested;

    protocol::Frame frame(string_view name, const Json& input) const {
        protocol::Frame request{registry.id(name).value(), registry.encode("PacketHead", {{"client_sequence_id", 9}}),
                                registry.encode(name, input)};
        return protocol::Frame::parse(request.serialize());
    }

    void denied(string_view name, const Json& input, string_view code,
                std::source_location at = std::source_location::current()) const {
        const auto before = players.get(uid);
        try {
            dispatcher.dispatch(uid, frame(name, input), code == "REVISION_REQUIRED"
                ? std::nullopt : std::optional(before.version));
        } catch (const domain::Error& error) {
            if (error.what() != code)
                throw std::runtime_error("Unexpected error at line " + std::to_string(at.line()) + ": " + error.what());
            const auto after = players.get(uid);
            require(before.version == after.version && before.state == after.state, at);
            return;
        }
        throw std::runtime_error("Expected rejection at line " + std::to_string(at.line()));
    }

    Json send(string_view name, const Json& input = empty, bool write = write_default, string_view response_name = {}) {
        const auto version = players.get(uid).version;
        if (write) denied(name, input, "REVISION_REQUIRED");
        const auto reply = dispatcher.dispatch(uid, frame(name, input), write ? std::optional(version) : std::nullopt);
        require(reply.revision == version + write && players.get(uid).version == version + write);
        if (response_name.empty() && name.ends_with("Notify")) response_name = name;
        const auto response = response_name.empty() ? std::string(name.substr(0, name.size() - 3)) + "Rsp"
                                                    : std::string(response_name);
        const auto message = protocol::Frame::parse(reply.frame.serialize());
        require(registry.name(message.opcode) == response);
        require(registry.decode("PacketHead", message.header).at("client_sequence_id") == 9);
        tested.emplace(name);
        return registry.decode(response, message.body);
    }
};
} // namespace io::xiaohua::testing
