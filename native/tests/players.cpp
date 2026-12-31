#include <io/xiaohua/domain/players.hpp>
#include <future>
#include <stdexcept>
using namespace io::xiaohua;

namespace {
void check(bool ok) {
    if (!ok) throw std::runtime_error("player transaction failed");
}
template<class Exception, class F>
void rejects(F&& action) {
    try { action(); } catch (const Exception&) { return; }
    throw std::runtime_error("invalid request succeeded");
}
} // namespace

int main() {
    storage::Repository db(":memory:");
    domain::Players players(db);
    rejects<std::out_of_range>([&]{ players.get(1); });
    auto uid = db.create_account("test", "local-test-password").uid;
    check(players.get(uid).version == 0 && !db.load_player(uid));
    auto p = players.execute(uid, "profile.update", {{"nickname","小花"}}, 0);
    check(p.version == 1 && p.state.at("profile").at("nickname") == "小花");
    rejects<storage::Conflict>([&]{ players.execute(uid, "profile.update", {{"signature","old"}}, 0); });
    rejects<domain::Error>([&]{ players.execute(uid, "profile.update", {{"level",100},{"nickname","bad"}}); });
    rejects<domain::Error>([&]{ players.execute(uid, "profile.birthday", {{"month",2},{"day",30}}); });
    auto next = players.execute(uid, "profile.birthday", {{"month",2},{"day",29}}, 1);
    check(next.version == 2 && next.state.at("profile").at("nickname") == "小花");
    rejects<domain::Error>([&]{ players.execute(uid, "profile.birthday", {{"month",1},{"day",1}}); });
    rejects<domain::Error>([&]{ players.execute(uid, "inventory.give", {{"items",{{"7",2}}}}); });
    rejects<domain::Error>([&]{ players.execute(uid, "profile.update", {{"nickname",""}}); });
    rejects<domain::Error>([&]{ players.execute(uid, "profile.update", {{"nickname",std::string(17,'a')}}); });
    rejects<domain::Error>([&]{ players.execute(uid, "INVALID", domain::Json::object()); });
    auto mail = players.administer(uid, "mail.send", {{"title","Hello"},{"content","Welcome"},{"items",{{"7",2}}}});
    auto claim = [&] {
        try { return players.execute(uid,"mail.claim",{{"id",1}},mail.version).version; }
        catch (const storage::Conflict&) { return std::int64_t(0); }
    };
    auto r1 = std::async(std::launch::async,claim);
    auto r2 = std::async(std::launch::async,claim);
    check(r1.get() + r2.get() == mail.version + 1);
    check(players.get(uid).state.at("inventory").at("7") == 2);
    rejects<domain::Error>([&]{ players.execute(uid,"mail.claim",{{"id",1}}); });
    check(players.get(uid).version == mail.version + 1);
    players.administer(uid, "mail.send", {{"title","Two"},{"content","Test"},{"items",{{"7",2}}}});
    auto latest = players.administer(uid, "mail.send", {{"title","Three"},{"content","Test"},{"items",{{"7",1}}}});
    rejects<domain::Error>([&]{
        players.execute_many(uid, "mail.claim", {{{"id",2}},{{"id",1}}}, latest.version);
    });
    check(players.get(uid).version == latest.version && players.get(uid).state.at("inventory").at("7") == 2);
    auto result = players.execute_many(uid, "mail.claim", {{{"id",2}},{{"id",3}}}, latest.version);
    check(result.version == latest.version + 1 && result.state.at("inventory").at("7") == 5);
    auto smaller = players.execute(uid, "inventory.discard", {{"items",{{"7",1}}}}, result.version);
    check(smaller.state.at("inventory").at("7") == 4);
    rejects<domain::Error>([&]{ players.execute(uid, "inventory.discard", {{"items",{{"7",-1}}}}); });
    rejects<domain::Error>([&]{ players.execute(uid, "inventory.take", {{"items",{{"7",1}}}}); });

    // A failed sub-operation permanently closes the staging area. Neither
    // catching the error nor abandoning a reply may commit a partial change.
    {
        domain::Players::Transaction tx(players, uid, smaller.version);
        tx.apply("inventory.discard", {{"items", {{"7", 1}}}});
        rejects<domain::Error>([&]{ tx.apply("inventory.discard", {{"items", {{"7", 9}}}}); });
        rejects<domain::Error>([&]{ tx.commit(); });
    }
    {
        domain::Players::Transaction abandoned(players, uid, smaller.version);
        abandoned.apply("profile.update", {{"nickname", "pending"}});
    }
    check(players.get(uid).state == smaller.state);
    {
        domain::Players::Transaction planned(players, uid, smaller.version);
        planned.apply("inventory.discard", {{"items", {{"7", 2}}}});
        auto preview = planned.preview();
        check(preview.version == smaller.version && preview.state.at("inventory").at("7") == 2);
        check(players.get(uid).state == smaller.state);
        rejects<domain::Error>([&]{ planned.commit(); });
        rejects<domain::Error>([&]{ planned.preview(); });
    }
    domain::Players::Transaction winner(players, uid, smaller.version);
    domain::Players::Transaction late(players, uid, smaller.version);
    winner.apply("profile.update", {{"nickname", "winner"}});
    late.apply("profile.update", {{"nickname", "late"}});
    check(winner.commit().version == smaller.version + 1);
    rejects<domain::Error>([&]{ winner.commit(); });
    rejects<storage::Conflict>([&]{ late.commit(); });
    check(players.get(uid).state.at("profile").at("nickname") == "winner");
}
