#include <io/xiaohua/migration/migration.hpp>
#include <io/xiaohua/support/json.hpp>

#include <mongoc/mongoc.h>

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <string>
#include <string_view>

namespace io::xiaohua::migration {
namespace {
namespace fs = std::filesystem;
using Json = nlohmann::json;
constexpr std::size_t line_limit = 1U << 20;
constexpr std::size_t byte_limit = 1U << 30;

struct Failure { const char* code; };
void check(bool valid, const char* code) {
    if (!valid) throw Failure{code};
}

struct Driver {
    Driver() {
        // This is a standalone process. Disable both legacy and structured logging
        // before parsing the URI, including logging enabled via the environment.
        for (auto key : {"MONGODB_LOG_ALL", "MONGODB_LOG_COMMAND", "MONGODB_LOG_CONNECTION",
                         "MONGODB_LOG_SERVER_SELECTION", "MONGODB_LOG_TOPOLOGY",
                         "MONGODB_LOG_PATH", "MONGODB_LOG_MAX_DOCUMENT_LENGTH"})
            check(unsetenv(key) == 0, "DRIVER_FAILED");
        mongoc_init();
        mongoc_log_set_handler(nullptr, nullptr);
        mongoc_log_trace_disable();
    }
    ~Driver() { mongoc_cleanup(); }
};

// No user input is interpolated into query documents.
struct Query {
    bson_t value;
    explicit Query(const Json& query) {
        const auto text = query.dump();
        check(bson_init_from_json(&value, text.c_str(), text.size(), nullptr), "QUERY_FAILED");
    }
    Query(const Query&) = delete;
    Query& operator=(const Query&) = delete;
    ~Query() { bson_destroy(&value); }
};

template<auto Destroy, class T>
auto own(T* ptr) {
    check(ptr, "DRIVER_FAILED");
    return std::unique_ptr<T, decltype(Destroy)>(ptr, Destroy);
}

struct Source {
    std::string uri;
    std::string database;

    explicit Source(const Json& store)
        : uri(store.at("connectionUri").get<std::string>()),
          database(store.at("collection").get<std::string>()) {
        check((uri.starts_with("mongodb://") || uri.starts_with("mongodb+srv://")) &&
              uri.size() <= 16384 && uri.find('\0') == uri.npos &&
              !database.empty() && database.size() <= 63 && database.find('\0') == database.npos &&
              database.find_first_of("/\\. \"$*<>:|?") == database.npos, "INVALID_CONFIG");
    }

    auto connect() const {
        auto parsed = own<mongoc_uri_destroy>(mongoc_uri_new_with_error(uri.c_str(), nullptr));
        auto bound = [&](const char* key, int cap) {
            const auto ms = mongoc_uri_get_option_as_int32(parsed.get(), key, cap);
            check(mongoc_uri_set_option_as_int32(parsed.get(), key, ms > 0 && ms < cap ? ms : cap),
                  "INVALID_CONFIG");
        };
        bound(MONGOC_URI_CONNECTTIMEOUTMS, 10000);
        bound(MONGOC_URI_SERVERSELECTIONTIMEOUTMS, 10000);
        bound(MONGOC_URI_SOCKETTIMEOUTMS, 30000);
        return own<mongoc_client_destroy>(mongoc_client_new_from_uri(parsed.get()));
    }
};

// Build one read-only $project stage. Reject malformed BSON types with a
// nonmatching value instead of passing arbitrary subdocuments through
// or dropping a bad field and letting the importer silently apply a default.
Json choose(const Json& condition, const Json& yes, const Json& no) {
    return {{"$cond", Json::array({condition, yes, no})}};
}

Json scalar(const std::string& path, Json types = {"int", "long"}, const Json& invalid = false) {
    types.push_back("missing");
    return choose({{"$in", Json::array({Json{{"$type", path}}, types})}}, path, invalid);
}

// Preserve known Java enum names or an integer representation. Do not
// project arbitrary plugin text, even from rows omitted by the operator map.
Json enumeration(const std::string& path, const Json& names) {
    return choose({{"$in", Json::array({path, names})}}, path, scalar(path));
}

Json container(const std::string& path, const char* type, const Json& value, bool nullable = false) {
    const Json kind = {{"$type", path}};
    auto fallback = choose({{"$eq", {kind, "missing"}}}, "$$REMOVE", false);
    if (nullable) fallback = choose({{"$eq", {kind, "null"}}}, nullptr, fallback);
    return choose({{"$eq", {kind, type}}}, value, fallback);
}

Json numbers(const std::string& path, bool nullable = false) {
    return container(path, "array", {{"$map", {{"input", path}, {"as", "n"}, {"in", scalar("$$n")}}}},
                     nullable);
}

// Java maps use decimal integer keys. Avoid bringing back arbitrary keys
// or the rest of TeamInfo, even when a custom plugin added nested fields.
Json integer_map(const std::string& path, const Json& value) {
    const Json valid = {{"$regexMatch", {{"input", "$$entry.k"}, {"regex", "^[1-9][0-9]{0,9}$"}}}};
    auto key = choose(valid, "$$entry.k", "0");
    Json entries = {{"$map", {{"input", {{"$objectToArray", path}}}, {"as", "entry"},
                              {"in", {{"k", key}, {"v", choose(valid, value, false)}}}}}};
    return container(path, "object", {{"$arrayToObject", entries}});
}

Json map_marks() {
    // Export only the values. Old map keys, extra Position fields and any
    // plugin-specific annotations must not reach the local export.
    Json position = Json::object();
    for (const auto* axis : {"x", "y", "z"})
        position[axis] = scalar(std::string("$$mark.v.position.") + axis, {"int", "long", "double"});
    Json mark = {{"position", container("$$mark.v.position", "object", position)},
                 {"name", scalar("$$mark.v.name", {"string"})}};
    for (const auto* field : {"sceneId", "mapLayerId", "monsterId", "questId"})
        mark[field] = scalar(std::string("$$mark.v.") + field);
    for (const auto* field : {"mapMarkPointType", "mapMarkFromType"})
        mark[field] = scalar(std::string("$$mark.v.") + field, {"int", "long", "string"});
    const Json values = {{"$map", {{"input", {{"$objectToArray", "$mapMarks"}}}, {"as", "mark"},
                                    {"in", container("$$mark.v", "object", mark)}}}};
    return container("$mapMarks", "object", values, true);
}

Json projection(std::string_view name) {
    const Json references = {"int", "long", "string", "objectId"};
    Json p = {{"_id", scalar("$_id", references)}};
    if (name == "accounts") {
        p["username"] = scalar("$username", {"string"});
        p["reservedPlayerId"] = scalar("$reservedPlayerId");
    } else if (name == "players") {
        p["accountId"] = scalar("$accountId", references);
        p["nickname"] = scalar("$nickname", {"string"});
        p["signature"] = scalar("$signature", {"string"});
        p["headImage"] = scalar("$headImage");
        p["nameCardId"] = scalar("$nameCardId");
        p["profileFrameId"] = scalar("$profileFrameId");
        p["mapMarks"] = map_marks();
        p["chatEmojiIdList"] = numbers("$chatEmojiIdList", true);
        for (const auto* field : {"nameCardList", "flyCloakList", "costumeList", "traceEffectList", "weaponSkinList"})
            p[field] = numbers(std::string("$") + field, true);
        p["birthday"] = container("$birthday", "object", {{"month", scalar("$birthday.month")},
                                                          {"day", scalar("$birthday.day")}});
        Json properties = Json::object();
        for (auto id : {"10013", "10015", "10016", "10025", "10020", "10027", "10042"})
            properties[id] = scalar(std::string("$properties.") + id);
        p["properties"] = container("$properties", "object", properties);
        auto team = container("$$entry.v", "object", {
            {"name", scalar("$$entry.v.name", {"string", "null"})},
            {"avatars", numbers("$$entry.v.avatars", true)}}, true);
        p["teamManager"] = container("$teamManager", "object", {
            {"teams", integer_map("$teamManager.teams", team)},
            {"currentTeamIndex", scalar("$teamManager.currentTeamIndex")},
            {"currentCharacterIndex", scalar("$teamManager.currentCharacterIndex")}});
        for (auto key : {"unlockedScenePoints", "forceLockedScenePoints", "pendingTransPointRewards"})
            p[key] = integer_map(std::string("$") + key, numbers("$$entry.v"));
        // Only emptiness matters. Any snapshot prevents publication.
        const std::string snapshots = "$transPointRewardSnapshots";
        p["transPointRewardSnapshots"] = container(snapshots, "object",
            choose({{"$eq", {snapshots, Json::object()}}}, Json::object(), Json{{"pending", true}}));
    } else if (name == "avatars") {
        p["skillLevelMap"] = integer_map("$skillLevelMap", scalar("$$entry.v"));
        for (auto key : {"talentIdList", "rewardedFetterLevels"})
            p[key] = numbers(std::string("$") + key, true);
        for (auto key : {"ownerId", "avatarId", "trialAvatarId", "bornTime", "level", "exp",
                         "promoteLevel", "fetterLevel", "fetterExp", "flyCloak", "costume",
                         "traceEffect", "weaponSkinId"})
            p[key] = scalar(std::string("$") + key);
    } else if (name == "quests") {
        p["ownerUid"] = scalar("$ownerUid");
        p["parentQuestId"] = scalar("$parentQuestId");
        p["state"] = enumeration("$state", {"PARENT_QUEST_STATE_NONE", "PARENT_QUEST_STATE_FINISHED",
                                             "PARENT_QUEST_STATE_FAILED", "PARENT_QUEST_STATE_CANCELED"});
        Json child;
        for (auto key : {"subQuestId", "mainQuestId", "acceptTime", "finishTime"})
            child[key] = scalar(std::string("$$entry.v.") + key);
        child["state"] = enumeration("$$entry.v.state", {"QUEST_STATE_NONE", "QUEST_STATE_UNSTARTED",
            "QUEST_STATE_UNFINISHED", "QUEST_STATE_FINISHED", "QUEST_STATE_FAILED"});
        const Json active = {{"$in", Json::array({"$state", Json::array({"PARENT_QUEST_STATE_NONE", 0})})}};
        p["childQuests"] = choose(active, integer_map("$childQuests", container("$$entry.v", "object", child)),
                                  "$$REMOVE");
        p["isFinished"] = scalar("$isFinished", {"bool"}, nullptr);
        // Both true and false, plus null in legacy exports, have distinct meanings.
        p["completionRewardGranted"] = scalar("$completionRewardGranted", {"bool", "null"}, -1);
    } else if (name == "achievements") {
        p["uid"] = scalar("$uid");
        p["takenGoalRewardIdList"] = numbers("$takenGoalRewardIdList");
        Json entry = {{"rewardClaimed", scalar("$$entry.v.rewardClaimed", {"bool"}, nullptr)}};
        entry["status"] = enumeration("$$entry.v.status", {"Status_INVALID", "Status_UNFINISHED",
                                                             "Status_FINISHED", "Status_REWARD_TAKEN"});
        for (auto key : {"id", "totalProgress", "curProgress", "finishTimestampSec"})
            entry[key] = scalar(std::string("$$entry.v.") + key);
        p["achievementList"] = integer_map("$achievementList", container("$$entry.v", "object", entry));
    } else if (name == "mail") {
        for (auto key : {"ownerUid", "sendTime", "expireTime", "importance", "stateValue"})
            p[key] = scalar(std::string("$") + key);
        for (auto key : {"isRead", "isAttachmentGot"})
            p[key] = scalar(std::string("$") + key, {"bool"}, nullptr);
        Json text = Json::object();
        for (auto key : {"title", "content", "sender"})
            text[key] = scalar(std::string("$mailContent.") + key, {"string"});
        p["mailContent"] = container("$mailContent", "object", text);
        auto item = container("$$item", "object", {{"itemId", scalar("$$item.itemId")},
            {"itemCount", scalar("$$item.itemCount")}, {"itemLevel", scalar("$$item.itemLevel")}});
        p["itemList"] = container("$itemList", "array",
            {{"$map", {{"input", "$itemList"}, {"as", "item"}, {"in", item}}}});
    } else {
        check(name == "items", "QUERY_FAILED");
        for (auto key : {"ownerId", "itemId", "count", "level", "exp", "totalExp", "promoteLevel",
                         "refinement", "mainPropId", "equipCharacter"})
            p[key] = scalar(std::string("$") + key);
        // False is a valid lock state. Preserve missing fields and flag malformed ones with null.
        p["locked"] = scalar("$locked", {"bool"}, nullptr);
        for (auto key : {"affixes", "appendPropIdList", "purchasedAppendPropIdList",
                         "definiteAppendPropIdList", "tpsAccessoryIds"})
            p[key] = numbers(std::string("$") + key, true);
    }
    return {{"pipeline", Json::array({Json{{"$project", p}}})}};
}

// Reading a nonexistent collection normally returns zero rows. Fail closed on
// a wrong database name, missing permissions, missing collections and views.
void require_collection(mongoc_database_t* db, const char* name) {
    Query options({{"nameOnly", true}, {"authorizedCollections", true},
                   {"filter", {{"name", name}, {"type", "collection"}}}});
    auto cursor = own<mongoc_cursor_destroy>(mongoc_database_find_collections_with_opts(db, &options.value));
    const bson_t* row;
    bool found = mongoc_cursor_next(cursor.get(), &row);
    check(!mongoc_cursor_error(cursor.get(), nullptr), "SOURCE_FAILED");
    check(found, "MISSING_COLLECTION");
}

struct Export {
    const char* phase = "arguments";
    std::size_t rows = 0, bytes = 0, line = 0;
    Json result = {{"ok", false}, {"records", Json::object()}};

    void read(mongoc_client_t* client, const Source& source, const char* name, const fs::path& dir) {
        phase = name;
        line = 0;
        auto db = own<mongoc_database_destroy>(mongoc_client_get_database(client, source.database.c_str()));
        require_collection(db.get(), name);
        auto collection = own<mongoc_collection_destroy>(mongoc_database_get_collection(db.get(), name));
        Query pipeline(projection(name));
        Query options({{"batchSize", 128}, {"maxTimeMS", 300000}, {"allowDiskUse", false}});
        auto cursor = own<mongoc_cursor_destroy>(mongoc_collection_aggregate(
            collection.get(), MONGOC_QUERY_NONE, &pipeline.value, &options.value, nullptr));
        std::ofstream output(dir / (std::string(name) + ".jsonl"), std::ios::binary);
        output.exceptions(std::ios::badbit | std::ios::failbit);
        const bson_t* row;
        while (mongoc_cursor_next(cursor.get(), &row)) {
            ++line;
            check(++rows <= 1'000'000, "INPUT_LIMIT");
            check(std::string_view(name) != "accounts" || line <= 25'000, "ACCOUNT_LIMIT");
            check(row->len <= line_limit, "LINE_LIMIT");
            std::size_t size = 0;
            auto text = own<bson_free>(bson_as_canonical_extended_json(row, &size));
            check(size <= line_limit, "LINE_LIMIT");
            bytes += size + 1;
            check(bytes <= byte_limit, "INPUT_LIMIT");
            output.write(text.get(), size).put('\n');
        }
        check(!mongoc_cursor_error(cursor.get(), nullptr), "READ_FAILED");
        output.close();
        result["records"][name] = line;
    }

    void run(int argc, char** argv);
};

// mkdtemp creates the directory with mode 0700. Publish the complete directory
// in one step. A concurrent creator wins even if it created an empty directory.
struct Staging {
    std::string path;
    explicit Staging(const fs::path& target) {
        check(target.has_filename() && target.filename() != "." && target.filename() != "..",
              "INVALID_OUTPUT");
        check(!fs::exists(fs::symlink_status(target)), "DESTINATION_EXISTS");
        path = (target.parent_path() / ".astaps-export-XXXXXX").string();
        check(mkdtemp(path.data()), "STAGING_FAILED");
    }
    ~Staging() {
        if (!path.empty()) {
            std::error_code ignored;
            fs::remove_all(path, ignored);
        }
    }
    void publish(const fs::path& target) {
        if (renameat2(AT_FDCWD, path.c_str(), AT_FDCWD, target.c_str(), RENAME_NOREPLACE) != 0)
            throw Failure{errno == EEXIST ? "DESTINATION_EXISTS" : "PUBLISH_FAILED"};
        path.clear();
    }
};

void Export::run(int argc, char** argv) {
    fs::path config, target, mapping_path, rules_path;
    bool include_mail = false;
    for (int i = 1; i < argc; ++i) {
        std::string_view arg(argv[i]);
        if (arg.starts_with("--config=") && config.empty()) config = arg.substr(9);
        else if (arg.starts_with("--output=") && target.empty()) target = arg.substr(9);
        else if (arg.starts_with("--progress-map=") && mapping_path.empty()) mapping_path = arg.substr(15);
        else if (arg.starts_with("--rules=") && rules_path.empty()) rules_path = arg.substr(8);
        else if (arg == "--include-mail" && !include_mail) include_mail = true;
        else throw Failure{"INVALID_ARGUMENTS"};
    }
    const bool progress = !mapping_path.empty();
    check(progress == !rules_path.empty() && argc == 3 + int(include_mail) + (progress ? 2 : 0) &&
          !config.empty() && !target.empty(), "INVALID_ARGUMENTS");

    Json mapping, rules = Json::object();
    if (progress) {
        phase = "progress-map";
        check(fs::is_regular_file(fs::symlink_status(mapping_path)) &&
              fs::is_regular_file(fs::symlink_status(rules_path)), "MISSING_OR_UNSAFE_FILE");
        try {
            mapping = support::read_file(mapping_path, line_limit);
            phase = "rules";
            rules = support::read_file(rules_path);
        } catch (const std::exception&) {
            throw Failure{"INVALID_JSON"};
        }
        if (auto error = progress_map_error(mapping, rules)) {
            result["error"] = {{"code", *error}, {"collection", "progress-map"}, {"line", 0}};
            return;
        }
    }

    phase = "config";
    const auto settings = support::read_file(config);
    const auto mode = settings.value("server", Json::object()).value("runMode", "HYBRID");
    check(mode == "HYBRID" || mode == "DISPATCH_ONLY" || mode == "GAME_ONLY", "INVALID_MODE");
    const auto& info = settings.at("databaseInfo");
    Source game(info.at("game"));
    const bool split = mode != "HYBRID";

    phase = "destination";
    umask(0077);
    Staging staging(target);
    if (progress) {
        const auto serialized = mapping.dump();
        bytes += serialized.size();
        std::ofstream output(fs::path(staging.path) / "progress-map.json", std::ios::binary);
        output.exceptions(std::ios::badbit | std::ios::failbit);
        output << serialized;
        output.close();
    }
    {
        phase = "source";
        Driver driver;
        auto game_client = game.connect();
        if (split) {
            phase = "config";
            Source accounts(info.at("server"));
            phase = "source";
            auto account_client = accounts.connect();
            read(account_client.get(), accounts, "accounts", staging.path);
        } else {
            read(game_client.get(), game, "accounts", staging.path);
        }
        for (auto name : {"players", "avatars", "items"})
            read(game_client.get(), game, name, staging.path);
        if (include_mail) read(game_client.get(), game, "mail", staging.path);
        for (auto name : {"quests", "achievements"})
            if (mapping.contains(name)) read(game_client.get(), game, name, staging.path);
    }

    phase = "validation";
    line = 0;
    auto& validation = result["validation"] = import_records(staging.path, std::nullopt, rules, include_mail, progress);
    if (!validation.at("ok").get<bool>()) {
        result["error"] = validation.at("error");
        return;
    }
    phase = "destination";
    staging.publish(target);
    result["ok"] = true;
}
} // namespace

int mongo_export(int argc, char** argv) {
    if (argc == 2 && std::string_view(argv[1]) == "--help") {
        std::cout << "Usage: astaps-mongo-export --config=OLD.json --output=NEW_DIR [--include-mail]\n"
                     "       [--progress-map=IDS.json --rules=RULES.json]\n";
        return 0;
    }
    Export job;
    const char* code = nullptr;
    try {
        job.run(argc, argv);
    } catch (const Failure& failure) {
        code = failure.code;
    } catch (const std::exception&) {
        code = std::string_view(job.phase) == "config" ? "INVALID_CONFIG" : "EXPORT_FAILED";
    }
    if (code) job.result["error"] = {{"code", code}, {"collection", job.phase}, {"line", job.line}};
    std::cout << job.result.dump() << '\n';
    return job.result.at("ok").get<bool>() ? 0 : 1;
}
} // namespace io::xiaohua::migration

int main(int argc, char** argv) {
    return io::xiaohua::migration::mongo_export(argc, argv);
}
