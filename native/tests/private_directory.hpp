#pragma once

#include <filesystem>
#ifndef _WIN32
#include <sys/stat.h>
#endif

namespace io::xiaohua::test {
inline bool create_private_directory(const std::filesystem::path& path) {
#ifdef _WIN32
    return std::filesystem::create_directory(path);
#else
    // Test files must not be exposed, even on hosts with a permissive umask.
    return ::mkdir(path.c_str(), 0700) == 0;
#endif
}
}
