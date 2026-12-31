#include "intent.hpp"

namespace io::xiaohua::domain::combat::intent {
namespace {
using rule_data::fields;

std::string_view answer(std::string_view move) {
    if (move == "slam") return "guard";
    if (move == "sweep") return "flare";
    if (move == "siphon") return "mend";
    if (move == "shell") return "basic";
    if (move == "strike") return "";
    throw Error("INVALID_ENEMY_MOVE");
}

void check_deck(const Json& deck) {
    if (!deck.is_array() || deck.empty() || deck.size() > 12) throw Error("INVALID_ENEMY_DECK");
    for (const auto& move : deck) answer(text(move, 8));
}

Json forecast(const Json& fight, std::size_t index) {
    const auto& enemy = fight.at("enemies").at(index);
    const auto wave = positive(fight.at("wave"));
    const auto& spec = fight.at("waves").at(wave - 1).at(index);
    if (!spec.contains("pattern") || !number(enemy.at("hp"))) return nullptr;
    const auto& pattern = spec.at("pattern");
    const auto turn = number(fight.at("turn"), 0, 200);
    const bool late = pattern.contains("below") &&
        number(enemy.at("hp")) * 100 <= number(enemy.at("maxHp")) * number(pattern.at("below"), 1, 99);
    const auto& deck = pattern.at(late ? "final" : "opening");
    const auto& move = deck.at(static_cast<std::size_t>(turn) % deck.size());
    Json result{{"kind", move}, {"phase", late ? 2 : 1}, {"turn", turn + 1}};
    const auto response = answer(move.get_ref<const std::string&>());
    if (!response.empty()) result["answer"] = std::string(response);
    return result;
}
} // namespace

void validate(const Json& spec) {
    if (!spec.contains("pattern")) return;
    if (spec.contains("chargeEvery")) throw Error("AMBIGUOUS_ENEMY_PATTERN");
    const auto& pattern = spec.at("pattern");
    fields(pattern, {"opening"}, {"below", "final"});
    check_deck(pattern.at("opening"));
    if (pattern.contains("below") != pattern.contains("final")) throw Error("INCOMPLETE_ENEMY_PHASE");
    if (pattern.contains("below")) {
        number(pattern.at("below"), 1, 99);
        check_deck(pattern.at("final"));
    }
}

void announce(Json& fight) {
    auto& foes = fight.at("enemies");
    for (std::size_t i = 0; i < foes.size(); ++i) {
        auto move = forecast(fight, i);
        if (move.is_null()) foes.at(i).erase("intent");
        else foes.at(i)["intent"] = std::move(move);
    }
}

void verify(const Json& fight, std::size_t index) {
    const auto& enemy = fight.at("enemies").at(index);
    const auto expected = forecast(fight, index);
    if (!enemy.contains("intent")) {
        if (!expected.is_null()) throw Error("INVALID_ENEMY_INTENT");
        return;
    }
    const auto& actual = enemy.at("intent");
    if (expected.is_null() || actual != expected) throw Error("INVALID_ENEMY_INTENT");
    // A numeric comparison alone treats 1.0 and 1 as equal.
    if (!actual.at("turn").is_number_integer() || !actual.at("phase").is_number_integer())
        throw Error("INVALID_ENEMY_INTENT");
}

std::string_view kind(const Json& enemy) {
    if (!enemy.contains("intent")) return {};
    return enemy.at("intent").at("kind").get_ref<const std::string&>();
}

Json& weakest(Json& members) {
    Json* best = nullptr;
    for (auto& member : members) {
        if (!number(member.at("hp"))) continue;
        if (!best || number(member.at("hp")) * number(best->at("maxHp")) <
                     number(best->at("hp")) * number(member.at("maxHp"))) best = &member;
    }
    if (!best) throw Error("INVALID_COMBAT_STATE");
    return *best;
}
} // namespace io::xiaohua::domain::combat::intent
