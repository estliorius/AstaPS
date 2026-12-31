#include <io/xiaohua/domain/markers.hpp>

#include <limits>
#include <source_location>

using namespace io::xiaohua::domain;

namespace {
void check(bool valid, std::source_location at = std::source_location::current()) {
    if (!valid) throw std::runtime_error("map marker check failed at line " + std::to_string(at.line()));
}

void reject(Json& state, std::string_view action, const Json& args, std::string_view expected) {
    auto before = state;
    try {
        markers::apply(state, action, args);
    } catch (const Error& failure) {
        check(failure.what() == expected && state == before);
        return;
    }
    throw std::runtime_error("expected rejection");
}

Json point(double x, int layer = 0) {
    return {{"sceneId", 1}, {"layerId", layer}, {"position", {x, 0, -1}}};
}
} // namespace

int main() {
    auto state = Json::object();
    check(!markers::apply(state, "unrelated", Json::object()));
    reject(state, "map.add", {{"mark", point(std::numeric_limits<double>::infinity())}}, "INVALID_POSITION");
    reject(state, "map.add", {{"mark", point(1000001)}}, "INVALID_POSITION");
    check(markers::apply(state, "map.add", {{"mark", point(-1.95)}}));
    reject(state, "map.add", {{"mark", point(-1.05)}}, "MARK_EXISTS");
    check(markers::apply(state, "map.add", {{"mark", point(-1, 2)}}));
    reject(state, "map.move", {{"from", point(-1)}, {"mark", point(-1, 2)}}, "MARK_EXISTS");
    check(markers::apply(state, "map.remove", {{"mark", point(-1.7)}}));
    for (int i = 1; i < 150; ++i) check(markers::apply(state, "map.add", {{"mark", point(i)}}));
    reject(state, "map.add", {{"mark", point(150)}}, "MAP_FULL");
    check(markers::apply(state, "map.move", {{"from", point(5)}, {"mark", point(12345)}}));
    check(state.at("markers").size() == 150);
}
