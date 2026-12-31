#include <io/xiaohua/support/json.hpp>
#include <array>
#include <fstream>
#include <set>
#include <stdexcept>

namespace io::xiaohua::support {
using json = nlohmann::json;

json document(std::string_view bytes, std::size_t limit, int max_depth) {
    if (bytes.empty() || bytes.size() > limit || bytes.find('\0') != bytes.npos) {
        throw std::invalid_argument("invalid document length");
    }
    std::vector<std::set<std::string, std::less<>>> keys;
    auto result = json::parse(bytes, [&](int depth, json::parse_event_t type, json& data) {
        if (depth > max_depth) throw std::invalid_argument("document too deep");
        if (type == json::parse_event_t::object_start) keys.emplace_back();
        if (type == json::parse_event_t::key && !keys.back().emplace(data.get<std::string>()).second) {
            throw std::invalid_argument("duplicate field");
        }
        if (type == json::parse_event_t::object_end) keys.pop_back();
        return true;
    });
    if (!result.is_object()) throw std::invalid_argument("expected a JSON object");
    return result;
}

std::string read_bounded(std::istream& stream, std::size_t limit) {
    std::string data;
    std::array<char, 8192> block{};
    while (stream) {
        stream.read(block.data(), block.size());
        const auto n = static_cast<std::size_t>(stream.gcount());
        if (n > limit - data.size()) throw std::invalid_argument("oversize input");
        data.append(block.data(), n);
    }
    if (!stream.eof() || stream.bad()) throw std::runtime_error("input read failed");
    return data;
}

json read_file(const std::filesystem::path& path, std::size_t limit) {
    if (!std::filesystem::is_regular_file(path)) throw std::invalid_argument("missing data file");
    std::ifstream stream(path, std::ios::binary);
    return document(read_bounded(stream, limit), limit);
}
} // namespace io::xiaohua::support
