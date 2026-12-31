#pragma once

#include "detail.hpp"

#include <algorithm>
#include <cerrno>
#include <stdexcept>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <sddl.h>
#include <openssl/rand.h>
#else
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace io::xiaohua::configuration::detail {

enum class Publish { created, exists, failed };

#ifdef _WIN32
using Stamp = BY_HANDLE_FILE_INFORMATION;

inline bool snapshot(const fs::path& target, Stamp& before) {
    auto handle = ::CreateFileW(target.c_str(), FILE_READ_ATTRIBUTES,
                                FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
                                FILE_ATTRIBUTE_NORMAL, nullptr);
    if (handle == INVALID_HANDLE_VALUE) return false;
    bool ok = ::GetFileInformationByHandle(handle, &before) != 0;
    ::CloseHandle(handle);
    return ok && !(before.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY);
}

class StagedFile {
    fs::path path_;
    HANDLE handle_ = INVALID_HANDLE_VALUE;

public:
    explicit StagedFile(const fs::path& target) {
        unsigned char entropy[16]{};
        if (RAND_bytes(entropy, sizeof entropy) != 1) throw std::runtime_error("Cannot stage configuration");
        std::wstring name = L".astaps-";
        for (auto byte : entropy) {
            name += L"0123456789abcdef"[byte >> 4];
            name += L"0123456789abcdef"[byte & 15];
        }
        path_ = target.parent_path() / name;

        // Protected DACL grants full access only to the owner and SYSTEM.
        PSECURITY_DESCRIPTOR acl = nullptr;
        if (!::ConvertStringSecurityDescriptorToSecurityDescriptorW(
                L"D:P(A;;FA;;;OW)(A;;FA;;;SY)", SDDL_REVISION_1, &acl, nullptr)) {
            throw std::runtime_error("Cannot secure configuration");
        }
        SECURITY_ATTRIBUTES security{sizeof(SECURITY_ATTRIBUTES), acl, FALSE};
        handle_ = ::CreateFileW(path_.c_str(), GENERIC_WRITE, 0, &security, CREATE_NEW,
                                FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
        ::LocalFree(acl);
        if (handle_ == INVALID_HANDLE_VALUE) throw std::runtime_error("Cannot stage configuration");
    }

    StagedFile(const StagedFile&) = delete;
    StagedFile& operator=(const StagedFile&) = delete;

    ~StagedFile() {
        if (handle_ != INVALID_HANDLE_VALUE) ::CloseHandle(handle_);
        if (!path_.empty()) ::DeleteFileW(path_.c_str());
    }

    bool write(std::string_view data, const Stamp* = nullptr) {
        while (!data.empty()) {
            DWORD n = 0;
            const auto amount = static_cast<DWORD>(std::min<std::size_t>(data.size(), 65536));
            if (!::WriteFile(handle_, data.data(), amount, &n, nullptr) || !n) return false;
            data.remove_prefix(n);
        }
        if (!::FlushFileBuffers(handle_)) return false;
        auto closed = ::CloseHandle(handle_);
        handle_ = INVALID_HANDLE_VALUE;
        return closed != FALSE;
    }

    Publish publish(const fs::path& target) {
        if (::MoveFileExW(path_.c_str(), target.c_str(), MOVEFILE_WRITE_THROUGH)) {
            path_.clear();
            return Publish::created;
        }
        auto code = ::GetLastError();
        return code == ERROR_FILE_EXISTS || code == ERROR_ALREADY_EXISTS ? Publish::exists : Publish::failed;
    }

    void replace(const fs::path& target, const Stamp& before) {
        Stamp now{};
        if (!snapshot(target, now) || before.dwVolumeSerialNumber != now.dwVolumeSerialNumber
            || before.nFileIndexHigh != now.nFileIndexHigh || before.nFileIndexLow != now.nFileIndexLow
            || ::CompareFileTime(&before.ftLastWriteTime, &now.ftLastWriteTime) != 0
            || (::GetFileAttributesW(target.c_str()) & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_READONLY))) {
            return;
        }
        if (::ReplaceFileW(target.c_str(), path_.c_str(), nullptr, 0, nullptr, nullptr)) path_.clear();
    }
};

#else
using Stamp = struct stat;

inline bool snapshot(const fs::path& target, Stamp& before) {
    return ::stat(target.c_str(), &before) == 0 && S_ISREG(before.st_mode);
}

// Stage beside the destination. link(2) gives atomic, no-replace publication,
// including across processes racing to initialize the same server.
class StagedFile {
    std::string path_;
    int descriptor_;

public:
    explicit StagedFile(const fs::path& target)
        : path_((target.parent_path() / ".astaps-XXXXXX").string()), descriptor_(::mkstemp(path_.data())) {
        if (descriptor_ < 0) throw std::runtime_error("Cannot stage configuration");
    }

    StagedFile(const StagedFile&) = delete;
    StagedFile& operator=(const StagedFile&) = delete;

    ~StagedFile() {
        if (descriptor_ >= 0) ::close(descriptor_);
        if (!path_.empty()) ::unlink(path_.c_str());
    }

    bool write(std::string_view data, const Stamp* original = nullptr) {
        while (!data.empty()) {
            auto n = ::write(descriptor_, data.data(), data.size());
            if (n < 0 && errno == EINTR) continue;
            if (n <= 0) return false;
            data.remove_prefix(static_cast<std::size_t>(n));
        }
        auto mode = original ? original->st_mode & 0777u : 0600u;
        if (::fchmod(descriptor_, mode) != 0 || ::fsync(descriptor_) != 0) return false;
        auto result = ::close(descriptor_);
        descriptor_ = -1;
        return result == 0;
    }

    Publish publish(const fs::path& target) {
        if (::link(path_.c_str(), target.c_str()) == 0) return Publish::created;
        return errno == EEXIST ? Publish::exists : Publish::failed;
    }

    void replace(const fs::path& target, const Stamp& before) {
        Stamp now{};
        if (!snapshot(target, now) || before.st_dev != now.st_dev || before.st_ino != now.st_ino
            || before.st_size != now.st_size || before.st_mode != now.st_mode || !(now.st_mode & 0222)
            || ::access(target.c_str(), W_OK) != 0 || before.st_mtime != now.st_mtime) return;
#ifdef __APPLE__
        if (before.st_mtimespec.tv_nsec != now.st_mtimespec.tv_nsec) return;
#else
        if (before.st_mtim.tv_nsec != now.st_mtim.tv_nsec) return;
#endif
        if (::rename(path_.c_str(), target.c_str()) == 0) path_.clear();
    }
};
#endif

} // namespace io::xiaohua::configuration::detail
