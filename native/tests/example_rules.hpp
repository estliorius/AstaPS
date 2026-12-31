#pragma once
#include <io/xiaohua/domain/values.hpp>

#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <source_location>

namespace io::xiaohua::testing {
using domain::Json;
using std::string_view;
inline const Json empty = Json::object();

inline void require(bool ok, std::source_location at = std::source_location::current()) {
    if (!ok) throw std::runtime_error(std::string(at.file_name()) + ":" + std::to_string(at.line()));
}

inline Json examples(std::initializer_list<const char*> files) {
    Json data = empty;
    for (auto file : files) {
        std::ifstream stream(std::filesystem::path(__FILE__).parent_path().parent_path() / "examples" / file);
        require(stream.good());
        data.update(Json::parse(stream));
    }
    return data;
}

} // namespace io::xiaohua::testing
