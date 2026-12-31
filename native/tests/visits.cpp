#include "example_rules.hpp"
#include "private_directory.hpp"
#include <io/xiaohua/protocol/dispatcher.hpp>
#include <io/xiaohua/social/service.hpp>

#include <future>
#include <random>

namespace {
using namespace io::xiaohua;
using namespace io::xiaohua::testing;
namespace fs = std::filesystem;

struct Temporary {
    fs::path path = fs::temp_directory_path() / ("astaps-visits-" + std::to_string(std::random_device{}()));
    Temporary() { require(test::create_private_directory(path)); }
    ~Temporary() {
        std::error_code ignored;
        fs::remove_all(path, ignored);
    }
};

template<typename F>
void expect(string_view code, F run, std::source_location at = std::source_location::current()) {
    try {
        run();
    } catch (const domain::Error& e) {
        if (e.what() != code) throw;
        return;
    }
    require(false, at);
}

Json target(int uid) { return {{"targetUid", uid}}; }
std::string name(int uid) { return "home-visitor-" + std::to_string(uid); }
constexpr auto password = "test-only-password";

void run() {
    Temporary dir;
    const auto file = dir.path / "test.db";
    storage::Repository db(file);
    domain::Players players(db, examples({"housing.json", "gallery.json", "draws.json"}));
    social::Service owner(file), guest(file);
    protocol::Registry registry;
    protocol::Dispatcher dispatcher(registry, players, &owner);
    auto send = [&](int uid, string_view cmd, const Json& args = empty) {
        auto frame = protocol::Frame{registry.id(cmd).value(), {}, registry.encode(cmd, args)};
        const auto reply = dispatcher.dispatch(uid, protocol::Frame::parse(frame.serialize()), {});
        require(!reply.revision);
        const auto response = cmd == "SetFriendEnterHomeOptionReq" ? std::string("PlayerHomeCompInfoNotify")
                            : std::string(cmd.substr(0, cmd.size() - 3)) + "Rsp";
        require(registry.name(reply.frame.opcode) == response);
        return registry.decode(response, reply.frame.body);
    };
    for (int i = 1; i <= 6; ++i) {
        db.create_account(name(i), password, i);
        require(db.login(name(i), password).has_value());
    }
    auto link = [&](int i) {
        guest.execute(i, "friend.request", target(1));
        owner.execute(1, "friend.accept", target(i));
    };
    const auto defaults = owner.execute(1, "visit.list", empty);
    require(defaults.at("access") == "closed" && defaults.at("version") == 0);
    const Json ask{{"version", 0}, {"access", "approval"}};
    expect("HOME_REQUIRED", [&] { owner.execute(1, "visit.options", ask); });
    expect("NOT_FRIENDS", [&] { guest.execute(2, "visit.request", target(1)); });
    link(2);
    expect("HOME_CLOSED", [&] { guest.execute(2, "visit.request", target(1)); });
    expect("REVISION_REQUIRED", [&] { send(1, "TryEnterHomeReq", {{"target_uid", 1}}); });
    players.execute(1, "home.enter", empty);
    db.update_player(1, [](Json& state) { state["housing"]["furniture"]["801"] = 1; });
    players.execute(1, "home.edit", {{"enabled", true}});
    players.execute(1, "home.editReady", empty);
    const Json placements = Json::array({{{"furnitureId", 801}, {"x", 1}, {"z", 2}, {"rotation", 90}}});
    players.execute(1, "home.arrange", {{"placements", placements}});
    players.execute(1, "home.edit", {{"enabled", false}});
    const auto version = players.get(1).version;
    send(1, "SetFriendEnterHomeOptionReq");
    expect("VISIT_CHANGED", [&] { owner.execute(1, "visit.options", ask); });
    expect("NOT_FRIENDS", [&] { send(3, "TryEnterHomeReq", {{"target_uid", 1}}); });
    const Json wireHost{{"target_uid", 1}};
    require(send(2, "TryEnterHomeReq", wireHost).at("param_list").at(0) == 1);
    auto pending = owner.execute(1, "visit.list", empty).at("incoming").at(0);
    auto id = pending.at("visitId").get<std::int64_t>();
    require(guest.execute(2, "visit.request", target(1)).at("visitId") == id);
    const Json read{{"targetUid", 1}, {"visitId", id}};
    expect("VISIT_UNAVAILABLE", [&] { guest.execute(2, "visit.layout", read); });
    expect("VISIT_CHANGED", [&] {
        owner.execute(1, "visit.respond", {{"targetUid", 2}, {"accept", true}, {"visitId", id + 1}});
    });
    const Json yes{{"apply_uid", 2}, {"is_agreed", true}};
    require(send(1, "PlayerApplyEnterHomeResultReq", yes).at("is_agreed") == true);
    expect("NO_VISIT_REQUEST", [&] { send(1, "PlayerApplyEnterHomeResultReq", yes); });
    expect("VISIT_UNAVAILABLE", [&] { guest.execute(3, "visit.layout", read); });
    require(send(2, "TryEnterHomeReq", wireHost).at("param_list").at(0) == 2);
    const auto view = guest.execute(2, "visit.layout", read);
    require(view.size() == 6 && view.at("placements") == placements && view.at("comfort") == 2 &&
            view.at("moduleId") == 0 && view.at("ownerUid") == 1 && view.at("visitId") == id &&
            view.at("expiresAt") > 0);
    require(players.get(1).version == version && !db.load_player(2));
    players.administer(1, "avatar.grant", {{"avatarId", 7}});
    players.execute(1, "gallery.create", {{"slotId", 1}, {"templateId", 981}});
    players.execute(1, "gallery.avatar", {{"avatarId", 7}});
    players.execute(1, "gallery.outfit", {{"avatarId", 7}, {"sequence", 1}, {"pieces", {9802, 9801}}});
    require(guest.execute(2, "visit.layout", read) == view);
    players.execute(1, "gallery.publish", {{"visible", true}});
    auto shared = view;
    shared["exhibit"] = {{"slotId", 1}, {"templateId", 981}, {"avatarId", 7}, {"pieces", {9801, 9802}}};
    require(guest.execute(2, "visit.layout", read) == shared);
    expect("VISIT_UNAVAILABLE", [&] { guest.execute(3, "visit.layout", read); });
    players.execute(1, "gallery.publish", {{"visible", false}});
    require(guest.execute(2, "visit.layout", read) == view);
    players.execute(1, "gallery.publish", {{"visible", true}});
    players.execute(1, "gallery.template", {{"slotId", 1}, {"templateId", 982}});
    require(guest.execute(2, "visit.layout", read) == view);
    players.execute(1, "gallery.publish", {{"visible", true}});
    players.execute(1, "home.edit", {{"enabled", true}});
    expect("VISIT_UNAVAILABLE", [&] { guest.execute(2, "visit.layout", read); });
    players.execute(1, "home.editReady", empty);
    players.execute(1, "home.arrange", {{"placements", Json::array()}});
    players.execute(1, "home.edit", {{"enabled", false}});
    const auto cleared = guest.execute(2, "visit.layout", read);
    require(cleared.at("placements") == Json::array() && cleared.at("comfort") == 0);
    send(1, "HomeKickPlayerReq", {{"target_uid", 2}});
    expect("VISIT_UNAVAILABLE", [&] { guest.execute(2, "visit.layout", read); });
    guest.execute(2, "visit.request", target(1));
    send(1, "PlayerApplyEnterHomeResultReq", {{"apply_uid", 2}});
    require(!guest.execute(2, "visit.list", empty).contains("outgoing"));
    guest.execute(2, "visit.request", target(1));
    const auto options = send(1, "SetFriendEnterHomeOptionReq", {{"option", "FriendEnterHomeOption_DIRECT"}});
    require(options.at("comp_info").at("friend_enter_home_option") == "FriendEnterHomeOption_DIRECT");
    require(!guest.execute(2, "visit.list", empty).contains("outgoing"));
    for (int i = 3; i <= 6; ++i) link(i);
    for (int i = 2; i <= 4; ++i) guest.execute(i, "visit.request", target(1));
    auto join = [&](social::Service& service, int uid) {
        try {
            return service.execute(uid, "visit.request", target(1)).at("status") == "visiting";
        } catch (const domain::Error& e) {
            if (string_view(e.what()) != "VISIT_CAPACITY") throw;
            return false;
        }
    };
    auto other = std::async(std::launch::async, [&] { return join(owner, 5); });
    const auto joined = join(guest, 6);
    require(joined != other.get() && owner.execute(1, "visit.list", empty).at("visitors").size() == 4);
    expect("VISIT_CHANGED", [&] { guest.execute(2, "visit.leave", read); });
    guest.execute(2, "visit.leave", target(1));
    expect("INVALID_VISIT_DECISION", [&] { send(1, "HomeKickPlayerReq", {{"is_kick_all", true}, {"target_uid", 3}}); });
    send(1, "HomeKickPlayerReq", {{"is_kick_all", true}});
    require(owner.execute(1, "visit.list", empty).at("visitors").empty());
    guest.execute(2, "visit.request", target(1));
    require(db.login(name(2), password).has_value());
    require(owner.execute(1, "visit.list", empty).at("visitors").empty());
    guest.execute(2, "visit.request", target(1));
    const auto session = db.login(name(1), password).value();
    require(!guest.execute(2, "visit.list", empty).contains("outgoing"));
    guest.execute(2, "visit.request", target(1));
    require(db.revoke(session.token));
    expect("VISIT_OFFLINE", [&] { guest.execute(2, "visit.request", target(1)); });
    require(db.login(name(1), password).has_value());
    guest.execute(2, "visit.request", target(1));
    owner.execute(1, "friend.block", target(2));
    require(!guest.execute(2, "visit.list", empty).contains("outgoing"));
    expect("NOT_FRIENDS", [&] { guest.execute(2, "visit.request", target(1)); });
    guest.execute(3, "visit.request", target(1));
    require(db.healthy());
    const auto backup = dir.path / "backup.db", restored = dir.path / "restored.db";
    db.backup(backup);
    storage::Repository::verify_backup(backup);
    storage::Repository::restore(backup, restored);
    storage::Repository copy(restored);
    require(copy.healthy() && !copy.active_sessions());
    require(copy.login(name(1), password).has_value() && copy.login(name(3), password).has_value());
    const auto list = social::Service(restored).execute(1, "visit.list", empty);
    require(list.at("visitors").empty() && list.at("access") == "friends");
}
} // namespace

int main() { run(); }
