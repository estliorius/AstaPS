#include "beacons.hpp"
#include <io/xiaohua/domain/beacons.hpp>

namespace io::xiaohua::protocol::handlers {
namespace {
using domain::rule_data::fields;
constexpr auto local_type = "UgcType_MUSIC_GAME";
constexpr auto personal = domain::beacons::private_base;

// Public IDs are versioned. A private reference also binds the account and
// edit generation. The high bit separates the two identifier spaces.
std::string reference(int uid, int course, const Json& spec) {
    const auto version = static_cast<std::uint64_t>(positive(spec.at("version")));
    if (course < personal) return std::to_string((version << 32) | static_cast<std::uint32_t>(course));
    const auto owner = (std::uint64_t{1} << 63) | (static_cast<std::uint64_t>(uid) << 32);
    return std::to_string(owner | (version << 3) | static_cast<std::uint32_t>(course - personal));
}

int resolve(const Context& ctx, const Json& entries) {
    int course = 0;
    for (const auto field : {"_beatmap_id", "music_basic_id"}) {
        if (!ctx.in.contains(field)) continue;
        const auto supplied = id(ctx.in, field);
        if (course && course != supplied) throw Error("BEACON_STALE");
        course = supplied;
    }
    if (ctx.in.contains("ugc_guid")) {
        const auto& guid = ctx.in.at("ugc_guid").get_ref<const std::string&>();
        for (const auto& [key, spec] : entries.items()) {
            const auto entry = identifier(key);
            if (reference(ctx.uid, entry, spec) != guid) continue;
            if (course && course != entry) throw Error("BEACON_STALE");
            return entry;
        }
        throw Error("BEACON_UNKNOWN");
    }
    if (course >= personal || !course || !entries.contains(std::to_string(course))) throw Error("BEACON_UNKNOWN");
    return course;
}

Json brief(const Json& state, int course, const Json& spec, const std::string& guid) {
    const auto& records = section(section(state, "beacons"), "records");
    const auto& record = section(records, std::to_string(course));
    const bool played = !record.empty() && record.at("version") == spec.at("version");
    Json data{{"ugc_guid", guid}, {"music_id", course}, {"note_count", spec.at("points").size()},
              {"key_count", 4}, {"version", spec.at("version")}, {"is_published", course < personal},
              {"is_played", played}, {"max_score", played ? record.at("bestScore") : Json(0)}};
    if (course > personal) {
        data["creator_nickname"] = state.at("profile").at("nickname");
        data["save_time"] = spec.at("savedAt");
    } else data["creator_nickname"] = "本服航标站";
    return data;
}

Json browse(Context& ctx) {
    const bool index = ctx.request == "CheckUgcUpdateReq", full = ctx.request == "GetUgcReq";
    if (index) fields(ctx.in, {"ugc_type"});
    else if (!full) fields(ctx.in, {"ugc_type", "ugc_guid"});
    else fields(ctx.in, {"ugc_type", "ugc_guid", "schedule_id", "get_ugc_type", "ugc_record_usage"},
                {"is_require_brief"});
    if (ctx.in.at("ugc_type") != local_type) throw Error("BEACON_UNSUPPORTED");
    const auto& state = ctx.read();
    const auto& source = ctx.players.catalog();
    const auto entries = domain::beacons::collection(state, source);
    if (index) {
        auto ids = Json::array();
        for (const auto& [key, spec] : entries.items()) ids.push_back(reference(ctx.uid, identifier(key), spec));
        return {{"ugc_type", local_type}, {"update_ugc_guid_list", ids}};
    }
    const auto course = resolve(ctx, entries);
    const auto& spec = entries.at(std::to_string(course));
    const auto guid = reference(ctx.uid, course, spec);
    Json response{{"ugc_type", local_type}, {"ugc_guid", guid}, {"music_brief_info", brief(state, course, spec, guid)}};
    if (full) {
        const auto& usage = ctx.in.at("ugc_record_usage");
        const auto scope = course > personal ? "GetUgcType_MINE" : "GetUgcType_PUBLISH";
        if (!ctx.in.value("is_require_brief", false) || ctx.in.at("get_ugc_type") != scope ||
            (usage != "RecordUsage_UGC_RECORD_USAGE_PLAY" && usage != "RecordUsage_UGC_RECORD_USAGE_TRIAL"))
            throw Error("BEACON_UNSUPPORTED");
        if (id(ctx.in, "schedule_id") != source.at("beacons").at("scheduleId")) throw Error("BEACON_STALE");
        // This local adapter returns a catalog reference and player summary.
        // The direction markers live in the game state, never in media tracks.
        response["ugc_record_usage"] = usage;
        response["music_record"] = {{"music_id", course}};
    }
    return response;
}
} // namespace

Json beacons_packet(Context& ctx) {
    if (ctx.request == "CheckUgcUpdateReq" || ctx.request == "GetUgcBriefInfoReq" || ctx.request == "GetUgcReq")
        return browse(ctx);
    const bool settle = ctx.request == "_MusicGameBookSettleReq";
    const bool practice_request = ctx.request == "MusicGameStartReq";
    if (settle) {
        fields(ctx.in, {"is_finished"}, {"_beatmap_id", "ugc_guid"});
        if (ctx.in.at("is_finished") != true) throw Error("BEACON_UNSUPPORTED");
    } else if (practice_request) {
        fields(ctx.in, {}, {"_beatmap_id", "music_basic_id", "ugc_guid", "is_save_score"});
    } else if (ctx.request == "_MusicGameBookStartReq") {
        fields(ctx.in, {}, {"_beatmap_id", "ugc_guid"});
    } else throw Error("UNSUPPORTED_PACKET");
    const auto& state = ctx.read();
    const auto entries = domain::beacons::collection(state, ctx.players.catalog());
    const auto course = resolve(ctx, entries);
    const auto& spec = entries.at(std::to_string(course));
    Json response{{"_beatmap_id", course}, {"ugc_guid", reference(ctx.uid, course, spec)}};
    if (settle) {
        const auto& run = section(section(state, "beacons"), "active");
        if (run.empty()) throw Error("BEACON_INACTIVE");
        if (run.at("courseId") != course) throw Error("BEACON_STALE");
        const Json args{{"runId", run.at("runId")}};
        const auto& last = ctx.change("beacons.settle", args).at("beacons").at("last");
        response["is_new_record"] = last.at("isNewRecord");
        response["is_stored"] = !last.at("practice").get<bool>();
    } else {
        const bool practice = practice_request && !ctx.in.value("is_save_score", false);
        ctx.change("beacons.start", {{"courseId", course}, {"version", spec.at("version")}, {"practice", practice}});
    }
    return response;
}
} // namespace io::xiaohua::protocol::handlers
