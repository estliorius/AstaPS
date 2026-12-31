#include "field_party.hpp"
#include "tactics.hpp"
#include <io/xiaohua/domain/combat.hpp>
#include <set>

namespace io::xiaohua::domain::field::party {
namespace {
using rule_data::section;
using collision::point;
constexpr std::int64_t end_time = 253402300799;

std::string member_key(const Json& member) {
    return std::to_string(positive(member.at("avatarId")));
}

void bind_school(const Json& state, const Json& rules, Json& run, const Json& member) {
    const auto key = member_key(member);
    const auto& saved = section(section(section(state, "resonance"), "attuned"), key);
    if (saved.empty()) return;
    const auto area = std::to_string(positive(saved.at("areaId")));
    const auto& spec = section(section(rules, "resonance"), area);
    // Retiring a station does not rewrite a fight already in progress. It
    // only prevents the effect being carried into a new run.
    if (spec.empty() || spec.at("school") != saved.at("school")) return;
    const auto at = number(run.at("startedAt"), 0, end_time);
    if (number(saved.at("attunedAt"), 0, end_time) > at) throw Error("CLOCK_ROLLBACK");
    run["attunements"][key] = {{"school", spec.at("school")}, {"readyAt", at}, {"shield", 0}, {"shieldUntil", 0}};
}

void promote(Json& run, const std::string& key, std::int64_t now, bool automatic) {
    auto& party = run.at("party");
    auto& bench = party.at("bench");
    auto& current = run.at("member");
    const auto old = member_key(current);
    if (old == key) throw Error("ALREADY_ON_FIELD");
    if (!bench.contains(key)) throw Error("NOT_IN_FIELD_PARTY");
    if (number(bench.at(key).at("hp")) == 0) throw Error("MEMBER_DEFEATED");
    if (member_key(bench.at(key)) != key || bench.contains(old)) throw Error("INVALID_FIELD_PARTY");
    // Keep all cooldowns and any projectile already fired. Swapping cannot
    // heal an ally or extend a previous guard.
    current.swap(bench.at(key));
    bench[old] = std::move(bench.at(key));
    bench.erase(key);
    run.at("guardUntil") = 0;
    party["lastSwitch"] = {{"from", identifier(old)}, {"to", identifier(key)}, {"auto", automatic}, {"at", now}};
    party["nextSwitchAt"] = now + 2;
}
} // namespace

void prepare(const Json& state, Json& run, const Json& rules, bool include_team) {
    const auto& actor = run.at("member");
    bind_school(state, rules, run, actor);
    if (!include_team) return;
    const auto& world = section(state, "world");
    if (!world.contains("activeTeamId")) throw Error("EMPTY_TEAM");
    const auto team = std::to_string(number(world.at("activeTeamId"), 1, 20));
    const auto& roster = section(section(world, "teams"), team);
    if (!roster.contains("avatarIds")) throw Error("EMPTY_TEAM");
    const auto& ids = roster.at("avatarIds");
    if (!ids.is_array() || ids.size() < 2 || ids.size() > 4) throw Error("FIELD_PARTY_SIZE");
    const auto leader = positive(actor.at("avatarId"));
    std::set<std::int32_t> unique;
    auto bench = Json::object();
    for (const auto& value : ids) {
        const auto id = positive(value);
        if (!unique.insert(id).second) throw Error("DUPLICATE_AVATAR");
        if (id == leader) continue;
        auto member = combat::party_member(state, id, id);
        bind_school(state, rules, run, member);
        bench[std::to_string(id)] = std::move(member);
    }
    if (!unique.contains(leader)) throw Error("NOT_IN_ACTIVE_TEAM");
    run["party"] = {{"bench", std::move(bench)}, {"order", ids}, {"nextSwitchAt", run.at("startedAt")}};
}

void switch_member(Json& run, std::int32_t id, std::int64_t now) {
    if (!run.contains("party")) throw Error("NO_FIELD_PARTY");
    if (now < number(run.at("party").at("nextSwitchAt"), 0, end_time)) throw Error("SWITCH_COOLDOWN");
    promote(run, std::to_string(id), now, false);
}

bool substitute(Json& run, std::int64_t now) {
    if (!run.contains("party")) return false;
    const auto& party = run.at("party");
    const auto& order = party.at("order");
    const auto& bench = party.at("bench");
    if (!order.is_array() || order.size() < 2 || order.size() > 4 || bench.size() + 1 != order.size())
        throw Error("INVALID_FIELD_PARTY");
    for (const auto& value : order) {
        const auto key = std::to_string(positive(value));
        if (!bench.contains(key) || number(bench.at(key).at("hp")) == 0) continue;
        promote(run, key, now, true);
        return true;
    }
    return false;
}

std::int64_t absorb(Json& run, std::int64_t damage, std::int64_t tick) {
    const auto key = member_key(run.at("member"));
    if (!section(run, "attunements").contains(key)) return damage;
    auto& effect = run.at("attunements").at(key);
    if (number(effect.at("shieldUntil"), 0, end_time) <= tick) return damage;
    const auto capacity = number(effect.at("shield"));
    const auto absorbed = std::min(capacity, damage);
    effect.at("shield") = capacity - absorbed;
    return damage - absorbed;
}

bool pulse(Json& run, std::int64_t now, Signals& signals) {
    const auto& actor = run.at("member");
    const auto key = member_key(actor);
    if (!section(run, "attunements").contains(key)) throw Error("ATTUNEMENT_REQUIRED");
    auto& effect = run.at("attunements").at(key);
    if (now < number(run.at("skillAt"), 0, end_time) || now < number(effect.at("readyAt"), 0, end_time))
        throw Error("FIELD_SKILL_COOLDOWN");
    const auto& school = effect.at("school");
    const bool heat = school == "ember", frost = school == "frost", stone = school == "stone";
    if (!heat && !frost && !stone) throw Error("UNKNOWN_SCHOOL");
    const auto here = point(run.at("position"));
    const collision::Obstacles walls(run);
    const auto attack = number(actor.at("attack"), 1, 1000000);
    const auto base = heat ? attack * 3 / 2 : frost ? attack : std::max<std::int64_t>(1, attack / 2);
    std::int64_t damage = 0;
    std::int32_t reactions = 0;
    auto targets = Json::array();
    for (auto& enemy : run.at("enemies")) {
        const auto hp = number(enemy.at("hp"), 0, 1000000);
        if (hp == 0) continue;
        const auto pos = point(enemy.at("position"));
        if (collision::distance_squared(here, pos) > 9 || walls.blocked(here, pos)) continue;
        const bool marked = now < number(enemy.value("markedUntil", Json(0)), 0, end_time);
        const bool react = marked && ((heat && enemy.at("mark") == "frost") ||
                                     (frost && enemy.at("mark") == "ember"));
        const auto loss = std::min(hp, base + (react ? 2 * attack : 0));
        tactics::hit(run, enemy, loss);
        damage += loss;
        if (react) ++reactions;
        if (react || loss == hp) {
            enemy.erase("mark");
            enemy.erase("markedUntil");
        } else if (!stone) {
            enemy["mark"] = school;
            enemy["markedUntil"] = now + 6;
        }
        if (frost && loss < hp) {
            enemy.erase("strikeAt");
            enemy.erase("aim");
            for (const auto* timer : {"moveAt", "attackAt"})
                enemy.at(timer) = std::max(now + 3, number(enemy.at(timer), 0, end_time));
        }
        targets.push_back({{"entityId", enemy.at("entityId")}, {"damage", loss}, {"reacted", react}});
    }
    if (targets.empty() && !stone) throw Error("NO_FIELD_TARGET");
    if (stone) {
        effect.at("shield") = number(actor.at("maxHp")) / 4 + number(actor.at("defense"));
        effect.at("shieldUntil") = now + 5;
    }
    const auto count = number(run.value("reactions", Json(0)), 0, 8 * 180);
    run["reactions"] = count + reactions;
    run["lastPulse"] = {{"school", school}, {"avatarId", actor.at("avatarId")}, {"at", now}, {"damage", damage},
                        {"hits", targets.size()}, {"targets", std::move(targets)}, {"reactions", reactions}};
    effect.at("readyAt") = now + 6;
    run.at("skillAt") = now + 1;
    if (reactions) signals.push_back({"field.react", positive(run.at("id")), reactions});
    return tactics::cleared(run);
}
} // namespace io::xiaohua::domain::field::party
