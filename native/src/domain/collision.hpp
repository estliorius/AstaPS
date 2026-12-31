#pragma once
#include <io/xiaohua/domain/rule_data.hpp>

#include <algorithm>
#include <array>
#include <vector>

namespace io::xiaohua::domain::collision {
using Point = std::array<std::int64_t, 3>;
inline constexpr std::int64_t max_coordinate = 1'000'000;

inline Point point(const Json& position) {
    if (!position.is_array() || position.size() != 3) throw Error("INVALID_POSITION");
    Point result{};
    for (std::size_t i = 0; i < 3; ++i) result[i] = number(position.at(i), -max_coordinate, max_coordinate);
    return result;
}

inline std::int64_t square(std::int64_t v) { return v * v; }
inline std::int64_t distance_squared(const Point& a, const Point& b) {
    return square(a[0] - b[0]) + square(a[1] - b[1]) + square(a[2] - b[2]);
}

struct Box {
    Point low, high;

    bool intersects(const Point& from, const Point& to) const {
        // Intersect the segment's parameter interval [0,1] with each closed
        // axis slab. Denominators stay positive. All products are <= 4e12.
        struct Fraction {
            std::int64_t n, d;
            bool operator<(const Fraction& other) const { return n * other.d < other.n * d; }
        };
        Fraction enter{0, 1}, leave{1, 1};
        for (std::size_t axis = 0; axis < 3; ++axis) {
            const auto start = from[axis];
            const auto delta = to[axis] - start;
            if (delta == 0) {
                if (start < low[axis] || start > high[axis]) return false;
                continue;
            }
            const Fraction first = delta > 0 ? Fraction{low[axis] - start, delta} : Fraction{start - high[axis], -delta};
            const Fraction last = delta > 0 ? Fraction{high[axis] - start, delta} : Fraction{start - low[axis], -delta};
            enter = std::max(enter, first);
            leave = std::min(leave, last);
            if (leave < enter) return false;
        }
        return true; // Touching a corner or a single point also blocks movement.
    }
};

class Obstacles {
public:
    explicit Obstacles(const Json& scene) {
        if (!scene.contains("obstacles")) return;
        const auto& list = scene.at("obstacles");
        if (!list.is_array() || list.size() > 32) throw Error("INVALID_OBSTACLES");
        for (const auto& item : list) {
            rule_data::fields(item, {"min", "max"});
            const Box box{point(item.at("min")), point(item.at("max"))};
            for (std::size_t i = 0; i < 3; ++i) {
                if (box.low[i] > box.high[i]) throw Error("INVALID_OBSTACLES");
            }
            boxes_.push_back(box);
        }
    }

    const std::vector<Box>& boxes() const { return boxes_; }

    bool blocked(const Point& from, const Point& to) const {
        return std::any_of(boxes_.begin(), boxes_.end(), [&](const auto& b) { return b.intersects(from, to); });
    }

    void require_free(const Json& position) const {
        const auto p = point(position);
        if (blocked(p, p)) throw Error("SCENE_OBSTRUCTED");
    }

private:
    std::vector<Box> boxes_;
};
} // namespace io::xiaohua::domain::collision
