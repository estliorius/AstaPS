#include "visits.hpp"
#include <io/xiaohua/domain/rule_data.hpp>

namespace io::xiaohua::protocol::visits {
using domain::Error;
using domain::positive;
using domain::rule_data::fields;

Json configure(social::Service& service, User uid, const Json& body) {
    fields(body, {}, {"option"});
    constexpr auto ask = "FriendEnterHomeOption_NEED_CONFIRM", deny = "FriendEnterHomeOption_REFUSE";
    constexpr auto friends = "FriendEnterHomeOption_DIRECT";
    const auto option = body.value("option", Json(ask));
    if (option != ask && option != deny && option != friends) throw Error("INVALID_HOME_ACCESS");
    const auto* access = option == friends ? "friends" : (option == deny ? "closed" : "approval");
    service.execute(uid, "visit.options", {{"access", access}});
    return {{"comp_info", {{"friend_enter_home_option", option}}}};
}

Json request(social::Service& service, User uid, const Json& body) {
    fields(body, {"target_uid"});
    const auto host = positive(body.at("target_uid"));
    const auto result = service.execute(uid, "visit.request", {{"targetUid", host}});
    return {{"target_uid", host}, {"param_list", Json::array({result.at("status") == "visiting" ? 2 : 1})}};
}

Json decide(social::Service& service, User uid, const Json& body) {
    fields(body, {"apply_uid"}, {"is_agreed"});
    const auto guest = positive(body.at("apply_uid"));
    const bool approve = body.value("is_agreed", false);
    service.execute(uid, "visit.respond", {{"targetUid", guest}, {"accept", approve}});
    return {{"apply_uid", guest}, {"is_agreed", approve}};
}

Json kick(social::Service& service, User uid, const Json& body) {
    fields(body, {}, {"is_kick_all", "target_uid"});
    const auto all = body.value("is_kick_all", false);
    if (body.contains("target_uid") == all) throw Error("INVALID_VISIT_DECISION");
    if (all) {
        service.execute(uid, "visit.kick", {{"all", true}});
        return {{"is_kick_all", true}};
    }
    const auto guest = positive(body.at("target_uid"));
    service.execute(uid, "visit.kick", {{"targetUid", guest}});
    return {{"target_uid", guest}};
}
} // namespace io::xiaohua::protocol::visits
