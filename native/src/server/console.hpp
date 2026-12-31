#pragma once

#include <io/xiaohua/assets/embedded.hpp>
#include <httplib.h>

namespace io::xiaohua::server {

inline bool serve_console(const httplib::Request& request, httplib::Response& response) {
    if (request.method != "GET") return false;
    std::string_view content;
    const char* type;
    if (request.path == "/console" || request.path == "/console/") {
        content = assets::console_html();
        type = "text/html; charset=utf-8";
    } else if (request.path == "/console/app.js") {
        content = assets::console_js();
        type = "text/javascript; charset=utf-8";
    } else if (request.path == "/console/style.css") {
        content = assets::console_css();
        type = "text/css; charset=utf-8";
    } else return false;
    response.headers.erase("Content-Security-Policy");
    response.set_header("Content-Security-Policy", "default-src 'none'; script-src 'self'; style-src 'self'; "
                        "connect-src 'self'; object-src 'none'; frame-ancestors 'none'; base-uri 'none'; form-action 'none'");
    response.set_header("Cross-Origin-Resource-Policy", "same-origin");
    response.set_header("Cross-Origin-Opener-Policy", "same-origin");
    response.set_header("Permissions-Policy", "camera=(), microphone=(), geolocation=()");
    response.set_content(content.data(), content.size(), type);
    response.status = 200;
    return true;
}
} // namespace io::xiaohua::server
