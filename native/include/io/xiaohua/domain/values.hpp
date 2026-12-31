#pragma once

#include <nlohmann/json.hpp>
#include <charconv>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <string>
#include <string_view>

namespace io::xiaohua::domain {
using Json = nlohmann::json;

// Only stable, application-defined codes may cross the public API boundary.
class Error : public std::runtime_error {
public:
    explicit Error(const char* code) : std::runtime_error(code) {}
};

inline std::int64_t number(const Json& value, std::int64_t minimum = 0,
                           std::int64_t maximum = std::numeric_limits<std::int32_t>::max()) {
    if (!value.is_number_integer() ||
        (value.is_number_unsigned() && value.get<std::uint64_t>() > std::uint64_t(INT64_MAX))) {
        throw Error("INVALID_NUMBER");
    }
    const auto result = value.get<std::int64_t>();
    if (result < minimum || result > maximum) throw Error("OUT_OF_RANGE");
    return result;
}

inline std::int32_t positive(const Json& value) {
    return static_cast<std::int32_t>(number(value, 1));
}

inline std::int32_t identifier(std::string_view text) {
    std::int32_t result{};
    auto [ptr, ec] = std::from_chars(text.data(), text.data() + text.size(), result);
    if (ec != std::errc{} || ptr != text.data() + text.size() || result < 1 || text.front() == '0') {
        throw Error("INVALID_ID");
    }
    return result;
}

// Text entering the domain must be valid UTF-8. The JSON parser checked the byte
// sequence. Count code points rather than bytes for international names.
inline std::string text(const Json& value, std::size_t maximum, bool allow_empty = false) {
    if (!value.is_string()) throw Error("INVALID_TEXT");
    const auto& input = value.get_ref<const std::string&>();
    std::size_t points = 0;
    bool nonspace = false;
    for (unsigned char c : input) {
        if (c < 32 || c == 127) throw Error("INVALID_TEXT");
        if ((c & 0xc0) != 0x80 && ++points > maximum) throw Error("TEXT_TOO_LONG");
        nonspace |= c != ' ';
    }
    if (!allow_empty && !nonspace) throw Error("EMPTY_TEXT");
    return input;
}
} // namespace io::xiaohua::domain
