#include "play_commands.hpp"

namespace io::xiaohua::client::detail {
namespace {
using Json = nlohmann::json;
using Num = std::int64_t;

Num number(const Json& input, Num min = 1, Num max = INT32_MAX) {
    require(input.is_number_unsigned() && input >= min && input <= max);
    return input.get<Num>();
}

Num at(const Json& source, const char* key) {
    return number(source.at(key), 0, UINT32_MAX);
}

const Json& point(const Json& input) {
    require(input.is_array() && input.size() == 3);
    for (const auto& n : input)
        require(n.is_number_integer() && n <= 1'000'000 && (n.is_number_unsigned() || n >= -1'000'000));
    return input;
}

Json work(const Json& row) {
    const auto direction = number(row.at("direction"), 0, 270);
    require(direction % 90 == 0 && row.at("liked").is_boolean());
    return {{"entityId", number(row.at("entityId"), 1'500'000'000, 1'599'999'999)},
            {"modelId", number(row.at("modelId"))}, {"siteId", number(row.at("siteId"))},
            {"layerId", number(row.at("layerId"))}, {"sceneId", number(row.at("sceneId"))},
            {"iconId", number(row.at("iconId"), 1, 3)}, {"direction", direction},
            {"liked", row.at("liked")}, {"position", point(row.at("position"))}};
}

Json effect(const Json& row) {
    return {{"effectId", number(row.at("effectId"))}, {"color", number(row.at("color"), 1, 6)},
            {"height", number(row.at("height"), 1, 6)}, {"size", number(row.at("size"), 1, 3)}};
}

Json sculpture(const commands::Command& cmd, const Json& record) {
    const auto& args = cmd.args;
    Json out{{"version", number(record.at("version"))}, {"today", number(record.at("daily").at("count"), 0, 64)}};
    if (record.contains("readyAt")) out["readyAt"] = at(record, "readyAt");
    if (args.contains("version")) require(args.at("version") == out.at("version"));
    if (cmd.name == "sculpture.select") {
        const auto& selected = record.at("selected").at(std::to_string(args.at("type").get<Num>()));
        require(selected.at("modelId") == args.at("modelId") && selected.at("autoReplace") == args.at("autoReplace"));
        out["modelId"] = args.at("modelId");
        out["autoReplace"] = args.at("autoReplace");
        return out;
    }
    const auto& works = record.at("works");
    require(works.is_object() && works.size() <= 32);
    const auto id = cmd.name == "sculpture.build" ? number(record.at("lastEntityId")) : args.at("entityId").get<Num>();
    const auto found = std::find_if(works.begin(), works.end(), [&](const auto& entry) {
        return number(entry.at("entityId")) == id;
    });
    if (cmd.name == "sculpture.remove") {
        require(found == works.end());
        out["removed"] = id;
        return out;
    }
    require(found != works.end());
    out["work"] = work(*found);
    if (cmd.name == "sculpture.like") require(out.at("work").at("liked") == true);
    else {
        for (const auto* key : {"modelId", "layerId", "position", "iconId", "direction"})
            require(out.at("work").at(key) == args.at(key));
        require(out.at("work").at("liked") == false && (!args.contains("replaceId") || args.at("replaceId") != id));
    }
    return out;
}

Json fireworks(const commands::Command& cmd, const Json& data) {
    const auto& args = cmd.args;
    const auto& records = data.at("records");
    require(records.is_object() && records.size() <= 512);
    if (cmd.name == "fireworks.reform") {
        const auto key = std::to_string(args.at("effectId").get<Num>());
        auto requested = args;
        requested.erase("version");
        for (const auto& rec : records) {
            if (rec.at("version") != args.at("version") || !rec.at("slots").contains(key)) continue;
            const auto stored = effect(rec.at("slots").at(key));
            if (stored == requested) return {{"version", args.at("version")}, {"effect", stored}};
        }
        throw Failure{"INVALID_RESPONSE"};
    }
    const auto& show = data.at("show");
    for (const auto* key : {"schemeId", "repeat", "interval"}) require(show.at(key) == args.at(key));
    const auto id = number(show.at("schemeId"));
    const auto& rec = records.at(std::to_string(id));
    const auto& frames = show.at("frames");
    const auto& ids = args.at("effectIds");
    require(rec.at("version") == args.at("version") && frames.is_array() && frames.size() == ids.size());
    auto played = Json::array();
    for (std::size_t i = 0; i < ids.size(); ++i) {
        played.push_back(effect(frames.at(i)));
        require(played.back().at("effectId") == ids.at(i));
    }
    const auto start = at(show, "startedAt"), end = at(show, "endsAt"), ready = at(rec, "readyAt");
    const auto repeat = number(show.at("repeat"), 1, 3), interval = number(show.at("interval"), 1, 5);
    require(start + static_cast<Num>(frames.size()) * repeat * interval == end && end < ready);
    return {{"schemeId", id}, {"frames", std::move(played)}, {"startedAt", start}, {"endsAt", end},
            {"readyAt", ready}, {"repeat", repeat}, {"interval", interval}, {"total", number(rec.at("total"))}};
}
} // namespace

void project_intent(Json& out, const Json& enemy, const Json& fight) {
    if (!enemy.contains("intent")) return;
    const auto& intent = enemy.at("intent");
    const auto turn = number(intent.at("turn"), 1, 200);
    require(number(enemy.at("hp")) > 0 && turn == number(fight.at("turn"), 0, 199) + 1, "INVALID_ENEMY_INTENT");
    const auto phase = number(intent.at("phase"), 1, 2);
    struct Move { const char* kind; const char* answer; };
    static constexpr Move moves[]{{"slam", "guard"}, {"sweep", "flare"}, {"shell", "basic"},
                                  {"siphon", "mend"}, {"strike", nullptr}};
    for (const auto& move : moves) {
        if (intent.at("kind") != move.kind) continue;
        Json next{{"turn", turn}, {"phase", phase}, {"kind", move.kind}};
        if (move.answer) {
            require(intent.contains("answer") && intent.at("answer") == move.answer, "INVALID_ENEMY_INTENT");
            next["answer"] = move.answer;
        } else require(!intent.contains("answer"), "INVALID_ENEMY_INTENT");
        out["intent"] = std::move(next);
        return;
    }
    throw Failure{"INVALID_ENEMY_INTENT"};
}

void project_lights(Json& out, const Json& data) {
    if (data.contains("sculptures")) {
        const auto& rows = data.at("sculptures");
        require(rows.is_array() && rows.size() <= 32);
        std::set<Num> sites, handles;
        auto& visible = out["sculptures"] = Json::array();
        for (const auto& row : rows) {
            const auto entry = work(row);
            require(number(row.at("id")) == entry.at("entityId") && entry.at("sceneId") == out.at("scene") &&
                    entry.at("layerId") == out.at("transit").at("layerId") && at(row, "createdAt") <= out.at("at"));
            require(sites.insert(number(row.at("siteId"))).second && handles.insert(number(row.at("id"))).second);
            visible.push_back(entry);
        }
    }
    if (data.contains("fireworks")) {
        const auto& show = data.at("fireworks");
        require(show.is_object());
        if (show.empty()) return;
        const auto end = at(show, "endsAt");
        require(end > out.at("at"));
        out["fireworks"] = {{"schemeId", number(show.at("schemeId"))}, {"position", point(show.at("position"))},
                            {"slot", number(show.at("slot"), 1, 6)}, {"frame", effect(show.at("frame"))}, {"endsAt", end}};
    }
}

namespace commands {
Command lights(const std::vector<std::string>& words) {
    const auto& name = words.front();
    const auto n = words.size();
    auto id = [&](std::size_t i) { return integer(words.at(i)); };
    if (name == "sculpture.select" && n == 5 && (words[3] == "on" || words[3] == "off"))
        return {name, "sculpture.select", {{"type", id(1)}, {"modelId", id(2)},
                                          {"autoReplace", words[3] == "on"}, {"version", id(4)}}};
    if (name == "sculpture.build" && (n == 9 || n == 10)) {
        auto xyz = [&](std::size_t i) { return integer(words.at(i), -1'000'000, 1'000'000); };
        const auto direction = integer(words[7], 0, 270);
        if (direction % 90) invalid();
        Json args{{"modelId", id(1)}, {"layerId", id(2)}, {"position", {xyz(3), xyz(4), xyz(5)}},
                  {"iconId", integer(words[6], 1, 3)}, {"direction", direction}, {"version", id(8)}};
        if (n == 10) args["replaceId"] = id(9);
        return {name, "sculpture.build", std::move(args)};
    }
    if (name == "sculpture.like" && n == 2) return {name, "sculpture.like", {{"entityId", id(1)}}};
    if (name == "sculpture.remove" && n == 3)
        return {name, "sculpture.remove", {{"entityId", id(1)}, {"sceneId", id(2)}}};
    if (name == "fireworks.reform" && n == 6)
        return {name, "fireworks.reform", {{"effectId", id(1)}, {"color", integer(words[2], 1, 6)},
                 {"height", integer(words[3], 1, 6)}, {"size", integer(words[4], 1, 3)}, {"version", id(5)}}};
    if (name == "fireworks.launch" && n >= 7 && n <= 11) {
        auto ids = Json::array();
        std::set<std::int32_t> unique;
        for (std::size_t i = 5; i < n; ++i) {
            const auto slot = id(i);
            if (!unique.insert(slot).second) invalid();
            ids.push_back(slot);
        }
        return {name, "fireworks.launch", {{"schemeId", id(1)}, {"repeat", integer(words[2], 1, 3)},
                 {"interval", integer(words[3], 1, 5)}, {"version", id(4)}, {"effectIds", std::move(ids)}}};
    }
    invalid();
}

Json lights_result(const Command& cmd, const Json& state) {
    if (cmd.name.starts_with("sculpture.")) return {{"sculpture", sculpture(cmd, state.at("sculpture"))}};
    return {{"fireworks", fireworks(cmd, state.at("fireworks"))}};
}
} // namespace commands
} // namespace io::xiaohua::client::detail
