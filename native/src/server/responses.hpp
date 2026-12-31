#pragma once
#include "node.hpp"

namespace io::xiaohua::server {
inline void respond(Response& out, const Json& body, int status = 200) {
    out.status = status;
    out.set_content(body.dump(), "application/json; charset=utf-8");
}
inline void error(Response& out, int status, std::string_view code) {
    respond(out, {{"retcode", -1}, {"error", code}}, status);
}
inline void success(Response& out, Json data, int status = 200) {
    Json envelope = {{"retcode", 0}};
    envelope["data"] = std::move(data);
    respond(out, envelope, status);
}
} // namespace io::xiaohua::server
