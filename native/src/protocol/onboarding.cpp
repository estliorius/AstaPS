#include "onboarding.hpp"
#include <io/xiaohua/domain/rule_data.hpp>

namespace io::xiaohua::protocol::handlers {
namespace {
string_view input_type(const Json& value) {
    if (value == "_UiSettingInputType_UI_SETTING_INPUT_TYPE_KEYBOARD") return "keyboard";
    if (value == "_UiSettingInputType_UI_SETTING_INPUT_TYPE_CONTROLLER") return "controller";
    if (value == "_UiSettingInputType_UI_SETTING_INPUT_TYPE_TOUCHSCREEN") return "touchscreen";
    throw Error("INVALID_INPUT_TYPE");
}
} // namespace

Json onboarding_packet(Context& ctx) {
    using domain::rule_data::fields;
    if (ctx.request == "SetPlayerBornDataReq") {
        fields(ctx.in, {"avatar_id"}, {"nick_name"});
        Json args{{"avatarId", id(ctx.in, "avatar_id")}};
        if (ctx.in.contains("nick_name")) args["nickname"] = ctx.in.at("nick_name");
        ctx.change("onboarding.start", args);
        return Json::object();
    }
    if (ctx.request == "_UiSettingInputTypeNotify") {
        fields(ctx.in, {}, {"_input_type"});
        ctx.change("onboarding.input", {{"inputType", input_type(section(ctx.in, "_input_type"))}});
        return ctx.in;
    }
    if (ctx.request == "PushTipsReadFinishReq") {
        fields(ctx.in, {"push_tips_id"});
        ctx.change("onboarding.tutorial", {{"tutorialId", id(ctx.in, "push_tips_id")}});
        return ctx.in;
    }
    throw Error("UNKNOWN_REQUEST");
}
} // namespace io::xiaohua::protocol::handlers
