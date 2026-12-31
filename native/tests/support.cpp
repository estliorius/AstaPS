#include <io/xiaohua/support/json.hpp>
#include <sstream>
#include <stdexcept>

using namespace io::xiaohua::support;

template<class F> void rejects(F f) {
    try { f(); } catch (const std::exception&) { return; }
    throw std::runtime_error("bad data accepted");
}

int main() {
    if (document(R"({"a":[{"id":1},{"id":2}]})").at("a").size() != 2) throw std::runtime_error("nested array lost");
    for (const auto* s : {R"({"a":1,"a":2})", R"({"x":{"y":1,"y":3}})", R"({"a":1,"\u0061":2})",
                          "[]", "null", "0", "{}", "{", "NaN"}) {
        rejects([&]{ document(s, std::string_view(s) == "{}" ? 1 : 1024); });
    }
    rejects([]{ document(std::string("{}\0",3)); });
    rejects([]{ document(std::string(56, '[') + std::string(56, ']')); });
    rejects([]{ std::istringstream s("one byte too many"); read_bounded(s, 16); });
    std::istringstream s(std::string(8192, 'a'));
    if (read_bounded(s,8192).size() != 8192) throw std::runtime_error("buffer boundary error");
}
