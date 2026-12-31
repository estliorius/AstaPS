#include "../src/protocol/onboarding.hpp"

#include <filesystem>
#include <fstream>
#include <set>
#include <source_location>

namespace {
using namespace io::xiaohua;
using domain::Json;
using std::string_view;

void require(bool ok, std::source_location at = std::source_location::current()) {
    if (!ok) throw std::runtime_error("Onboarding packet assertion at line " + std::to_string(at.line()));
}

Json rules() {
    std::ifstream file(std::filesystem::path(__FILE__).parent_path().parent_path() / "examples" / "onboarding.json");
    require(file.good());
    return Json::parse(file);
}

struct Fixture {
    protocol::Registry registry;
    storage::Repository db{":memory:"};
    domain::Players players{db, rules()};
    protocol::Dispatcher dispatcher{registry, players};
    const std::int32_t uid = db.create_account("starter", "test password", 42).uid;
    std::set<string_view> tested;

    protocol::Frame frame(string_view name, const Json& input) const {
        return {registry.id(name).value(), {}, registry.encode(name, input)};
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
        throw std::runtime_error("Expected failure at line " + std::to_string(at.line()));
    }

    Json send(string_view name, const Json& input, string_view response) {
        denied(name, input, "REVISION_REQUIRED");
        const auto version = players.get(uid).version;
        const auto reply = dispatcher.dispatch(uid, frame(name, input), version);
        require(reply.revision == version + 1 && players.get(uid).version == version + 1);
        require(registry.name(reply.frame.opcode) == response);
        tested.insert(name);
        return registry.decode(response, reply.frame.body);
    }
};
} // namespace

int main() {
    Fixture f;
    constexpr auto born = "SetPlayerBornDataReq", input = "_UiSettingInputTypeNotify", read = "PushTipsReadFinishReq";
    const Json selected{{"avatar_id", 7}, {"nick_name", "风铃"}}, first_tip{{"push_tips_id", 1}};
    f.denied(born, Json::object(), "MISSING_FIELD");
    f.denied(born, {{"avatar_id", UINT32_MAX}}, "OUT_OF_RANGE");
    f.denied(born, {{"avatar_id", 99}}, "UNKNOWN_STARTER");
    f.denied(born, {{"avatar_id", 8}, {"nick_name", " "}}, "EMPTY_TEXT");
    f.denied(read, first_tip, "EMPTY_ROSTER");
    f.denied(input, Json::object(), "INVALID_INPUT_TYPE");
    f.denied(input, {{"_input_type", 10}}, "INVALID_INPUT_TYPE");
    const auto preference = [&](string_view suffix, string_view value) {
        Json data{{"_input_type", "_UiSettingInputType_UI_SETTING_INPUT_TYPE_" + std::string(suffix)}};
        require(f.send(input, data, input) == data);
        require(f.players.get(f.uid).state.at("onboarding").at("inputType") == std::string(value));
    };
    preference("KEYBOARD", "keyboard");
    const auto before = f.players.get(f.uid);
    domain::Players::Transaction other(f.players, f.uid, before.version);
    other.apply("onboarding.start", {{"avatarId", 8}});
    require(f.send(born, selected, "SetPlayerBornDataRsp").empty());
    try {
        other.commit();
        require(false);
    } catch (const storage::Conflict&) {}
    const auto started = f.players.get(f.uid);
    require(started.state.at("onboarding").at("avatarId") == 7 && started.state.at("profile").at("nickname") == "风铃");
    require(started.state.at("inventory") == Json{{"101", 4}});
    f.denied(born, {{"avatar_id", 8}}, "ALREADY_STARTED");
    f.denied(read, {{"push_tips_id", 9}}, "UNKNOWN_TUTORIAL");
    require(f.send(read, first_tip, "PushTipsReadFinishRsp") == first_tip);
    preference("CONTROLLER", "controller");
    preference("TOUCHSCREEN", "touchscreen");
    const auto final_state = f.players.get(f.uid).state;
    require(final_state.at("onboarding").at("tutorials").contains("1"));
    require(final_state.at("inventory") == started.state.at("inventory"));
    require(f.tested.size() == protocol::handlers::onboarding_requests.size());
    for (auto name : protocol::handlers::onboarding_requests) require(f.tested.contains(name));
}
