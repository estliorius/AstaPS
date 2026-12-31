#pragma once

#include <filesystem>
#ifndef _WIN32
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace io::xiaohua::storage {

// Metadata-only preflight. Runtime opens still enforce SQLite NOFOLLOW and
// exclusive creation, since a path may change after this observation.
inline bool private_location(const std::filesystem::path& path) {
    namespace fs = std::filesystem;
    if (path.empty() || !path.has_filename() || path == ":memory:" ||
        path.u8string().starts_with(u8"file:") ||
        path.native().find(fs::path::value_type{}) != fs::path::string_type::npos) return false;
    std::error_code ec;
    fs::path prefix;
    for (const auto& part : path.parent_path()) {
        prefix /= part;
        if (fs::is_symlink(prefix, ec) || ec) return false;
    }
    const auto parent = path.has_parent_path() ? path.parent_path() : fs::path(".");
    if (!fs::is_directory(parent, ec)) return false;
#ifndef _WIN32
    struct stat directory{};
    if (::stat(parent.c_str(), &directory) != 0 ||
        ((directory.st_mode & 0022) && !(directory.st_mode & S_ISVTX)) ||
        ::access(parent.c_str(), W_OK | X_OK) != 0) return false;
#endif
    const auto status = fs::symlink_status(path, ec);
    if (status.type() == fs::file_type::not_found) return true;
    if (!fs::is_regular_file(status)) return false;
#ifndef _WIN32
    struct stat file{};
    return ::lstat(path.c_str(), &file) == 0 && S_ISREG(file.st_mode) && file.st_uid == ::geteuid() &&
           file.st_nlink == 1 && !(file.st_mode & 0077) && ::access(path.c_str(), R_OK | W_OK) == 0;
#else
    return true;
#endif
}
} // namespace io::xiaohua::storage
