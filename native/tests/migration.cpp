#include "private_directory.hpp"
#include <io/xiaohua/migration/migration.hpp>
#include <io/xiaohua/domain/economy.hpp>
#include <io/xiaohua/domain/world.hpp>
#include <io/xiaohua/domain/equipment.hpp>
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
        require(io::xiaohua::test::create_private_directory(root) && fs::create_directory(input));
        write(accounts, R"({"_id":"17","username":"not-for-logs","reservedPlayerId":0})");
        write(players, R"({"_id":99,"accountId":"17"})");
        write(avatars, "");
        write(items, "");
    }

    ~Fixture() {
        std::error_code ignored;
        fs::remove_all(root, ignored);
    }

    void rejects(std::string_view code, const Json& rules = Json::object(),
                 std::source_location at = std::source_location::current()) const {
        auto dry = import_records(input, std::nullopt, rules);
        auto run = import_records(input, target, rules);
        require(dry.at("dryRun") && !run.at("dryRun"), at);
        for (const auto& report : {dry, run}) {
            require(!report.at("ok") && !report.at("published"), at);
            require(report.at("error").at("code").get_ref<const std::string&>() == code, at);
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
                                        {"waypoints", 2}, {"unknownFriendshipHistories", 1}}));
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
        require(db.password_reset_required(99) && db.password_reset_required(101));
        bool flagged = false;
        try { db.set_disabled(99, false); }
        catch (const io::xiaohua::storage::PasswordResetRequired&) { flagged = true; }
        require(flagged && db.find_by_uid(99)->disabled);
        const auto player = db.load_player(99).value();
        require(player.version == 1 && player.state.at("schema") == 1 && player.state.at("mail").empty());
        require(player.state.at("world").at("avatars").at("20").at("fetterRewardFloor") == 7);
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
        require(!db.password_reset_required(99) && db.password_reset_required(101));
        require(!db.login("not-for-logs", "test replacement"));
        db.set_disabled(99, false);
    }
    Repository reopened(f.target);
    require(!reopened.login("not-for-logs", "sensitive-marker"));
    require(reopened.login("not-for-logs", "test replacement")->account.uid == 99);
    require(reopened.load_player(99)->state.at("inventory").at("45") == 7);
    require(reopened.find_by_uid(101)->disabled);
}

Json equipment_rules() {
    return {{"equipment", {{"capacity", 3}, {"types", {
        {"501", {{"slot", 1}}}, {"502", {{"slot", 1}}}, {"503", {{"slot", 2}}}}}}}};
}

void imported_mail() {
    using io::xiaohua::domain::economy::apply;
    Fixture f;
    const auto source = f.input / "mail.jsonl";
    const Json rules = Json::object();
    const Json fresh = Json::parse(R"({
        "_id":{"$oid":"0123456789abcdef01234567"},"ownerUid":99,"stateValue":1,
        "mailContent":{"title":"补给","content":"请查收","sender":"站长","hidden":"not-for-logs"},
        "itemList":[{"itemId":201,"itemCount":4,"itemLevel":1},{"itemId":201,"itemCount":2,"itemLevel":1}],
        "sendTime":{"$numberLong":"1700000000"},"expireTime":{"$numberLong":"4102444800"},
        "isRead":false,"isAttachmentGot":false,"importance":1
    })");
    const auto check_bad = [&](std::string_view code) {
        for (bool dry : {true, false}) {
            auto report = import_records(f.input, dry ? std::nullopt : std::optional(f.target), rules, true);
            require(!report.at("ok") && !report.at("published"));
            require(report.at("error").at("code").get<std::string>() == code);
            require(report.at("error").at("collection") == "mail");
            require(report.dump().find("not-for-logs") == std::string::npos && !fs::exists(f.target));
        }
    };
    check_bad("MISSING_OR_UNSAFE_FILE");
    write(source, fresh.dump());
    f.rejects("MAIL_NOT_REQUESTED");
    write(source, fresh.dump() + "\n" + fresh.dump());
    check_bad("DUPLICATE_DOCUMENT");
    auto bad = fresh;
    bad.erase("isAttachmentGot");
    write(source, bad.dump());
    check_bad("INVALID_MAIL_FLAGS");
    bad = fresh;
    bad["ownerUid"] = 77;
    write(source, bad.dump());
    check_bad("UNKNOWN_PLAYER");
    bad = fresh;
    bad["itemList"][0]["itemLevel"] = 2;
    write(source, bad.dump());
    check_bad("UNSUPPORTED_MAIL_ITEM");
    bad = fresh;
    bad["itemList"][0]["itemId"] = 77;
    write(source, bad.dump());
    check_bad("UNSUPPORTED_MAIL_ITEM");
    write(f.items, R"({"_id":1,"ownerId":99,"itemId":77,"count":1,"level":1})");
    check_bad("UNSUPPORTED_MAIL_ITEM");
    bad = fresh;
    bad["itemList"][0]["itemCount"] = INT32_MAX;
    write(source, bad.dump());
    check_bad("STACK_OVERFLOW");
    bad = fresh;
    bad["expireTime"] = {{"$numberLong", "4294967296"}};
    write(source, bad.dump());
    check_bad("INVALID_MAIL_TIME");
    auto claimed = fresh;
    claimed.update(Json{{"_id", "old"}, {"isRead", true}, {"isAttachmentGot", true}, {"importance", 0}});
    auto expired = fresh;
    expired.update(Json{{"_id", "expired"}, {"expireTime", 1700000010}});
    auto gift = fresh;
    gift.update(Json{{"_id", "gift"}, {"stateValue", 3}});
    write(source, expired.dump() + "\n" + fresh.dump() + "\n" + gift.dump() + "\n" + claimed.dump());
    auto dry = import_records(f.input, std::nullopt, rules, true);
    require(dry.at("ok") && dry.at("counts").at("mail") == 2 && dry.at("counts").at("unclaimedMail") == 1);
    require(dry.at("skipped").at("expiredMail") == 1 && dry.at("skipped").at("giftMail") == 1);
    auto result = import_records(f.input, f.target, rules, true);
    require(result.at("published") && result.at("counts") == dry.at("counts"));
    Repository db(f.target);
    auto state = db.load_player(99)->state;
    require(state.at("lastMailId") == 2 && state.at("mail").size() == 2 && state.at("inventory").empty());
    const auto& first = state.at("mail").at(0);
    require(first.at("title") == "补给" && first.at("starred") && !first.at("read") && first.at("id") == 1);
    require(first.at("expiresAt") == INT64_C(4102444800) && state.dump().find("not-for-logs") == std::string::npos);
    require(apply(state, "mail.claim", {{"id", 1}}, rules, 2000000000, false));
    require(state.at("inventory").at("201") == 6);
    for (auto id : {1, 2}) {
        bool refused = false;
        try { apply(state, "mail.claim", {{"id", id}}, rules, 2000000000, false); }
        catch (const io::xiaohua::domain::Error& error) {
            refused = std::string_view(error.what()) == "MAIL_ALREADY_CLAIMED";
        }
        require(refused && state.at("inventory").at("201") == 6);
    }
    require(apply(state, "mail.send", {{"title", "new"}, {"content", ""}}, rules, 2000000001, true));
    require(state.at("mail").back().at("id") == 3);
}

void imported_preferences() {
    Fixture f;
    const Json mark = Json::parse(R"({
        "sceneId":3,"mapLayerId":1,"name":"山顶","questId":48,
        "mapMarkPointType":"MapMarkPointType_SPECIAL","mapMarkFromType":"MapMarkFromType_QUEST",
        "position":{"x":{"$numberDouble":"-5.25"},"y":{"$numberInt":"-1"},"z":4.5,"note":"not-for-logs"}
    })");
    Json row = {{"_id", 99}, {"accountId", "17"}, {"chatEmojiIdList", {7, 1}},
                {"mapMarks", {{"old-key", mark}, {"other", mark}}}};
    row["mapMarks"]["other"]["mapLayerId"] = 2;
    row["mapMarks"]["other"]["mapMarkPointType"] = 3;
    write(f.players, row.dump());
    const auto dry = import_records(f.input);
    require(dry.at("ok") && dry.at("counts").at("mapMarks") == 2 && dry.at("counts").at("emojiIds") == 2);
    const auto result = import_records(f.input, f.target);
    require(result.at("published") && result.at("counts") == dry.at("counts"));
    Repository db(f.target);
    const auto state = db.load_player(99)->state;
    require(state.at("profile").at("emoji").at("emojiIds") == Json::array({7, 1}));
    const auto& marks = state.at("markers");
    require(marks.size() == 2 && marks.at(1).at("layerId") == 2 && marks.at(1).at("type") == 3);
    require(marks.at(0).at("name") == "山顶" && marks.at(0).at("position") == Json::array({-5.25, -1, 4.5}));
    require(marks.at(0).at("source") == 2 && marks.at(0).at("type") == 2 && marks.at(0).at("questId") == 48);
    require(state.dump().find("not-for-logs") == std::string::npos);

    Fixture bad;
    row["mapMarks"] = Json::array({mark, mark});
    row["mapMarks"][1]["position"]["x"] = -5.9;
    write(bad.players, row.dump());
    bad.rejects("INVALID_MAP_MARKS");
    row["mapMarks"] = Json::array({mark});
    auto& first = row["mapMarks"][0];
    first["mapMarkPointType"] = "not-for-logs";
    write(bad.players, row.dump());
    bad.rejects("INVALID_MAP_TYPE");
    first = mark;
    first["position"]["z"] = {{"$numberDouble", "Infinity"}};
    write(bad.players, row.dump());
    bad.rejects("INVALID_MAP_COORDINATE");
    first["position"]["z"] = -1000001;
    write(bad.players, row.dump());
    bad.rejects("INVALID_MAP_MARKS");
    row["mapMarks"] = nullptr;
    row["chatEmojiIdList"] = {8, 8};
    write(bad.players, row.dump());
    bad.rejects("INVALID_EMOJI_LIST");
    row["chatEmojiIdList"] = nullptr;
    write(bad.players, row.dump());
    require(import_records(bad.input).at("ok"));
}

void imported_training() {
    Fixture f;
    write(f.avatars, R"({"_id":"1","ownerId":99,"avatarId":7,"trialAvatarId":0,"fetterLevel":4,)"
                     R"("skillLevelMap":{"701":{"$numberLong":"2"}},"talentIdList":[7102,7101],)"
                     R"("rewardedFetterLevels":[2]})");
    const auto result = import_records(f.input, f.target);
    require(result.at("ok"));
    const auto& counts = result.at("counts");
    require(counts.at("skillLevels") == 1 && counts.at("talents") == 2 && counts.at("friendshipClaims") == 1);
    require(!counts.contains("unknownFriendshipHistories"));
    Repository db(f.target);
    const auto avatar = db.load_player(99)->state.at("world").at("avatars").at("7");
    require(avatar.at("skillLevelMap").at("701") == 2);
    require(avatar.at("talentIdList") == Json::array({7101, 7102}));
    require(avatar.at("rewardedFetterLevels") == Json::array({2}) && !avatar.contains("fetterRewardFloor"));
    Fixture bad;
    write(bad.avatars, R"({"_id":"1","ownerId":99,"avatarId":7,"trialAvatarId":0,"talentIdList":[7,7]})");
    bad.rejects("INVALID_TRAINING_HISTORY");
    write(bad.avatars, R"({"_id":"1","ownerId":99,"avatarId":7,"trialAvatarId":0,"skillLevelMap":{"07":1}})");
    bad.rejects("INVALID_VALUE");
}

void imported_appearance() {
    Fixture f;
    write(f.players, R"({"_id":99,"accountId":"17","nameCardId":8,"profileFrameId":91,)"
                     R"("nameCardList":[9,{"$numberInt":"5"}],"costumeList":[80],"traceEffectList":null,)"
                     R"("showAvatars":true,"showNameCardList":[9]})");
    write(f.avatars, R"({"_id":"1","ownerId":99,"avatarId":7,"trialAvatarId":0,"flyCloak":31,"costume":80,"weaponSkinId":44})" "\n"
                     R"({"_id":"2","ownerId":99,"avatarId":8,"trialAvatarId":1,"traceEffect":61})");
    const auto dry = import_records(f.input);
    require(dry.at("ok") && dry.at("counts").at("cosmeticUnlocks") == 7);
    require(dry.at("counts").at("avatarCosmetics") == 3);
    require(import_records(f.input, f.target).at("published"));
    Repository db(f.target);
    auto state = db.load_player(99)->state;
    const auto& profile = state.at("profile");
    require(profile.at("frameId") == 91 && !profile.contains("showcase"));
    const auto& unlocks = profile.at("unlocks");
    require(unlocks.at("nameCard") == Json::array({5, 8, 9}));
    require(unlocks.at("costume") == Json::array({80}) && !unlocks.contains("traceEffect"));
    require(state.at("world").at("avatars").at("7").at("appearance") ==
            Json({{"flyCloak", 31}, {"costume", 80}, {"weaponSkin", 44}}));
    Fixture bad;
    write(bad.players, R"({"_id":99,"accountId":"17","costumeList":[42,42]})");
    bad.rejects("DUPLICATE_COSMETIC");
    write(bad.players, R"({"_id":99,"accountId":"17","costumeList":false})");
    bad.rejects("INVALID_COSMETIC_LIST");
}

void equipment_round_trip() {
    Fixture f;
    write(f.accounts, read(f.accounts) + "\n" + R"({"_id":"18","username":"100"})");
    write(f.players, read(f.players) + "\n" + R"({"_id":100,"accountId":"18"})");
    write(f.avatars, R"({"_id":1,"ownerId":99,"avatarId":7,"trialAvatarId":0})" "\n"
                     R"({"_id":2,"ownerId":100,"avatarId":7,"trialAvatarId":0})");
    write(f.items, R"({"_id":90,"ownerId":99,"itemId":501,"count":1,"level":{"$numberInt":"255"},"locked":true,"equipCharacter":{"$numberLong":"7"},"exp":34,"affixes":[7],"refinement":4,"slot":99})" "\n"
                   R"({"_id":11,"ownerId":100,"itemId":502,"count":1,"level":3,"locked":false,"equipCharacter":7})" "\n"
                   R"({"_id":12,"ownerId":99,"itemId":45,"count":6,"level":0,"locked":false})" "\n"
                   R"({"_id":13,"ownerId":99,"itemId":504,"count":1,"level":3,"equipCharacter":8})" "\n"
                   R"({"_id":14,"ownerId":99,"itemId":505,"count":1,"level":0,"mainPropId":3})" "\n"
                   R"({"_id":15,"ownerId":99,"itemId":506,"count":1,"level":0,"locked":true})" "\n"
                   R"({"_id":16,"ownerId":99,"itemId":501,"count":1,"level":1})" "\n"
                   R"({"_id":17,"ownerId":99,"itemId":503,"count":1,"level":10,"equipCharacter":7})");
    auto plain = import_records(f.input);
    require(plain.at("ok") && !plain.at("counts").contains("equipmentRows"));
    require(plain.at("skipped").at("equipmentRows") == 7);
    require(import_records(f.input, std::nullopt, {{"equipment", {{"capacity", 1}}}}) == plain);
    const auto empty = import_records(f.input, std::nullopt, {{"equipment", {{"types", Json::object()}}}});
    require(empty.at("ok") && empty.at("counts").at("equipmentRows") == 0);
    require(empty.at("skipped") == plain.at("skipped"));

    const auto rules = equipment_rules();
    const auto dry = import_records(f.input, std::nullopt, rules);
    require(dry.at("ok") && dry.at("dryRun") && !dry.at("published") && !fs::exists(f.target));
    require(dry.at("counts").at("equipmentRows") == 4 && dry.at("skipped").at("equipmentRows") == 3);
    require(dry.at("counts").at("stacks") == 1 && dry.at("counts").at("stackRows") == 1);
    require(dry.at("skipped").at("extraFields") == 1);
    require(dry.at("excludedCategories").back() == "equipmentDetails");
    auto result = import_records(f.input, f.target, rules);
    require(result.at("ok") && !result.at("dryRun") && result.at("published"));
    require(result.dump().find("not-for-logs") == std::string::npos);
    result["dryRun"] = true;
    result["published"] = false;
    require(result == dry);
    Repository db(f.target);
    require(db.find_by_uid(99)->disabled && db.find_by_uid(100)->disabled && !db.active_sessions());
    auto state = db.load_player(99)->state;
    require(state.at("inventory") == Json({{"45", 6}}));
    const auto expected = Json::parse(R"({"lastId":3,"items":{
        "1":{"itemId":501,"slot":1,"level":255,"avatarId":7,"locked":true},
        "2":{"itemId":501,"slot":1,"level":1,"avatarId":0,"locked":false},
        "3":{"itemId":503,"slot":2,"level":10,"avatarId":7,"locked":false}
    }})");
    require(state.at("equipment") == expected);
    auto other = db.load_player(100)->state;
    require(other.at("inventory").empty());
    require(other.at("equipment") == Json::parse(R"({"lastId":1,"items":{
        "1":{"itemId":502,"slot":1,"level":3,"avatarId":7,"locked":false}
    }})"));
    // Exercise the actual domain validator and the next per-player grant.
    using io::xiaohua::domain::equipment::apply;
    require(apply(state, "equipment.unequip", {{"id", 1}}, rules, 10, false));
    require(apply(other, "equipment.grant", {{"itemId", 503}}, rules, 10, true));
    require(other.at("equipment").at("lastId") == 2 && other.at("equipment").at("items").size() == 2);
}

void equipment_rejections() {
    Fixture f;
    const auto rules = equipment_rules();
    write(f.avatars, R"({"_id":1,"ownerId":99,"avatarId":7,"trialAvatarId":0})" "\n"
                     R"({"_id":2,"ownerId":99,"avatarId":8,"trialAvatarId":3})");
    const Json first = {{"_id", 9}, {"ownerId", 99}, {"itemId", 501}, {"count", 1}, {"level", 1}};
    auto invalid = [&](std::string key, Json value, std::string_view code) {
        auto row = first;
        row[key] = value;
        write(f.items, row.dump());
        f.rejects(code, rules);
    };
    invalid("count", 2, "INVALID_EQUIPMENT_COUNT");
    invalid("level", 0, "INVALID_EQUIPMENT_LEVEL");
    invalid("level", 256, "INVALID_EQUIPMENT_LEVEL");
    invalid("locked", 0, "INVALID_EQUIPMENT_LOCK");
    invalid("locked", nullptr, "INVALID_EQUIPMENT_LOCK");
    invalid("locked", "not-for-logs", "INVALID_EQUIPMENT_LOCK");
    invalid("equipCharacter", 8, "UNOWNED_EQUIPMENT_AVATAR");
    invalid("equipCharacter", 1, "UNOWNED_EQUIPMENT_AVATAR");

    const std::string equipped = R"({"_id":1,"ownerId":99,"itemId":501,"count":1,"level":1,"equipCharacter":7})";
    write(f.items, equipped + "\n" + R"({"_id":2,"ownerId":99,"itemId":502,"count":1,"level":2,"equipCharacter":7})");
    f.rejects("DUPLICATE_EQUIPMENT_SLOT", rules);
    const auto conflict = import_records(f.input, std::nullopt, rules);
    require(conflict.at("error").at("line") == 2 && conflict.at("error").at("collection") == "items");
    require(conflict.at("counts").at("equipmentRows") == 1);
    write(f.items, equipped + "\n" + first.dump());
    auto limited = rules;
    limited["equipment"]["capacity"] = 1;
    f.rejects("EQUIPMENT_LIMIT", limited);
    auto bad = rules;
    bad["equipment"]["types"]["501"]["slot"] = "not-for-logs";
    f.rejects("INVALID_EQUIPMENT_RULES", bad);
    f.rejects("INVALID_EQUIPMENT_RULES", {{"equipment", {{"types", Json::array()}}}});

    const std::string gear = R"({"_id":1,"ownerId":99,"itemId":504,"count":1,"level":1})";
    const std::string stack = R"({"_id":2,"ownerId":99,"itemId":504,"count":2,"level":0})";
    write(f.items, gear + "\n" + stack);
    f.rejects("AMBIGUOUS_ITEM_TYPE", rules);
    write(f.items, stack + "\n" + gear);
    f.rejects("AMBIGUOUS_ITEM_TYPE", rules);
    write(f.items, "");
    write(f.players, R"({"_id":99,"accountId":"17","properties":{"10016":0}})");
    auto currency = rules;
    currency["equipment"]["types"]["202"] = {{"slot", 1}};
    f.rejects("AMBIGUOUS_ITEM_TYPE", currency);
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

Json progress_rules() {
    return Json::parse(R"({"world":{
        "quests":{"1":{"target":2,"rewards":{"11":10}},"2":{"target":1,"requires":[1]}},
        "achievements":{"3":{"target":2,"requiresQuests":[1],"rewards":{"11":10}},
                        "4":{"target":6,"requires":[3],"rewards":{"11":1}},
                        "5":{"target":1,"rewards":{"11":10}},"6":{"target":2,"rewards":{"11":10}},
                        "7":{"target":1}},
        "achievementGroups":{"8":{"name":"First","requires":[3],"rewards":{"11":10}},
                             "9":{"name":"Second","requires":[5],"rewards":{"11":10}}}
    }})");
}

void imported_progress() {
    Fixture f;
    const auto rules = progress_rules();
    write(f.input / "progress-map.json", R"({
        "quests":{"101":1,"102":2},
        "achievements":{"201":3,"202":4,"203":5,"204":6,"205":7},
        "achievementGroups":{"301":8,"302":9}
    })");
    write(f.input / "quests.jsonl",
          R"({"_id":"q2","ownerUid":99,"parentQuestId":102,"state":1,"isFinished":true})" "\n"
          R"({"_id":"q1","ownerUid":99,"parentQuestId":{"$numberInt":"101"},"state":"PARENT_QUEST_STATE_FINISHED","isFinished":true,"completionRewardGranted":true,"childQuests":{"private-token":{}}})" "\n"
          R"({"_id":"q3","ownerUid":99,"parentQuestId":1,"state":1,"isFinished":true})");
    write(f.input / "achievements.jsonl", R"({"_id":{"$oid":"111111111111111111111111"},"uid":{"$numberInt":"99"},"achievementList":{"201":{"id":201,"status":"Status_REWARD_TAKEN","totalProgress":5,"curProgress":8,"finishTimestampSec":{"$numberLong":"123"}},"202":{"id":202,"status":"Status_UNFINISHED","totalProgress":6,"curProgress":4,"rewardClaimed":false},"203":{"id":203,"status":1,"totalProgress":1,"curProgress":0,"rewardClaimed":true},"204":{"id":204,"status":1,"totalProgress":2,"curProgress":1},"205":{"id":205,"status":1,"totalProgress":1,"curProgress":0,"rewardClaimed":false},"206":{"id":206,"status":2}},"takenGoalRewardIdList":[301,302,303]})");
    f.rejects("PROGRESS_NOT_REQUESTED");
    const auto dry = import_records(f.input, std::nullopt, rules, false, true);
    require(dry.at("ok") && !fs::exists(f.target));
    const auto published = import_records(f.input, f.target, rules, false, true);
    require(published.at("published") && published.at("counts") == dry.at("counts") &&
            published.at("skipped") == dry.at("skipped"));
    const auto& counts = published.at("counts");
    const auto& skipped = published.at("skipped");
    require(counts.at("quests") == 2 && counts.at("unknownQuestHistories") == 1);
    require(counts.at("achievementDocuments") == 1 && counts.at("achievements") == 1 &&
            counts.at("partialAchievements") == 3 && counts.at("revokedAchievements") == 1 &&
            counts.at("unknownAchievementHistories") == 1 && counts.at("achievementGroupClaims") == 2);
    require(skipped.at("unmappedQuests") == 1 && skipped.at("unmappedAchievements") == 1 &&
            skipped.at("unmappedGroupClaims") == 1 && skipped.at("untouchedAchievements") == 1);
    require(published.dump().find("private-token") == std::string::npos &&
            read(f.target).find("private-token") == std::string::npos);
    Repository db(f.target);
    auto state = db.load_player(99)->state;
    auto& world = state.at("world");
    require(world.at("quests").at("1").at("progress") == 2 &&
            world.at("quests").at("2").at("claimedAt") == 0);
    const auto& achievements = world.at("achievements");
    require(achievements.at("3").at("completedAt") == 123 && achievements.at("3").at("progress") == 2);
    require(achievements.at("4").at("progress") == 4 && !achievements.contains("7"));
    require(!achievements.at("5").contains("completedAt") && achievements.at("5").at("rewardSuppressed"));
    require(!world.at("achievementGroups").at("9").contains("completedAt"));
    require(state.dump().find("pendingRewards") == std::string::npos);
    auto blocked = [&](const char* action, const Json& args) {
        try { io::xiaohua::domain::world::apply(state, action, args, rules, 456, false); }
        catch (const io::xiaohua::domain::Error& error) {
            require(std::string_view(error.what()) == "REWARD_ALREADY_CLAIMED");
            return;
        }
        require(false);
    };
    blocked("quest.claim", {{"questId", 1}});
    blocked("quest.claim", {{"questId", 2}});
    blocked("achievement.claim", {{"achievementId", 3}});
    blocked("achievement.group.claim", {{"groupId", 8}});
    for (int id : {5, 6}) {
        require(io::xiaohua::domain::world::apply(state, "achievement.progress",
            {{"achievementId", id}, {"progress", 2}}, rules, 456, true));
        blocked("achievement.claim", {{"achievementId", id}});
    }
    blocked("achievement.group.claim", {{"groupId", 9}});
    require(state.at("inventory").empty() && state.dump().find("pendingRewards") == std::string::npos);
    require(io::xiaohua::domain::world::apply(state, "achievement.progress",
        {{"achievementId", 4}, {"progress", 6}}, rules, 456, true));
    require(io::xiaohua::domain::world::apply(state, "achievement.claim", {{"achievementId", 4}}, rules, 456, false));
    blocked("achievement.claim", {{"achievementId", 4}});
    require(state.at("inventory").at("11") == 1);
}

void accepted_quest() {
    Fixture f;
    const auto quests = f.input / "quests.jsonl";
    write(f.input / "progress-map.json", R"({"quests":{"100":1,"200":2}})");
    auto rules = progress_rules();
    const auto prereq = Json::parse(R"({"_id":"first","ownerUid":99,"parentQuestId":100,"state":1,"isFinished":true})");
    auto active = Json::parse(R"({"_id":"later","ownerUid":99,"parentQuestId":200,"state":"PARENT_QUEST_STATE_NONE",
        "isFinished":false,"completionRewardGranted":false,"childQuests":{
            "21":{"mainQuestId":200,"subQuestId":21,"state":"QUEST_STATE_UNFINISHED","acceptTime":23,"finishTime":0},
            "22":{"mainQuestId":200,"subQuestId":22,"state":2,"acceptTime":{"$numberInt":"12"}},
            "23":{"mainQuestId":200,"subQuestId":23,"state":3,"acceptTime":11,"finishTime":12}}})");
    const auto dry = [&]() { return import_records(f.input, std::nullopt, rules, false, true); };
    write(quests, active.dump());
    require(dry().at("error").at("code") == "PROGRESS_PREREQUISITE_MISSING");
    auto earlier = active;
    earlier["_id"] = "first";
    earlier["parentQuestId"] = 100;
    write(quests, earlier.dump());
    require(dry().at("error").at("code") == "CHILD_QUEST_ID_MISMATCH");
    for (auto& child : earlier["childQuests"]) child["mainQuestId"] = 100;
    write(quests, earlier.dump() + "\n" + active.dump());
    require(dry().at("error").at("code") == "DUPLICATE_CHILD_QUEST");
    earlier["childQuests"] = {{"11", {{"subQuestId", 11}, {"mainQuestId", 100}, {"state", 2}, {"acceptTime", 3}}}};
    write(quests, earlier.dump() + "\n" + active.dump());
    require(dry().at("error").at("code") == "PROGRESS_PREREQUISITE_MISSING");
    earlier["childQuests"]["11"]["finishTime"] = 4;
    write(quests, earlier.dump());
    require(dry().at("error").at("code") == "INVALID_CHILD_QUEST_TIME");
    earlier["childQuests"]["11"]["finishTime"] = 0;
    earlier["childQuests"]["11"]["acceptTime"] = 0;
    write(quests, earlier.dump());
    require(dry().at("skipped").at("unfinishedQuests") == 1);
    earlier["childQuests"]["11"]["acceptTime"] = 2;
    earlier.erase("completionRewardGranted");
    write(quests, earlier.dump());
    require(dry().at("skipped").at("unfinishedQuests") == 1);
    write(quests, active.dump() + "\n" + prereq.dump());
    rules["objectives"]["2"] = Json::array({Json::object()});
    const auto staged = dry();
    require(staged.at("ok") && staged.at("skipped").at("objectiveQuests") == 1 &&
            staged.at("counts").at("acceptedQuests") == 0);
    rules.erase("objectives");
    const auto imported = import_records(f.input, f.target, rules, false, true);
    require(imported.at("published") && imported.at("counts").at("acceptedQuests") == 1);
    Repository db(f.target);
    auto state = db.load_player(99)->state;
    require(state.at("world").at("quests").at("2") ==
            Json({{"target", 1}, {"progress", 0}, {"startedAt", 12}}));
    require(io::xiaohua::domain::world::apply(state, "quest.progress", {{"questId", 2}, {"progress", 1}},
                                             rules, 500, true));
    require(state.at("world").at("quests").at("2").at("completedAt") == 500);
}

void progress_rejections() {
    Fixture f;
    const auto rules = progress_rules();
    const auto map = f.input / "progress-map.json", quests = f.input / "quests.jsonl";
    const auto achievements = f.input / "achievements.jsonl";
    auto reject = [&](const char* code, const char* source, int line = 0,
                      std::source_location at = std::source_location::current()) {
        for (const auto& destination : {std::optional<fs::path>{}, std::optional<fs::path>{f.target}}) {
            const auto result = import_records(f.input, destination, rules, false, true);
            require(!result.at("ok") && !result.at("published") && !fs::exists(f.target), at);
            require(result.at("error") == Json({{"code", code}, {"collection", source}, {"line", line}}), at);
            require(result.dump().find("private-token") == std::string::npos, at);
        }
    };
    reject("MISSING_OR_UNSAFE_FILE", "progress-map");
    write(map, R"({"quests":{"1":1,"1":2}})");
    reject("INVALID_PROGRESS_MAP", "progress-map");
    write(map, R"({"quests":{"1":1,"2":1}})");
    reject("DUPLICATE_PROGRESS_TARGET", "progress-map");
    write(map, R"({"quests":{"1":9}})");
    reject("UNKNOWN_PROGRESS_TARGET", "progress-map");
    write(map, R"({"quests":{"1":1},"private-token":{}})");
    reject("INVALID_PROGRESS_MAP", "progress-map");
    write(map, R"({"quests":{"1":1,"2":2}})");
    require(import_records(f.input, std::nullopt, Json::object(), false, true).at("error").at("code") ==
            "MISSING_PROGRESS_RULES");
    reject("MISSING_OR_UNSAFE_FILE", "quests");
    write(achievements, "");
    reject("UNMAPPED_PROGRESS_FILE", "progress-map");
    fs::remove(achievements);
    Json q = {{"_id", "private-token"}, {"ownerUid", 99}, {"parentQuestId", 2}, {"state", 1}, {"isFinished", true}};
    write(quests, q.dump());
    reject("PROGRESS_PREREQUISITE_MISSING", "quests", 1);
    q["completionRewardGranted"] = false;
    write(quests, q.dump());
    reject("PENDING_QUEST_REWARD", "quests", 1);
    q["state"] = "PARENT_QUEST_STATE_NONE";
    write(quests, q.dump());
    reject("INVALID_QUEST_STATE", "quests", 1);
    q["isFinished"] = false;
    write(quests, q.dump());
    const auto skipped = import_records(f.input, std::nullopt, rules, false, true);
    require(skipped.at("ok") && skipped.at("skipped").at("unfinishedQuests") == 1);
    auto other = q;
    other["_id"] = "other";
    write(quests, q.dump() + "\n" + other.dump());
    reject("DUPLICATE_QUEST", "quests", 2);
    fs::remove(quests);
    write(map, R"({"achievements":{"8":5}})");
    reject("PROGRESS_GROUP_MAP_MISMATCH", "progress-map");
    write(map, R"({"achievements":{"8":5},"achievementGroups":{"2":9}})");
    Json doc = Json::parse(R"({"_id":"private-token","uid":99,"achievementList":{"8":{"id":8,"status":2,"curProgress":1,"totalProgress":1,"rewardClaimed":false}}})");
    auto& entry = doc.at("achievementList").at("8");
    write(achievements, doc.dump());
    reject("PENDING_ACHIEVEMENT_REWARD", "achievements", 1);
    entry["status"] = 3;
    write(achievements, doc.dump());
    reject("MISSING_GROUP_HISTORY", "achievements", 1);
    doc["takenGoalRewardIdList"] = Json::array();
    write(achievements, doc.dump());
    reject("PENDING_GROUP_REWARD", "achievements", 1);
    doc["takenGoalRewardIdList"] = {2, 2};
    write(achievements, doc.dump());
    reject("DUPLICATE_GROUP_CLAIM", "achievements", 1);
    doc["takenGoalRewardIdList"] = {2};
    entry["id"] = 9;
    write(achievements, doc.dump());
    reject("ACHIEVEMENT_ID_MISMATCH", "achievements", 1);
    entry["id"] = 8;
    entry["totalProgress"] = 2;
    write(achievements, doc.dump());
    reject("INVALID_ACHIEVEMENT_STATE", "achievements", 1);
    entry["status"] = 1;
    write(achievements, doc.dump());
    reject("PROGRESS_TARGET_MISMATCH", "achievements", 1);
    entry["rewardClaimed"] = "false";
    write(achievements, doc.dump());
    reject("INVALID_REWARD_HISTORY", "achievements", 1);
    entry["rewardClaimed"] = false;
    entry["curProgress"] = 0;
    auto duplicate = doc;
    duplicate["_id"] = "other";
    write(achievements, doc.dump() + "\n" + duplicate.dump());
    reject("DUPLICATE_ACHIEVEMENTS", "achievements", 2);
    doc["uid"] = 101;
    write(achievements, doc.dump());
    reject("UNKNOWN_PLAYER", "achievements", 1);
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
        imported_appearance();
        imported_preferences();
        imported_mail();
        imported_training();
        equipment_round_trip();
        equipment_rejections();
        rejection_cases();
        imported_progress();
        accepted_quest();
        progress_rejections();
        publication();
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
