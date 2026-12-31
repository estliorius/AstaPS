#include "packet_fixture.hpp"
#include "../src/protocol/beacons.hpp"
#include <io/xiaohua/domain/beacons.hpp>

using namespace io::xiaohua;
using namespace io::xiaohua::testing;

int main() {
    const auto rules = examples({"beacons.json"});
    PacketFixture<> f(rules);
    constexpr auto list = "CheckUgcUpdateReq", summary = "GetUgcBriefInfoReq", detail = "GetUgcReq",
                   practice = "MusicGameStartReq", start = "_MusicGameBookStartReq", settle = "_MusicGameBookSettleReq";
    constexpr auto kind = "UgcType_MUSIC_GAME";
    const Json query{{"ugc_type", kind}};
    f.denied(list, {{"ugc_type", "UgcType_SHORT_VIDEO"}}, "BEACON_UNSUPPORTED");
    const auto published = f.send(list, query, false).at("update_ugc_guid_list");
    require(published.size() == 2 && published.front().is_string());
    const auto guid = published.front();
    const Json lookup{{"ugc_type", kind}, {"ugc_guid", guid}};
    const auto first = f.send(summary, lookup, false).at("music_brief_info");
    require(first.at("is_published") && first.at("music_id") == 971 && first.at("note_count") == 3);
    require(first.at("version") == 1 && first.at("key_count") == 4 && !first.value("is_played", false));
    Json read{{"ugc_type", kind}, {"ugc_guid", guid}, {"get_ugc_type", "GetUgcType_PUBLISH"},
              {"schedule_id", 97}, {"ugc_record_usage", "RecordUsage_UGC_RECORD_USAGE_PLAY"}};
    f.denied(detail, read, "BEACON_UNSUPPORTED");
    read["is_require_brief"] = true;
    const auto public_record = f.send(detail, read, false);
    require(public_record.at("music_brief_info") == first);
    require(public_record.at("music_record") == Json({{"music_id", 971}}));
    require(!f.players.get(f.uid).state.contains("beacons"));
    auto bad = read;
    bad["schedule_id"] = 999;
    f.denied(detail, bad, "BEACON_STALE");

    const Json course{{"_beatmap_id", 971}, {"ugc_guid", guid}};
    const Json end{{"_beatmap_id", 971}, {"ugc_guid", guid}, {"is_finished", true}};
    f.denied(start, {{"_beatmap_id", 972}}, "BEACON_LOCKED");
    f.denied(start, {{"_beatmap_id", 972}, {"ugc_guid", guid}}, "BEACON_STALE");
    require(f.send(practice, {{"music_basic_id", 971}}, true, "_MusicGameBookStartRsp") == course);
    require(f.players.get(f.uid).state.at("beacons").at("active").at("practice"));
    f.denied(start, course, "BEACON_ACTIVE");
    f.denied(settle, end, "BEACON_RUNNING");
    auto forged = end;
    forged["score"] = 99999;
    f.denied(settle, forged, "INVALID_FIELDS");
    // Backdate only the fixture clock. Correct presses pass through the
    // domain checks with distinct server times. No results are injected.
    auto elapse = [&](bool react) {
        f.db.update_player(f.uid, [&](Json& state) {
            auto& data = state.at("beacons");
            auto& active = data.at("active");
            const auto at = active.at("startedAt").get<std::int64_t>() - 30;
            active["startedAt"] = at;
            active["endsAt"] = at + 16;
            data["lastAt"] = at;
            if (!react) return;
            const auto id = active.at("runId");
            domain::Signals signals;
            const auto press = [&](int index, const char* direction, int seconds) {
                const Json args{{"runId", id}, {"index", index}, {"sequence", index}, {"direction", direction}};
                require(domain::beacons::apply(state, "beacons.tap", args, rules, at + seconds, false, signals));
            };
            press(1, "north", 2);
            press(2, "west", 7);
            require(signals.empty());
        });
    };
    elapse(false);
    const auto trial = f.send(settle, end);
    require(!trial.value("is_new_record", false) && !trial.value("is_stored", false));
    require(!f.players.get(f.uid).state.at("beacons").contains("records"));
    require(f.send(start, course) == course);
    elapse(true);
    const auto result = f.send(settle, end);
    require(result.at("is_new_record") && result.at("is_stored") && result.at("ugc_guid") == guid);
    f.denied(settle, end, "BEACON_INACTIVE");
    const auto achieved = f.send(detail, read, false).at("music_brief_info");
    require(achieved.at("is_played") && achieved.at("max_score") == 240);
    require(f.players.get(f.uid).state.at("beacons").at("pending").contains("971"));

    auto saved = rules.at("beacons").at("courses").at("971");
    saved.erase("rewards");
    saved["name"] = "个人练习";
    saved["slot"] = 1;
    saved["version"] = 0;
    f.players.execute(f.uid, "beacons.save", saved);
    const auto refs = f.send(list, query, false).at("update_ugc_guid_list");
    require(refs.size() == 3);
    Json own;
    for (const auto& entry : refs)
        if (entry != published.front() && entry != published.back()) own = entry;
    require(own.is_string());
    const Json local{{"ugc_type", kind}, {"ugc_guid", own}};
    read["ugc_guid"] = own;
    f.denied(detail, read, "BEACON_UNSUPPORTED");
    read["get_ugc_type"] = "GetUgcType_MINE";
    const auto private_record = f.send(detail, read, false);
    const auto& personal = private_record.at("music_brief_info");
    require(personal.at("creator_nickname") == f.players.get(f.uid).state.at("profile").at("nickname"));
    require(personal.at("music_id") == 900001 && !personal.value("is_published", false));
    require(personal.at("save_time") != 0 && !personal.value("is_played", false));
    require(f.send(start, {{"ugc_guid", own}}).at("_beatmap_id") == 900001);
    elapse(true);
    f.send(settle, {{"ugc_guid", own}, {"is_finished", true}});
    require(!f.players.get(f.uid).state.at("beacons").at("pending").contains("900001"));
    require(f.send(summary, local, false).at("music_brief_info").at("max_score") == 240);

    const auto author = f.uid;
    f.uid = f.db.create_account("trainee", "another test password", 43).uid;
    f.players.execute(f.uid, "beacons.save", saved);
    f.denied(summary, local, "BEACON_UNKNOWN");
    f.denied(start, {{"ugc_guid", own}}, "BEACON_UNKNOWN");
    require(!f.send(summary, lookup, false).at("music_brief_info").value("is_played", false));
    f.uid = author;
    f.players.execute(f.uid, "beacons.delete", {{"slot", 1}, {"version", 1}});
    f.denied(detail, read, "BEACON_UNKNOWN");
    require(f.tested.size() == protocol::handlers::beacons_requests.size());
    for (auto name : protocol::handlers::beacons_requests) require(f.tested.contains(name));
}
