#include "detail.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <map>
#include <memory>

#include <archive.h>
#include <archive_entry.h>
#ifdef _WIN32
#include <io.h>
#else
#include <locale.h>
#include <unistd.h>
#endif

namespace io::xiaohua::configuration {
namespace {

namespace fs = std::filesystem;
constexpr std::array<std::string_view, 4> directories{"BinOutput", "ExcelBinOutput", "Server", "ScriptSceneData"};
using Layout = std::array<bool, directories.size()>;

#ifndef _WIN32
// libarchive converts UTF-8 ZIP names to the caller's current locale. In the
// default "C" locale even an unrelated Chinese filename can fail the scan.
// Change LC_CTYPE for this thread only and restore it when the reader closes.
class ZipLocale {
    locale_t locale_ = nullptr;
    locale_t previous_ = nullptr;

public:
    ZipLocale() {
        locale_ = ::newlocale(LC_CTYPE_MASK, "C.UTF-8", nullptr);
        if (!locale_) locale_ = ::newlocale(LC_CTYPE_MASK, "en_US.UTF-8", nullptr);
        if (locale_) previous_ = ::uselocale(locale_);
    }

    ZipLocale(const ZipLocale&) = delete;
    ZipLocale& operator=(const ZipLocale&) = delete;

    ~ZipLocale() {
        if (previous_) ::uselocale(previous_);
        if (locale_) ::freelocale(locale_);
    }
};
#endif

std::optional<Layout> zip_layout(const fs::path& path) {
    std::error_code ec;
    if (!fs::is_regular_file(path, ec)) return std::nullopt;

    // Use only the ZIP central directory. No extraction or decompression, even
    // for a compressed payload whose uncompressed size exceeds available RAM.
#ifndef _WIN32
    ZipLocale locale;
#endif
    std::unique_ptr<archive, decltype(&archive_read_free)> reader(archive_read_new(), archive_read_free);
    if (!reader || archive_read_support_format_zip_seekable(reader.get()) != ARCHIVE_OK) return std::nullopt;
#ifdef _WIN32
    if (archive_read_open_filename_w(reader.get(), path.c_str(), 16384) != ARCHIVE_OK) return std::nullopt;
#else
    if (archive_read_open_filename(reader.get(), path.c_str(), 16384) != ARCHIVE_OK) return std::nullopt;
#endif

    std::map<std::string, Layout> layouts;
    const Layout* selected = nullptr;
    archive_entry* entry = nullptr;
    int status = ARCHIVE_OK;
    while ((status = archive_read_next_header(reader.get(), &entry)) == ARCHIVE_OK) {
        const char* name = archive_entry_pathname(entry);
        if (!name) return std::nullopt;
        const std::string_view member(name);
        if (member.starts_with('/') || member.starts_with("../") || member.find("/../") != member.npos
            || member.ends_with("/..")) return std::nullopt;

        // ZIP writers commonly omit explicit parent directory entries. Match
        // ExcelBinOutput at root or inside at most two wrapper directories.
        std::size_t offset = 0;
        for (int depth = 0; depth < 3 && offset < member.size(); ++depth) {
            auto end = member.find('/', offset);
            if (end == member.npos && archive_entry_filetype(entry) != AE_IFDIR) break;
            auto part = member.substr(offset, end - offset);
            auto found = std::find(directories.begin(), directories.end(), part);
            if (found != directories.end()) {
                auto& layout = layouts[std::string(member.substr(0, offset))];
                layout[static_cast<std::size_t>(found - directories.begin())] = true;
                if (!selected && part == "ExcelBinOutput") selected = &layout;
            }
            if (end == member.npos) break;
            offset = end + 1;
        }
        if (archive_read_data_skip(reader.get()) != ARCHIVE_OK) return std::nullopt;
    }
    if (status != ARCHIVE_EOF || !selected) return std::nullopt;
    return *selected;
}

std::optional<Layout> resource_layout(const fs::path& path) {
    if (path.native().find('\0') != std::string::npos) return std::nullopt;
    auto extension = path.extension().string();
    for (auto& ch : extension) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    if (extension == ".zip") return zip_layout(path);

    Layout layout{};
    for (std::size_t i = 0; i < directories.size(); ++i) {
        auto dir = path / directories[i];
        std::error_code ec;
        if (!fs::is_directory(dir, ec)) continue;
#ifdef _WIN32
        layout[i] = ::_waccess(dir.c_str(), 4) == 0;
#else
        layout[i] = ::access(dir.c_str(), R_OK) == 0;
#endif
    }
    return layout;
}

} // namespace

nlohmann::json inspect_resources(const std::filesystem::path& path) {
    auto layout = resource_layout(path);
    auto findings = nlohmann::json::array();
    auto issue = [&](const char* severity, const char* code, const std::string& message) {
        findings.push_back({{"severity", severity}, {"field", "folderStructure.resources"},
                            {"code", code}, {"message", message}});
    };
    if (!layout) {
        issue("ERROR", "RESOURCES_INVALID", "Check the directory or ZIP archive and its layout.");
    } else {
        for (std::size_t i = 0; i < directories.size(); ++i) {
            if ((*layout)[i]) continue;
            auto name = std::string(directories[i]);
            if (i < 2) issue("ERROR", "RESOURCES_REQUIRED", "Missing or unreadable directory " + name + ".");
            else issue("WARNING", "RESOURCES_OPTIONAL", "Optional directory unavailable " + name + ".");
        }
    }
    return {{"ok", layout && (*layout)[0] && (*layout)[1]}, {"findings", std::move(findings)}};
}

} // namespace io::xiaohua::configuration
