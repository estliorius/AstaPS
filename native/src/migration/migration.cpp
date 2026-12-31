#include "fields.hpp"
#include "mail.hpp"
#include "progress.hpp"
#include <io/xiaohua/domain/economy.hpp>
#include <io/xiaohua/migration/migration.hpp>
#include <io/xiaohua/domain/equipment.hpp>
#include <io/xiaohua/domain/profile.hpp>
#include <io/xiaohua/domain/training.hpp>
#include <io/xiaohua/domain/values.hpp>
#include <io/xiaohua/storage/storage.hpp>
#include <io/xiaohua/support/json.hpp>

#include <algorithm>
#include <array>
#include <charconv>
#include <chrono>
#include <cstdint>
#include <fstream>
#include <initializer_list>
#include <map>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace io::xiaohua::migration {
namespace {
namespace fs = std::filesystem;
using Json = nlohmann::json;
using Id = std::int32_t;

constexpr std::size_t line_limit = 1U << 20;
constexpr std::size_t byte_limit = 1U << 30;
constexpr std::size_t state_limit = 128U << 20;
constexpr std::size_t record_limit = 1'000'000;
constexpr std::size_t account_limit = 25'000;
constexpr std::array collections{"accounts", "players", "avatars", "items"};

using detail::check;
using detail::Failure;
using detail::field;
using detail::integer;

struct Report {
    bool include_mail = false, include_progress = false;
    detail::ProgressCounts progress;
    std::size_t messages = 0, unclaimed = 0, expired = 0, gifts = 0;
    const char* collection = "input";
    std::size_t line = 0, bytes = 0, rows = 0;
    std::size_t accounts = 0, players = 0, avatars = 0, items = 0, stacks = 0;
    std::size_t teams = 0, default_teams = 0, waypoints = 0, balances = 0;
    std::size_t skipped_equipment = 0, trial = 0, empty_teams = 0, extra_fields = 0, other_properties = 0;
    std::optional<std::size_t> imported_equipment;
    std::size_t unlocks = 0, selections = 0, markers = 0, emojis = 0;
    std::size_t skills = 0, talents = 0, claims = 0, assumed_claims = 0;

    void fields(const Json& row, std::initializer_list<std::string_view> allowed) {
        for (const auto& [name, value] : row.items()) {
            if (std::find(allowed.begin(), allowed.end(), name) == allowed.end()) ++extra_fields;
        }
    }

    Json result(bool dry_run, const char* error = nullptr) const {
        Json out = {{"ok", !error}, {"dryRun", dry_run}, {"published", !dry_run && !error},
                    {"counts", {{"accounts", accounts}, {"players", players}, {"avatars", avatars},
                                {"stackRows", items}, {"stacks", stacks}, {"balances", balances},
                                {"teams", teams}, {"defaultTeams", default_teams}, {"waypoints", waypoints}}},
                    {"skipped", {{"equipmentRows", skipped_equipment}, {"trialAvatars", trial},
                                 {"emptyTeams", empty_teams}, {"otherProperties", other_properties},
                                 {"extraFields", extra_fields}}},
                    {"excludedCategories", {"credentials", "sessions", "permissions", "bans",
                                            "social", "quests", "achievements", "combat", "otherRewardHistory",
                                            "shopLimits", "otherCollections"}},
                    {"accountsRequireResetAndEnable", true}};
        if (include_mail) {
            out["counts"]["mail"] = messages;
            out["counts"]["unclaimedMail"] = unclaimed;
            out["skipped"]["expiredMail"] = expired;
            out["skipped"]["giftMail"] = gifts;
            out["excludedCategories"].push_back("giftMail");
        } else {
            out["excludedCategories"].push_back("mail");
        }
        if (include_progress) progress.append(out);
        if (markers) out["counts"]["mapMarks"] = markers;
        if (emojis) out["counts"]["emojiIds"] = emojis;
        if (unlocks) out["counts"]["cosmeticUnlocks"] = unlocks;
        if (selections) out["counts"]["avatarCosmetics"] = selections;
        if (skills) out["counts"]["skillLevels"] = skills;
        if (talents) out["counts"]["talents"] = talents;
        if (claims) out["counts"]["friendshipClaims"] = claims;
        if (assumed_claims) out["counts"]["unknownFriendshipHistories"] = assumed_claims;
        if (imported_equipment) {
            out["counts"]["equipmentRows"] = *imported_equipment;
            out["excludedCategories"].push_back("equipmentDetails");
        }
        if (error) out["error"] = {{"code", error}, {"collection", collection}, {"line", line}};
        return out;
    }
};

template<class Visit>
void read_rows(const fs::path& directory, const char* name, Report& report, Visit visit) {
    report.collection = name;
    report.line = 0;
    const auto path = directory / (std::string(name) + ".jsonl");
    check(fs::is_regular_file(fs::symlink_status(path)), "MISSING_OR_UNSAFE_FILE");
    check(fs::file_size(path) <= byte_limit - report.bytes, "INPUT_LIMIT");
    std::ifstream input(path, std::ios::binary);
    check(input.is_open(), "READ_FAILED");
    std::vector<char> buffer(line_limit + 2);
    for (;;) {
        input.getline(buffer.data(), static_cast<std::streamsize>(buffer.size()));
        check(!input.bad(), "READ_FAILED");
        auto size = static_cast<std::size_t>(input.gcount());
        if (input.eof() && !size) break;
        ++report.line;
        check(!input.fail(), "LINE_LIMIT");
        report.bytes += size;
        check(report.bytes <= byte_limit && ++report.rows <= record_limit, "INPUT_LIMIT");
        if (!input.eof()) --size; // getline counts the LF but doesn't put it in the buffer.
        check(size <= line_limit, "LINE_LIMIT");
        Json row;
        try {
            row = support::document(std::string_view(buffer.data(), size), line_limit);
        } catch (const std::exception&) {
            throw Failure{"INVALID_JSON"};
        }
        visit(row);
        if (input.eof()) break;
    }
}

std::string reference(const Json& id) {
    if (id.is_string()) return domain::text(id, 64);
    if (id.is_object() && id.size() == 1 && id.contains("$oid")) {
        auto hex = domain::text(id.at("$oid"), 24);
        check(hex.size() == 24 && hex.find_first_not_of("0123456789abcdef") == std::string::npos,
              "INVALID_OBJECT_ID");
        return hex;
    }
    return std::to_string(integer(id, 1));
}

const Json& object(const Json& row, std::string_view key) {
    static const auto empty = Json::object();
    if (!row.contains(key)) return empty;
    check(row.at(key).is_object(), "EXPECTED_OBJECT");
    return row.at(key);
}

constexpr std::array<const char*, 4> appearance_types{"flyCloak", "costume", "traceEffect", "weaponSkin"};

struct Avatar {
    Id born, level, exp, promotion, friendship, friendship_exp;
    std::array<Id, appearance_types.size()> appearance;
    Json training = Json::object();
};

struct Equipment {
    Id item, slot, level, avatar;
    bool locked;
};

struct Player {
    std::size_t line = 0;
    std::string projected;
    std::map<Id, Avatar> avatars;
    std::map<Id, Id> items;
    std::set<Id> virtual_items;
    std::vector<Equipment> equipment;
    std::vector<std::string> mail;
    std::set<std::pair<Id, Id>> occupied;
};

struct Account {
    std::string username;
    std::size_t line;
    Id uid;
    Player player;
};

// Matches PlayerProperty and Inventory.getVirtualItemCount in the Java server.
constexpr std::pair<const char*, Id> currencies[] = {
    {"10015", 201}, {"10016", 202}, {"10025", 203}, {"10020", 106}, {"10027", 107}, {"10042", 204}
};

Json profile(const Json& row, Player& player, Id uid, Report& report) {
    const auto& props = object(row, "properties");
    Json result = {{"nickname", row.contains("nickname") ? domain::text(row.at("nickname"), 16)
                                                         : "Player" + std::to_string(uid)},
                   {"signature", row.contains("signature") ? domain::text(row.at("signature"), 140, true) : ""},
                   {"avatarId", field(row, "headImage")}, {"nameCard", field(row, "nameCardId")},
                   {"level", props.contains("10013") ? integer(props.at("10013"), 1, 255) : 1}};
    if (const auto frame = field(row, "profileFrameId")) {
        result["frameId"] = frame;
        result["unlocks"]["frame"] = Json::array({frame});
    }
    // Only the account's numeric entitlements are carried over. Never turn
    // a former public showcase setting into a disclosure on the new server.
    for (const auto* kind : {"nameCard", "flyCloak", "costume", "traceEffect", "weaponSkin"}) {
        const auto key = std::string(kind) + "List";
        if (!row.contains(key) || row.at(key).is_null()) continue;
        const auto& list = row.at(key);
        check(list.is_array() && list.size() <= domain::profile::max_unlocks, "INVALID_COSMETIC_LIST");
        std::set<Id> unique;
        for (const auto& item : list)
            check(unique.insert(integer(item, 1)).second, "DUPLICATE_COSMETIC");
        if (key == "nameCardList" && result.at("nameCard") != 0) unique.insert(field(row, "nameCardId"));
        check(unique.size() <= domain::profile::max_unlocks, "INVALID_COSMETIC_LIST");
        if (!unique.empty()) result["unlocks"][kind] = unique;
    }
    if (row.contains("birthday")) {
        const auto& birthday = object(row, "birthday");
        const auto month = integer(birthday.at("month"), 0, 12);
        const auto day = integer(birthday.at("day"), 0, 31);
        if (month || day) {
            check(std::chrono::month_day(std::chrono::month(month), std::chrono::day(day)).ok(),
                  "INVALID_BIRTHDAY");
            result["birthday"] = {{"month", month}, {"day", day}};
        }
    }
    for (const auto& [key, item] : currencies) {
        if (!props.contains(key)) continue;
        player.virtual_items.insert(item);
        if (auto balance = integer(props.at(key))) {
            player.items.emplace(item, balance);
            ++report.balances;
        }
    }
    report.other_properties += props.size() - props.count("10013") - player.virtual_items.size();
    return result;
}

void waypoints(const Json& row, Json& world, Report& report) {
    // A legacy reward can have an ambiguous journal outcome. Replaying or dropping it is unsafe.
    for (const auto& [scene, pending] : object(row, "pendingTransPointRewards").items())
        check(pending.is_array() && pending.empty(), "UNSETTLED_WAYPOINT_REWARD");
    check(object(row, "transPointRewardSnapshots").empty(), "UNSETTLED_WAYPOINT_REWARD");
    for (const auto& [scene, locked] : object(row, "forceLockedScenePoints").items())
        check(locked.is_array() && locked.empty(), "UNSUPPORTED_WAYPOINT_LOCK");

    std::size_t total = 0, scenes = 0;
    for (const auto& [scene, points] : object(row, "unlockedScenePoints").items()) {
        domain::identifier(scene);
        check(points.is_array() && points.size() <= 4096, "INVALID_WAYPOINTS");
        if (points.empty()) continue;
        total += points.size();
        check(++scenes <= 128 && total <= 16384, "WAYPOINT_LIMIT");
        auto& entries = world["scenes"][scene]["points"];
        for (const auto& value : points) {
            auto key = std::to_string(integer(value, 1));
            check(!entries.contains(key), "DUPLICATE_WAYPOINT");
            entries[key] = {{"unlockedAt", 0}, {"claimedAt", 0}};
            ++report.waypoints;
        }
    }
}

void teams(const Json& row, Json& world, Report& report) {
    const auto& manager = object(row, "teamManager");
    const auto selected = field(manager, "currentTeamIndex");
    const auto index = field(manager, "currentCharacterIndex");
    Id lowest = INT32_MAX;
    auto& mapped = world["teams"] = Json::object();
    for (const auto& [key, team] : object(manager, "teams").items()) {
        const auto id = domain::identifier(key);
        // TeamManager.restoreTeams and TeamInfo.restoreMissingFields restore
        // empty slots when Morphia omitted an empty collection or wrote null.
        check(team.is_null() || team.is_object(), "INVALID_TEAM");
        if (!team.contains("avatars") || team.at("avatars").is_null()) {
            ++report.empty_teams;
            continue;
        }
        const auto& members = team.at("avatars");
        check(members.is_array(), "INVALID_TEAM");
        if (members.empty()) {
            ++report.empty_teams;
            continue;
        }
        check(id <= 20 && members.size() <= 4, "TEAM_LIMIT");
        lowest = std::min(lowest, id);
        std::set<Id> seen;
        auto& entry = mapped[key];
        for (const auto& member : members) {
            auto avatar = integer(member, 1);
            check(seen.insert(avatar).second, "DUPLICATE_TEAM_MEMBER");
            entry["avatarIds"].push_back(avatar);
        }
        if (team.contains("name") && !team.at("name").is_null() && team.at("name") != "")
            entry["name"] = domain::text(team.at("name"), 16);
        ++report.teams;
    }
    if (mapped.empty()) return;
    const auto active = selected ? selected : lowest;
    check(mapped.contains(std::to_string(active)), "MISSING_ACTIVE_TEAM");
    const auto& members = mapped.at(std::to_string(active)).at("avatarIds");
    check(static_cast<std::size_t>(index) < members.size(), "INVALID_ACTIVE_MEMBER");
    world["activeTeamId"] = active;
    world["activeAvatarId"] = members.at(index);
}

void avatar(const Json& row, Player& player, Report& report) {
    report.fields(row, {"_id", "ownerId", "avatarId", "trialAvatarId", "bornTime", "level", "exp",
                        "promoteLevel", "fetterLevel", "fetterExp", "flyCloak", "costume",
                        "traceEffect", "weaponSkinId", "skillLevelMap", "talentIdList",
                        "rewardedFetterLevels"});
    const auto id = integer(row.at("avatarId"), 1);
    if (integer(row.at("trialAvatarId"))) {
        ++report.trial;
        return;
    }
    check(player.avatars.size() < 1024, "ROSTER_LIMIT");
    Avatar data{field(row, "bornTime"), field(row, "level", 1), field(row, "exp"), field(row, "promoteLevel"),
                field(row, "fetterLevel", 1), field(row, "fetterExp"),
                {field(row, "flyCloak"), field(row, "costume"), field(row, "traceEffect"), field(row, "weaponSkinId")}};
    check(data.level && data.friendship, "INVALID_AVATAR_LEVEL");
    const auto& skills = object(row, "skillLevelMap");
    check(skills.size() <= domain::training::max_skills, "SKILL_LIMIT");
    for (const auto& [key, level] : skills.items()) {
        domain::identifier(key);
        data.training["skillLevelMap"][key] = integer(level, 1, 255);
    }
    report.skills += skills.size();
    auto history = [&](const char* key, std::size_t limit, Id upper) -> std::size_t {
        if (!row.contains(key) || row.at(key).is_null()) return 0;
        const auto& source = row.at(key);
        check(source.is_array() && source.size() <= limit, "INVALID_TRAINING_HISTORY");
        std::set<Id> unique;
        for (const auto& entry : source)
            check(unique.insert(integer(entry, 1, upper)).second, "INVALID_TRAINING_HISTORY");
        if (!unique.empty()) data.training[key] = unique;
        return unique.size();
    };
    report.talents += history("talentIdList", domain::training::max_talents, INT32_MAX);
    report.claims += history("rewardedFetterLevels", 255, std::min<Id>(255, data.friendship));
    if (data.friendship > 1 && (!row.contains("rewardedFetterLevels") || row.at("rewardedFetterLevels").is_null())) {
        // Older exports omit claim history. Do not issue old rewards a second time.
        data.training["fetterRewardFloor"] = data.friendship;
        ++report.assumed_claims;
    }
    check(player.avatars.emplace(id, std::move(data)).second, "DUPLICATE_AVATAR");
    ++report.avatars;
}

// One legacy itemId denotes one kind of item across all owners, even when the
// operator hasn't mapped its slot. Reject mixed stack/gear evidence in either order.
struct ItemTypes {
    bool track_mail = false;
    std::size_t capacity = 0;
    std::map<Id, Id> slots;
    std::map<Id, bool> observed;

    void observe(Id id, bool equipment) {
        if (!capacity && !track_mail) return;
        check(observed.emplace(id, equipment).first->second == equipment, "AMBIGUOUS_ITEM_TYPE");
    }
};

ItemTypes item_types(const Json& rules, Report& report) {
    report.collection = "rules";
    ItemTypes types;
    types.track_mail = report.include_mail;
    if (types.track_mail) {
        for (const auto& currency : currencies) types.observe(currency.second, false);
    }
    try {
        domain::equipment::validate(rules);
        if (rules.contains("equipment") && rules.at("equipment").contains("types")) {
            const auto catalog = domain::equipment::catalog(rules);
            types.capacity = catalog.at("capacity").get<std::size_t>();
            for (const auto& [key, type] : catalog.at("types").items()) {
                const auto id = domain::identifier(key);
                types.slots.emplace(id, domain::positive(type.at("slot")));
                types.observe(id, true);
            }
            report.imported_equipment = 0;
        }
    } catch (const domain::Error&) {
        throw Failure{"INVALID_EQUIPMENT_RULES"};
    }
    report.collection = "input";
    return types;
}

void item(const Json& row, Player& player, Report& report, ItemTypes& types) {
    report.fields(row, {"_id", "ownerId", "itemId", "count", "level", "exp", "totalExp", "promoteLevel",
                        "refinement", "mainPropId", "equipCharacter", "locked", "affixes", "appendPropIdList",
                        "purchasedAppendPropIdList", "definiteAppendPropIdList", "tpsAccessoryIds"});
    const auto id = integer(row.at("itemId"), 1);
    const auto count = integer(row.at("count"), 1);
    // Java GameItem initializes all weapons, TPS weapons and relics at level 1.
    // Require the discriminator so an incomplete projection cannot convert gear into currency.
    const auto level = integer(row.at("level"));
    const auto avatar_id = field(row, "equipCharacter");
    check(!row.contains("locked") || row.at("locked").is_boolean(), "INVALID_EQUIPMENT_LOCK");
    const bool locked = row.value("locked", false);
    bool equipment = level || avatar_id || locked;
    for (auto key : {"exp", "totalExp", "promoteLevel", "refinement", "mainPropId"})
        equipment |= field(row, key) != 0;
    for (auto key : {"affixes", "appendPropIdList", "purchasedAppendPropIdList",
                     "definiteAppendPropIdList", "tpsAccessoryIds"}) {
        if (!row.contains(key) || row.at(key).is_null()) continue;
        check(row.at(key).is_array(), "INVALID_ITEM");
        equipment |= !row.at(key).empty();
    }
    if (const auto type = types.slots.find(id); type != types.slots.end()) {
        check(count == 1, "INVALID_EQUIPMENT_COUNT");
        check(level >= 1 && level <= 255, "INVALID_EQUIPMENT_LEVEL");
        check(player.equipment.size() < types.capacity, "EQUIPMENT_LIMIT");
        // Avatar.equipItem stores getAvatarId(), not the avatar's MongoDB _id.
        if (avatar_id) {
            check(player.avatars.contains(avatar_id), "UNOWNED_EQUIPMENT_AVATAR");
            check(player.occupied.emplace(avatar_id, type->second).second, "DUPLICATE_EQUIPMENT_SLOT");
        }
        player.equipment.push_back({id, type->second, level, avatar_id, locked});
        ++*report.imported_equipment;
        return;
    }
    types.observe(id, equipment);
    if (equipment) {
        ++report.skipped_equipment;
        return;
    }
    check(!player.virtual_items.contains(id), "AMBIGUOUS_BALANCE");
    auto& balance = player.items[id];
    check(count <= INT32_MAX - balance, "STACK_OVERFLOW");
    balance += count;
    check(player.items.size() <= 4096, "INVENTORY_LIMIT");
    ++report.items;
}

// Keep only a bounded, allowlisted projection between passes. Item/roster maps
// accept arbitrary mongoexport row ordering and do not retain raw BSON documents.
void project(Player& player, const Json& state, std::size_t& bytes) {
    bytes -= player.projected.size();
    player.projected = state.dump();
    bytes += player.projected.size();
    check(bytes <= state_limit && player.projected.size() <= (16U << 20), "STATE_LIMIT");
}

void complete(Player& player, Report& report, std::size_t& bytes) {
    auto state = Json::parse(player.projected);
    auto& world = state.at("world");
    auto& teams = world.at("teams");
    for (const auto& team : teams) {
        for (const auto& id : team.at("avatarIds"))
            check(player.avatars.contains(domain::positive(id)), "UNOWNED_TEAM_MEMBER");
    }
    if (!player.avatars.empty() && teams.empty()) {
        auto first = player.avatars.begin()->first;
        teams["1"] = {{"avatarIds", Json::array({first})}};
        world["activeTeamId"] = 1;
        world["activeAvatarId"] = first;
        ++report.default_teams;
    }
    std::array<std::set<Id>, appearance_types.size()> selected;
    for (const auto& [id, data] : player.avatars) {
        auto& avatar = world["avatars"][std::to_string(id)] = {
            {"obtainedAt", data.born}, {"level", data.level}, {"exp", data.exp},
            {"promoteLevel", data.promotion}, {"fetterLevel", data.friendship}, {"fetterExp", data.friendship_exp}};
        avatar.update(data.training);
        for (std::size_t i = 0; i < selected.size(); ++i) {
            if (data.appearance[i] == 0) continue;
            avatar["appearance"][appearance_types[i]] = data.appearance[i];
            selected[i].insert(data.appearance[i]);
            ++report.selections;
        }
    }
    auto& profile_data = state.at("profile");
    for (std::size_t i = 0; i < selected.size(); ++i) {
        if (selected[i].empty()) continue;
        auto& list = profile_data["unlocks"][appearance_types[i]];
        for (const auto& id : list) selected[i].insert(domain::positive(id));
        check(selected[i].size() <= domain::profile::max_unlocks, "INVALID_COSMETIC_LIST");
        list = selected[i];
    }
    if (profile_data.contains("unlocks")) {
        for (const auto& list : profile_data.at("unlocks")) report.unlocks += list.size();
    }
    for (const auto& [id, count] : player.items) state["inventory"][std::to_string(id)] = count;
    report.stacks += player.items.size();
    if (!player.equipment.empty()) {
        auto& equipment = state["equipment"];
        equipment["lastId"] = player.equipment.size();
        auto& items = equipment["items"];
        std::size_t instance = 0;
        for (const auto& gear : player.equipment) {
            items[std::to_string(++instance)] = {
                {"itemId", gear.item}, {"slot", gear.slot}, {"level", gear.level},
                {"avatarId", gear.avatar}, {"locked", gear.locked}};
        }
    }
    for (const auto& message : player.mail) {
        state["mail"].push_back(Json::parse(message));
        bytes -= message.size();
    }
    if (!player.mail.empty()) state["lastMailId"] = player.mail.size();
    player.mail.clear();
    project(player, state, bytes);
    player.avatars.clear();
    player.items.clear();
    player.virtual_items.clear();
    player.equipment.clear();
    player.occupied.clear();
}

using Accounts = std::map<std::string, Account>;

void read_mail(const fs::path& directory, Report& report, const std::map<Id, Player*>& players,
               const ItemTypes& types, const Json& rules, std::size_t& bytes) {
    using Status = detail::Delivery::Status;
    std::set<std::string> ids;
    const auto now = std::chrono::duration_cast<std::chrono::seconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();
    read_rows(directory, "mail", report, [&](const Json& row) {
        report.fields(row, {"_id", "ownerUid", "mailContent", "itemList", "sendTime", "expireTime",
                            "importance", "isRead", "isAttachmentGot", "stateValue"});
        check(ids.insert(reference(row.at("_id"))).second, "DUPLICATE_DOCUMENT");
        auto owner = players.find(integer(row.at("ownerUid"), 1));
        check(owner != players.end(), "UNKNOWN_PLAYER");
        auto delivery = detail::delivery(row, types.observed, rules, now);
        if (delivery.status == Status::expired) { ++report.expired; return; }
        if (delivery.status == Status::gift) { ++report.gifts; return; }
        auto& mailbox = owner->second->mail;
        check(mailbox.size() < domain::economy::max_mail, "MAIL_LIMIT");
        auto& data = delivery.message;
        data["id"] = mailbox.size() + 1;
        mailbox.push_back(data.dump());
        bytes += mailbox.back().size();
        check(bytes <= state_limit, "STATE_LIMIT");
        if (!data.at("claimed").get<bool>() && !data.at("items").empty()) ++report.unclaimed;
        ++report.messages;
    });
}

void read_progress(const fs::path& directory, Report& report, const std::map<Id, Player*>& players,
                   const Json& rules, std::size_t& bytes) {
    report.collection = "progress-map";
    report.line = 0;
    const auto path = directory / "progress-map.json";
    check(fs::is_regular_file(fs::symlink_status(path)), "MISSING_OR_UNSAFE_FILE");
    Json document;
    try {
        std::ifstream input(path, std::ios::binary);
        check(input.is_open(), "READ_FAILED");
        auto raw = support::read_bounded(input, line_limit);
        report.bytes += raw.size();
        document = support::document(raw, line_limit);
    } catch (const std::invalid_argument&) {
        throw Failure{"INVALID_PROGRESS_MAP"};
    } catch (const Json::exception&) {
        throw Failure{"INVALID_PROGRESS_MAP"};
    }
    check(report.bytes <= byte_limit, "INPUT_LIMIT");
    const auto ids = detail::progress_map(document, rules);
    auto& counts = report.progress;
    counts.quests = !ids.quests.empty();
    counts.achievements = !ids.achievements.empty();
    for (const auto* name : {"quests", "achievements"}) {
        const auto file = directory / (std::string(name) + ".jsonl");
        const bool requested = std::string_view(name) == "quests" ? counts.quests : counts.achievements;
        check(requested || !fs::exists(fs::symlink_status(file)), "UNMAPPED_PROGRESS_FILE");
    }
    if (counts.quests) {
        std::set<std::string> documents;
        std::set<std::pair<Id, Id>> seen;
        std::map<Id, detail::Quests> records;
        detail::ChildIds children;
        read_rows(directory, "quests", report, [&](const Json& row) {
            report.fields(row, {"_id", "ownerUid", "parentQuestId", "state", "isFinished",
                                "completionRewardGranted", "childQuests"});
            check(documents.insert(reference(row.at("_id"))).second, "DUPLICATE_DOCUMENT");
            const auto owner = integer(row.at("ownerUid"), 1);
            check(players.contains(owner), "UNKNOWN_PLAYER");
            check(seen.emplace(owner, integer(row.at("parentQuestId"), 1)).second, "DUPLICATE_QUEST");
            detail::quest(row, report.line, ids.quests, records[owner], children, rules, counts);
        });
        for (const auto& [uid, goals] : records) {
            if (goals.empty()) continue;
            auto& player = *players.at(uid);
            auto state = Json::parse(player.projected);
            detail::project_quests(state.at("world"), rules, goals, report.line);
            project(player, state, bytes);
        }
    }
    if (counts.achievements) {
        std::set<std::string> documents;
        std::set<Id> seen;
        read_rows(directory, "achievements", report, [&](const Json& row) {
            report.fields(row, {"_id", "uid", "achievementList", "takenGoalRewardIdList"});
            check(documents.insert(reference(row.at("_id"))).second, "DUPLICATE_DOCUMENT");
            const auto owner = integer(row.at("uid"), 1);
            check(players.contains(owner), "UNKNOWN_PLAYER");
            check(seen.insert(owner).second, "DUPLICATE_ACHIEVEMENTS");
            auto& player = *players.at(owner);
            auto state = Json::parse(player.projected);
            detail::achievements(row, state.at("world"), rules, ids, counts);
            project(player, state, bytes);
        });
    }
}

Accounts read_export(const fs::path& directory, Report& report, const Json& rules) {
    auto types = item_types(rules, report);
    check(!directory.empty() && directory.native().find(fs::path::value_type{}) == fs::path::string_type::npos &&
          fs::is_directory(fs::symlink_status(directory)), "INVALID_DIRECTORY");
    for (const auto& entry : fs::directory_iterator(directory)) {
        const auto file = entry.path().filename();
        if (file == "quests.jsonl" || file == "achievements.jsonl" || file == "progress-map.json") {
            check(report.include_progress, "PROGRESS_NOT_REQUESTED");
            continue;
        }
        if (file == "mail.jsonl") {
            check(report.include_mail, "MAIL_NOT_REQUESTED");
            continue;
        }
        check(std::any_of(collections.begin(), collections.end(), [&](auto name) {
            return entry.path().filename() == std::string(name) + ".jsonl";
        }), "UNEXPECTED_FILE");
    }

    Accounts accounts;
    std::map<Id, Player*> players;
    std::set<std::string> usernames;
    std::set<Id> reserved;
    read_rows(directory, "accounts", report, [&](const Json& row) {
        report.fields(row, {"_id", "username", "reservedPlayerId"});
        check(accounts.size() < account_limit, "ACCOUNT_LIMIT");
        auto username = domain::text(row.at("username"), 64);
        check(username.size() <= 64 && username.find_first_of("@.") == std::string::npos, "INVALID_USERNAME");
        check(usernames.insert(username).second, "DUPLICATE_USERNAME");
        auto uid = field(row, "reservedPlayerId");
        check(!uid || reserved.insert(uid).second, "DUPLICATE_UID");
        check(accounts.emplace(reference(row.at("_id")), Account{username, report.line, uid, {}}).second,
              "DUPLICATE_ACCOUNT");
        ++report.accounts;
    });
    check(!accounts.empty(), "EMPTY_ACCOUNTS");
    std::size_t bytes = 0;
    read_rows(directory, "players", report, [&](const Json& row) {
        report.fields(row, {"_id", "accountId", "nickname", "signature", "headImage", "nameCardId", "properties",
                            "profileFrameId", "nameCardList", "flyCloakList", "costumeList", "traceEffectList",
                            "weaponSkinList", "birthday", "teamManager", "unlockedScenePoints", "pendingTransPointRewards",
                            "transPointRewardSnapshots", "forceLockedScenePoints", "mapMarks", "chatEmojiIdList"});
        auto it = accounts.find(reference(row.at("accountId")));
        check(it != accounts.end(), "UNKNOWN_ACCOUNT");
        auto& account = it->second;
        auto& player = account.player;
        check(!player.line, "DUPLICATE_PLAYER");
        auto uid = integer(row.at("_id"), 1);
        check(!account.uid || uid == account.uid, "RESERVED_UID_MISMATCH");
        check(account.uid || reserved.insert(uid).second, "DUPLICATE_UID");
        account.uid = uid;
        player.line = report.line;
        players.emplace(uid, &player);
        Json state = {{"schema", 1}, {"profile", profile(row, player, uid, report)},
                      {"mail", Json::array()}, {"inventory", Json::object()}, {"world", Json::object()}};
        for (const auto id : player.virtual_items) types.observe(id, false);
        teams(row, state.at("world"), report);
        waypoints(row, state.at("world"), report);
        detail::preferences(row, state);
        if (state.contains("markers")) report.markers += state.at("markers").size();
        if (state.at("profile").contains("emoji"))
            report.emojis += state.at("profile").at("emoji").at("emojiIds").size();
        project(player, state, bytes);
        ++report.players;
    });
    for (const auto& [key, account] : accounts) {
        if (!account.uid) {
            report.collection = "accounts";
            report.line = account.line;
            throw Failure{"MISSING_UID"};
        }
    }

    auto owned = [&](const char* name, auto consume) {
        std::set<std::string> ids;
        read_rows(directory, name, report, [&](const Json& row) {
            check(ids.insert(reference(row.at("_id"))).second, "DUPLICATE_DOCUMENT");
            auto it = players.find(integer(row.at("ownerId"), 1));
            check(it != players.end(), "UNKNOWN_PLAYER");
            consume(row, *it->second, report);
        });
    };
    owned("avatars", avatar);
    owned("items", [&](const Json& row, Player& player, Report& counts) {
        item(row, player, counts, types);
    });
    if (report.include_progress) read_progress(directory, report, players, rules, bytes);
    if (report.include_mail) read_mail(directory, report, players, types, rules, bytes);
    report.collection = "players";
    for (const auto& [uid, player] : players) {
        report.line = player->line;
        complete(*player, report, bytes);
    }
    return accounts;
}

void publish(const Accounts& accounts, const fs::path& destination) {
    storage::Repository staging(":memory:");
    for (const auto& [key, account] : accounts) {
        staging.import_account(account.username, account.uid);
        if (account.player.line)
            staging.save_player(account.uid, 0, Json::parse(account.player.projected));
    }
    check(staging.healthy(), "STAGING_FAILED");
    staging.backup(destination); // Verified, exclusive publication. No existing target is opened.
}
} // namespace

Json import_records(const fs::path& directory, std::optional<fs::path> destination, const Json& rules,
                    bool include_mail, bool include_progress) {
    Report report;
    report.include_mail = include_mail;
    report.include_progress = include_progress;
    try {
        if (destination) {
            report.collection = "destination";
            check(!fs::exists(fs::symlink_status(*destination)), "DESTINATION_EXISTS");
            report.collection = "input";
        }
        auto accounts = read_export(directory, report, rules);
        if (!destination) return report.result(true);
        report.collection = "destination";
        report.line = 0;
        auto success = report.result(false);
        publish(accounts, *destination);
        return success;
    } catch (const Failure& failure) {
        return report.result(!destination, failure.code);
    } catch (const domain::Error&) {
        return report.result(!destination, "INVALID_VALUE");
    } catch (const Json::exception&) {
        return report.result(!destination, "INVALID_RECORD");
    } catch (const std::exception&) {
        return report.result(!destination,
                             std::string_view(report.collection) == "destination" ? "PUBLISH_FAILED" : "READ_FAILED");
    }
}
} // namespace io::xiaohua::migration
