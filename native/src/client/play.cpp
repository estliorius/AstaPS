#include "play.hpp"
#include <io/xiaohua/protocol/frame.hpp>
#include <io/xiaohua/support/json.hpp>

#include <array>
#include <charconv>
#include <istream>
#include <sstream>
#include <utility>

namespace io::xiaohua::client::detail {
namespace {
using Json = nlohmann::json;
using protocol::Frame;
using protocol::Registry;
using Revision = std::optional<std::int64_t>;

constexpr auto help = "help | status | sync | needs STORY | start STORY | choose STORY STAGE SEQUENCE CHOICE | "
                      "claim STORY | enter SCENE | interact ENTITY | fight ENCOUNTER AVATAR | "
                      "turn basic/flare/guard/mend [TARGET] | field.start FIELD AVATAR | field.tick | "
                      "field.skill strike/burst/guard/mend [TARGET] | field.retreat | quit";

struct Command {
    std::string name;
    const char* operation;
    Json args;
    bool packet = false;
    bool write = true;
};

Command parse(const std::vector<std::string>& words) {
    const auto& name = words.front();
    const auto n = words.size();
    auto id = [&](std::size_t index) {
        const auto& text = words.at(index);
        const auto end = text.data() + text.size();
        std::int32_t value{};
        const auto [pos, ec] = std::from_chars(text.data(), end, value);
        if (ec != std::errc{} || pos != end || text.front() == '0' || value < 1) throw Rejected{"INVALID_COMMAND"};
        return value;
    };
    if (n == 1 && (name == "sync" || name == "status"))
        return {name, "PersonalLineAllDataReq", Json::object(), true, false};
    if (n == 2 && name == "needs")
        return {name, "GetQuestLackingResourceReq", {{"quest_id", id(1)}}, true, false};
    if (n == 2 && name == "start")
        return {name, "UnlockPersonalLineReq", {{"personal_line_id", id(1)}}, true};
    if (n == 2 && name == "claim")
        return {name, "_AnecdoteFinishReq", {{"_anecdote_id", id(1)}}, true};
    if (n == 5 && name == "choose") {
        const Json op{{"index", id(2)}, {"value", id(4)}};
        return {name, "QuestUpdateQuestVarReq",
                {{"parent_quest_id", id(1)}, {"quest_id", id(2)}, {"parent_quest_var_seq", id(3)},
                 {"quest_var_op_list", Json::array({op})}}, true};
    }
    if (n == 2 && name == "enter") return {name, "scene.enter", {{"sceneId", id(1)}}};
    if (n == 2 && name == "interact") return {name, "scene.interact", {{"entityId", id(1)}}};
    if (n == 3 && name == "fight") return {name, "combat.start", {{"encounterId", id(1)}, {"avatarId", id(2)}}};
    if (n == 3 && name == "field.start") return {name, "field.start", {{"fieldId", id(1)}, {"avatarId", id(2)}}};
    if (n == 1 && name == "field.tick") return {name, "field.tick", Json::object()};
    if (n == 1 && name == "field.retreat") return {name, "field.retreat", Json::object()};
    if ((n == 2 || n == 3) && (name == "turn" || name == "field.skill")) {
        const auto& skill = words[1];
        const bool field = name == "field.skill";
        const bool attack = field ? skill == "strike" || skill == "burst" : skill == "basic" || skill == "flare";
        if (!attack && (n == 3 || (skill != "guard" && skill != "mend"))) throw Rejected{"INVALID_COMMAND"};
        Json args{{"skill", skill}};
        if (n == 3) args["target"] = id(2);
        return {name, field ? "field.skill" : "combat.turn", std::move(args)};
    }
    throw Rejected{"INVALID_COMMAND"};
}

std::uint32_t number(const Json& source, const char* key, bool zero = false) {
    if (zero && !source.contains(key)) return 0;
    const auto& value = source.at(key);
    require(value.is_number_unsigned() && (zero || value > 0) && value <= INT32_MAX);
    return value.get<std::uint32_t>();
}

// Only numeric fields and local labels cross the console boundary. The full
// player record can contain mail, user-entered text and private preferences.
void project_state(Json& event, const Json& state) {
    if (state.contains("scene") && state.at("scene").contains("sceneId"))
        event["scene"] = number(state.at("scene"), "sceneId");
    if (state.contains("stories")) {
        auto stages = Json::object();
        for (const auto& [key, story] : state.at("stories").items()) {
            if (story.contains("completedAt")) continue;
            require(!key.empty() && key.size() <= 10 && key.find_first_not_of("0123456789") == key.npos);
            stages[key] = number(story, "stageId");
        }
        event["stages"] = std::move(stages);
    }
    for (const auto* section : {"combat", "field"}) {
        if (!state.contains(section)) continue;
        const auto& battle = state.at(section);
        const bool field = std::string_view(section) == "field";
        const auto key = field ? "id" : "encounterId";
        if (battle.contains("active")) {
            const auto& active = battle.at("active");
            Json details{{"id", number(active, key)}, {"result", "active"}, {"enemies", Json::array()}};
            if (field) details["hp"] = number(active.at("member"), "hp", true);
            else details["turn"] = number(active, "turn", true);
            for (const auto& enemy : active.at("enemies")) {
                auto& list = details.at("enemies");
                const auto target = field ? number(enemy, "entityId") : list.size() + 1;
                list.push_back({{"target", target}, {"hp", number(enemy, "hp", true)}});
            }
            event[section] = std::move(details);
        } else if (battle.contains("last")) {
            const auto& last = battle.at("last");
            const auto& outcome = last.at("result");
            for (const auto* label : {"win", "defeat", "retreat", "timeout"}) {
                if (outcome == label) event[section] = {{"id", number(last, key)}, {"result", label}};
            }
        }
    }
}

void project_stories(Json& event, const Json& data) {
    constexpr std::array labels{"locked", "available", "active", "completed", "claimed"};
    auto stories = Json::object();
    if (data.contains("_anecdote_info_list")) {
        for (const auto& story : data.at("_anecdote_info_list")) {
            const auto id = std::to_string(number(story, "id"));
            const auto state = number(story, "state", true);
            require(state < labels.size() && !stories.contains(id));
            stories[id] = labels[state];
        }
    }
    event["stories"] = std::move(stories);
}

struct Packets {
    const Registry& schema;
    const std::string& token;
    int port;
    const Post& post;
    std::uint32_t sequence = 5;

    std::string frame(std::string_view name, const Json& args) {
        require(sequence < UINT32_MAX, "SEQUENCE_EXHAUSTED");
        const auto header = schema.encode("PacketHead", {{"client_sequence_id", ++sequence}});
        return Frame{schema.id(name).value(), header, schema.encode(name, args)}.serialize();
    }

    Json decode(const kcp::Response& reply, std::string_view name, std::uint32_t expected) const {
        require(reply.status == 200 && reply.revision && *reply.revision >= 0, "INVALID_REVISION");
        const auto response = Frame::parse(reply.body);
        require(response.opcode == schema.id(name), "UNEXPECTED_PACKET");
        const auto header = schema.decode("PacketHead", response.header);
        require(header.at("client_sequence_id") == expected, "SEQUENCE_MISMATCH");
        auto body = schema.decode(name, response.body);
        require(!body.contains("retcode") || body.at("retcode") == 0, "PACKET_REJECTED");
        return body;
    }

    // XK02 has a fixed turn count and a short idle deadline. Each command
    // uses a fresh two-turn stream with the authenticated session token.
    std::int64_t send(const Command& cmd, Revision expected, Json& event) {
        auto first = frame(cmd.operation, cmd.args);
        auto second = frame("_AnecdoteGetDataReq", Json::object());
        std::vector<kcp::Response> replies;
        if (port) {
            try {
                replies = kcp::exchange_many(port, {{token, expected, std::move(first)}, {token, {}, std::move(second)}});
            } catch (...) {
                throw Failure{"KCP_FAILED"};
            }
            require(!replies.empty(), "KCP_INCOMPLETE");
            if (replies[0].status != 200) rejected(replies[0].status, replies[0].body);
            require(replies.size() == 2 && replies[1].status == 200, "FOLLOWUP_FAILED");
        } else {
            replies.push_back(post(true, std::move(first), expected));
            try {
                replies.push_back(post(true, std::move(second), {}));
            } catch (const Rejected&) {
                throw Failure{"FOLLOWUP_FAILED"};
            }
        }
        std::string response(cmd.operation);
        response.replace(response.size() - 3, 3, "Rsp");
        const auto primary = decode(replies[0], response, sequence - 1);
        const auto summary = decode(replies[1], "_AnecdoteGetDataRsp", sequence);
        require(!expected || (*expected < INT64_MAX && *replies[0].revision == *expected + 1), "INVALID_REVISION");
        if (replies[0].revision != replies[1].revision) throw Rejected{"VERSION_CHANGED", true};
        event["request"] = cmd.operation;
        event["packets"] = 2;
        if (cmd.name == "needs") {
            const auto& info = primary.at("_lacking_resource_info");
            require(primary.at("quest_id") == cmd.args.at("quest_id"));
            for (const auto* key : {"_focused_parent_quest_id_list", "lacked_place_list"}) {
                if (!info.contains(key)) continue;
                const auto& ids = info.at(key);
                require(ids.is_array());
                for (const auto& id : ids) require(id.is_number_unsigned() && id > 0 && id <= INT32_MAX);
                event[key == std::string_view("lacked_place_list") ? "regions" : "prerequisites"] = ids;
            }
        }
        project_stories(event, summary);
        return *replies[0].revision;
    }
};
} // namespace

[[noreturn]] void rejected(int status, std::string_view code) {
    if (status == 401) throw Failure{"UNAUTHORIZED"};
    if (status == 409) throw Rejected{"CONFLICT", true};
    if (status == 422) {
        for (const auto* reason : {"STORY_ALREADY_STARTED", "PREREQUISITE_NOT_MET", "STORY_NOT_STARTED",
                                   "REWARD_NOT_READY", "UNKNOWN_STORY", "STALE_STORY_SEQUENCE", "STALE_STORY_STAGE",
                                   "UNKNOWN_STORY_CHOICE", "AVATAR_NOT_OWNED", "INVALID_COMBAT_TARGET", "SKILL_COOLDOWN",
                                   "NO_ACTIVE_COMBAT", "NO_ACTIVE_FIELD", "FIELD_COOLDOWN", "NO_FIELD_TARGET",
                                   "FIELD_SKILL_COOLDOWN", "WRONG_FIELD_SCENE", "BATTLE_IN_PROGRESS",
                                   "FIELD_IN_PROGRESS", "LEVEL_REQUIRED"}) {
            if (reason == code) throw Rejected{reason};
        }
        throw Rejected{"ACTION_REJECTED"};
    }
    throw Failure{"REQUEST_FAILED"};
}

void Console::run(const Registry& schema, std::uint32_t uid, const std::string& token, int kcp_port,
                  std::int64_t revision, const Post& post, const std::function<void()>& check_connection,
                  Json& report) const {
    Packets packets{schema, token, kcp_port, post};
    std::size_t commands = 0, errors = 0;
    bool stale = false;
    emit({{"event", "ready"}, {"version", revision}, {"edition", report.at("edition")},
          {"transport", report.at("transport")}, {"snapshotFrames", report.at("snapshotFrames")},
          {"hint", "help | status | quit"}});
    for (;;) {
        std::array<char, 514> line{};
        if (!input.getline(line.data(), line.size())) {
            if (input.eof() && !input.bad() && !input.gcount()) break;
            throw Failure{"COMMAND_INPUT_FAILED"};
        }
        auto size = static_cast<std::size_t>(input.gcount());
        if (!input.eof() && size) --size;
        if (size && line[size - 1] == '\r') --size;
        require(size <= 512, "COMMAND_INPUT_FAILED");
        std::istringstream stream(std::string(line.data(), size));
        std::vector<std::string> words;
        for (std::string word; stream >> word;) words.emplace_back(std::move(word));
        if (words.empty()) continue;
        if (words.size() == 1 && words[0] == "quit") break;
        ++commands;
        if (words.size() == 1 && words[0] == "help") {
            emit({{"event", "help"}, {"commands", help}});
            continue;
        }
        Json event{{"event", "command"}};
        try {
            const auto cmd = parse(words);
            event["command"] = cmd.name;
            if (stale && cmd.write) throw Rejected{"SYNC_REQUIRED"};
            check_connection();
            if (cmd.packet) {
                auto version = packets.send(cmd, cmd.write ? Revision{revision} : Revision{}, event);
                if (!cmd.write && cmd.name != "sync" && version != revision) throw Rejected{"VERSION_CHANGED", true};
                revision = version;
                if (cmd.name == "sync") stale = false;
            } else {
                const Json body{{"action", cmd.operation}, {"args", cmd.args}};
                const auto reply = post(false, body.dump(), revision);
                require(reply.revision && revision < INT64_MAX && *reply.revision == revision + 1, "INVALID_REVISION");
                const auto response = support::document(reply.body, 4 * protocol::max_body_bytes);
                const auto& data = response.at("data");
                require(response.at("retcode") == 0 && data.at("version") == *reply.revision && data.at("uid") == uid);
                project_state(event, data.at("state"));
                revision = *reply.revision;
            }
            event["ok"] = true;
        } catch (const Rejected& problem) {
            ++errors;
            stale = stale || problem.conflict;
            event["ok"] = false;
            event["error"] = problem.code;
        }
        event["version"] = revision;
        event["syncRequired"] = stale;
        emit(event);
    }
    report["commands"] = commands;
    report["rejected"] = errors;
    report["version"] = revision;
}
} // namespace io::xiaohua::client::detail
