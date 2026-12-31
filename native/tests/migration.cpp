#include <io/xiaohua/migration/migration.hpp>
#include <io/xiaohua/storage/storage.hpp>

#include <fstream>
#include <iostream>
#include <random>
#include <source_location>
#include <stdexcept>
#include <string>

namespace {
namespace fs = std::filesystem;
using io::xiaohua::migration::import_records;
using io::xiaohua::storage::Repository;
using Json = nlohmann::json;

void require(bool value, std::source_location at = std::source_location::current()) {
    if (!value) throw std::runtime_error("Migration test failed at line " + std::to_string(at.line()));
}

void write(const fs::path& path, std::string_view data) {
    std::ofstream stream(path, std::ios::binary);
    stream.exceptions(std::ios::badbit | std::ios::failbit);
    stream << data;
    stream.close();
}

std::string read(const fs::path& path) {
    std::ifstream stream(path, std::ios::binary);
    require(stream.is_open());
    return {std::istreambuf_iterator<char>(stream), {}};
}

struct Fixture {
    fs::path root = fs::temp_directory_path() / ("astaps-migration-" + std::to_string(std::random_device{}()));
    fs::path input = root / "input";
    fs::path target = root / "database.sqlite3";
    fs::path accounts = input / "accounts.jsonl";
    fs::path players = input / "players.jsonl";
    fs::path avatars = input / "avatars.jsonl";
    fs::path items = input / "items.jsonl";

    Fixture() {
        require(fs::create_directory(root) && fs::create_directory(input));
        write(accounts, R"({"_id":"17","username":"not-for-logs","reservedPlayerId":0})");
        write(players, R"({"_id":99,"accountId":"17"})");
        write(avatars, "");
        write(items, "");
    }

    ~Fixture() {
        std::error_code ignored;
        fs::remove_all(root, ignored);
    }

    void rejects(std::string_view code, std::source_location at = std::source_location::current()) const {
        auto dry = import_records(input);
        auto run = import_records(input, target);
        require(dry.at("dryRun") && !run.at("dryRun"), at);
        for (const auto& report : {dry, run}) {
            require(!report.at("ok") && !report.at("published"), at);
            require(report.at("error").at("code") == code, at);
            require(report.dump().find("not-for-logs") == std::string::npos, at);
        }
        require(!fs::exists(target), at);
    }
};

void round_trip() {
    Fixture f;
    write(f.accounts, R"({"_id":"17","username":"not-for-logs","password":"sensitive-marker","token":"sensitive-marker","sessionKey":"sensitive-marker","email":"sensitive-marker","permissions":["sensitive-marker"]})" "\r\n"
                      R"({"_id":{"$oid":"0123456789abcdef01234567"},"username":"reserved","reservedPlayerId":101})"
                      "\n");
    write(f.players, R"({"_id":{"$numberLong":"99"},"accountId":"17","nickname":"旅行者","signature":"你好","headImage":30,"nameCardId":500,"birthday":{"month":2,"day":29},"properties":{"10013":{"$numberInt":"55"},"10015":8,"10016":300,"10020":0,"10025":50,"10042":10,"10027":2,"10014":3},"unlockedScenePoints":{"3":[9,12]},"pendingTransPointRewards":{"3":[]},"teamManager":{"currentTeamIndex":2,"currentCharacterIndex":1,"teams":{"1":{"name":"","avatars":[]},"2":{"name":"探索队","avatars":[30,20]}}},"sessionKey":"sensitive-marker"})");
    write(f.avatars, R"({"_id":"1","ownerId":99,"avatarId":20,"level":66,"trialAvatarId":0,"bornTime":100,"exp":3,"promoteLevel":2,"fetterLevel":7,"fetterExp":13})" "\n"
                     R"({"_id":"2","ownerId":99,"avatarId":30,"trialAvatarId":0})" "\n"
                     R"({"_id":"3","ownerId":99,"avatarId":50,"trialAvatarId":12})" "\n");
    write(f.items, R"({"_id":{"$oid":"111111111111111111111111"},"ownerId":99,"itemId":45,"count":5,"level":0})" "\n"
                   R"({"_id":"2","ownerId":{"$numberInt":"99"},"itemId":45,"count":{"$numberLong":"2"},"level":0})" "\n"
                   R"({"_id":"3","ownerId":99,"itemId":50,"count":1,"level":1,"affixes":[]})" "\n"
                   R"({"_id":"4","ownerId":99,"itemId":55,"count":1,"level":0,"mainPropId":5})");
    const auto dry = import_records(f.input);
    require(dry.at("ok") && dry.at("dryRun") && !dry.at("published"));
    require(!fs::exists(f.target) && std::distance(fs::directory_iterator(f.root), fs::directory_iterator()) == 1);
    const auto result = import_records(f.input, f.target);
    require(result.at("ok") && result.at("published") && !result.at("dryRun"));
    require(result.at("counts") == dry.at("counts") && result.at("skipped") == dry.at("skipped"));
    require(result.at("counts") == Json({{"accounts", 2}, {"players", 1}, {"avatars", 2}, {"stackRows", 2},
                                        {"stacks", 6}, {"balances", 5}, {"teams", 1}, {"defaultTeams", 0},
                                        {"waypoints", 2}}));
    require(result.at("skipped") == Json({{"equipmentRows", 2}, {"trialAvatars", 1}, {"emptyTeams", 1},
                                         {"otherProperties", 1}, {"extraFields", 6}}));
    for (const auto& output : {dry.dump(), result.dump()}) {
        require(output.find("not-for-logs") == std::string::npos);
        require(output.find("sensitive-marker") == std::string::npos);
    }
    require(read(f.target).find("sensitive-marker") == std::string::npos);
    const auto before = read(f.target);
    require(import_records(f.input, f.target).at("error").at("code") == "DESTINATION_EXISTS");
    require(read(f.target) == before);

    {
        Repository db(f.target);
        require(db.healthy() && db.active_sessions() == 0);
        require(db.find_account("not-for-logs")->uid == 99 && db.find_by_uid(99)->disabled);
        require(db.find_by_uid(101)->disabled && !db.load_player(101));
        const auto player = db.load_player(99).value();
        require(player.version == 1 && player.state.at("schema") == 1 && player.state.at("mail").empty());
        const auto& profile = player.state.at("profile");
        require(profile.at("nickname") == "旅行者" && profile.at("signature") == "你好");
        require(profile.at("level") == 55 && profile.at("avatarId") == 30 && profile.at("nameCard") == 500);
        require(profile.at("birthday") == Json({{"month", 2}, {"day", 29}}));
        require(player.state.at("inventory") == Json({{"45", 7}, {"201", 8}, {"202", 300}, {"203", 50},
                                                    {"204", 10}, {"107", 2}}));
        const auto& world = player.state.at("world");
        require(world.at("activeTeamId") == 2 && world.at("activeAvatarId") == 20);
        require(world.at("teams").at("2").at("name") == "探索队");
        require(world.at("teams").at("2").at("avatarIds") == Json::array({30, 20}));
        require(world.at("avatars").size() == 2 && world.at("avatars").at("20").at("level") == 66);
        require(world.at("avatars").at("20").at("obtainedAt") == 100);
        require(world.at("scenes").at("3").at("points").at("9").at("claimedAt") == 0);
        require(!db.login("not-for-logs", "sensitive-marker"));
        db.reset_password(99, "test replacement");
        require(!db.login("not-for-logs", "test replacement"));
        db.set_disabled(99, false);
    }
    Repository reopened(f.target);
    require(!reopened.login("not-for-logs", "sensitive-marker"));
    require(reopened.login("not-for-logs", "test replacement")->account.uid == 99);
    require(reopened.load_player(99)->state.at("inventory").at("45") == 7);
    require(reopened.find_by_uid(101)->disabled);
}

void rejection_cases() {
    Fixture f;
    auto initial_accounts = read(f.accounts);
    auto initial_players = read(f.players);
    write(f.accounts, initial_accounts + "\n" + R"({"_id":"18","username":"not-for-logs"})");
    f.rejects("DUPLICATE_USERNAME");
    write(f.accounts, initial_accounts + "\n" + R"({"_id":"17","username":"other"})");
    f.rejects("DUPLICATE_ACCOUNT");
    write(f.accounts, initial_accounts + "\n" + R"({"_id":"18","username":"other","reservedPlayerId":99})");
    f.rejects("DUPLICATE_UID");
    write(f.accounts, R"({"_id":"17","username":"not-for-logs","reservedPlayerId":98})");
    f.rejects("RESERVED_UID_MISMATCH");
    write(f.accounts, initial_accounts);
    write(f.players, "");
    f.rejects("MISSING_UID");
    write(f.players, initial_players + "\n" + initial_players);
    f.rejects("DUPLICATE_PLAYER");
    write(f.players, R"({"_id":99,"accountId":"no-such-account"})");
    f.rejects("UNKNOWN_ACCOUNT");
    write(f.players, R"({"_id":18446744073709551615,"accountId":"17"})");
    f.rejects("INVALID_VALUE");
    write(f.players, R"({"_id":{"$numberLong":"2147483648"},"accountId":"17"})");
    f.rejects("INVALID_INTEGER");
    write(f.players, R"({"_id":{"$numberInt":"42","not-for-logs":true},"accountId":"17"})");
    f.rejects("INVALID_INTEGER");
    write(f.players, R"({"_id":99,"accountId":"17","birthday":{"month":2,"day":30}})");
    f.rejects("INVALID_BIRTHDAY");
    write(f.players, R"({"_id":99,"accountId":"17","properties":{"10015":-1}})");
    f.rejects("INVALID_VALUE");
    write(f.players, R"({"_id":99,"accountId":"17","pendingTransPointRewards":{"3":[1]}})");
    f.rejects("UNSETTLED_WAYPOINT_REWARD");
    write(f.players, R"({"_id":99,"accountId":"17","forceLockedScenePoints":{"3":[1]}})");
    f.rejects("UNSUPPORTED_WAYPOINT_LOCK");
    write(f.players, R"({"_id":99,"accountId":"17","teamManager":{"teams":{"1":{"avatars":[30]}}}})");
    f.rejects("UNOWNED_TEAM_MEMBER");
    write(f.players, R"({"_id":99,"accountId":"17","teamManager":{"teams":{"1":{},"2":null,"3":{"avatars":null}}}})");
    require(import_records(f.input).at("skipped").at("emptyTeams") == 3);
    write(f.players, initial_players);
    auto first = std::string(R"({"_id":"1","ownerId":99,"itemId":88,"level":0,"count":2147483647})");
    write(f.items, first + "\n" + R"({"_id":"2","ownerId":99,"itemId":88,"level":0,"count":1})");
    f.rejects("STACK_OVERFLOW");
    write(f.items, first + "\n" + first);
    f.rejects("DUPLICATE_DOCUMENT");
    write(f.items, R"({"_id":"1","ownerId":100,"itemId":88,"level":0,"count":1})");
    f.rejects("UNKNOWN_PLAYER");
    write(f.items, R"({"_id":"1","ownerId":99,"itemId":88,"count":1})");
    f.rejects("INVALID_RECORD");
    write(f.items, R"({"_id":"1","ownerId":99,"itemId":88,"count":1,"level":0,"affixes":true})");
    f.rejects("INVALID_ITEM");
    write(f.items, R"({"_id":"1","ownerId":99,"itemId":88,"count":1,"level":0,"tpsAccessoryIds":[]})");
    require(import_records(f.input).at("counts").at("stacks") == 1);
    write(f.items, R"({"_id":"1","ownerId":99,"itemId":202,"level":0,"count":1})");
    write(f.players, R"({"_id":99,"accountId":"17","properties":{"10016":0}})");
    f.rejects("AMBIGUOUS_BALANCE");
    write(f.players, initial_players);
    write(f.items, first + "\n{not-for-logs");
    f.rejects("INVALID_JSON");
    require(import_records(f.input).at("error") == Json({{"collection", "items"}, {"line", 2}, {"code", "INVALID_JSON"}}));
    write(f.items, R"({"_id":"1","_id":"2"})");
    f.rejects("INVALID_JSON");
    write(f.items, std::string((1U << 20) + 1, 'x'));
    f.rejects("LINE_LIMIT");
    write(f.input / "not-for-logs", "");
    f.rejects("UNEXPECTED_FILE");
    fs::remove(f.input / "not-for-logs");
    fs::remove(f.items);
    f.rejects("MISSING_OR_UNSAFE_FILE");
}

void publication() {
    Fixture f;
    write(f.avatars, R"({"_id":"1","ownerId":99,"avatarId":8,"trialAvatarId":0})");
    require(import_records(f.input).at("counts").at("defaultTeams") == 1);
    auto journal = f.target;
    journal += "-wal";
    write(journal, "preserve this");
    const auto result = import_records(f.input, f.target);
    require(!result.at("ok") && !result.at("published"));
    require(!fs::exists(f.target) && read(journal) == "preserve this");
    fs::remove(journal);
    write(f.target, "original file");
    require(!import_records(f.input, f.target).at("ok"));
    require(read(f.target) == "original file");
#ifndef _WIN32
    fs::remove(f.target);
    fs::remove(f.items);
    fs::create_symlink(f.target, f.items);
    f.rejects("MISSING_OR_UNSAFE_FILE");
#endif
}
} // namespace

int main() {
    try {
        round_trip();
        rejection_cases();
        publication();
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
