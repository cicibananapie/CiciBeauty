// SPDX-FileCopyrightText: BANANAPIE LIMITED
// SPDX-License-Identifier: MIT
// See LICENSES/MIT.txt for the full license text.

#include "fileio.h"

#include <algorithm>
#include <cerrno>
#include <utility>

#if CICI_OS_MACOS
#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>
#elif CICI_OS_WINDOWS
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#error "Unsupported platform"
#endif

namespace cici {

ScopedFileLock::~ScopedFileLock() {
#if CICI_OS_MACOS
    if (fd_ >= 0) {
        ::unlink(path_.c_str());
        ::close(fd_);
    }
#elif CICI_OS_WINDOWS
    if (handle_) {
        ::CloseHandle(handle_);
        ::DeleteFileW(path_.c_str());
    }
#else
#error "Unsupported platform"
#endif
}

bool ScopedFileLock::tryAcquire(const std::filesystem::path& path) {
#if CICI_OS_MACOS
    if (fd_ >= 0) {
        return false;
    }
    path_ = path;
    for (int attempt = 0; attempt < 4; ++attempt) {
        const int fd = ::open(path.c_str(), O_CREAT | O_RDWR | O_CLOEXEC | O_NOFOLLOW, 0600);
        if (fd < 0) {
            return false;
        }
        if (::flock(fd, LOCK_EX | LOCK_NB) != 0) {
            ::close(fd);
            return false;
        }
        // The previous owner may have unlinked the file between open and flock.
        struct stat held{}, current{};
        if (::fstat(fd, &held) == 0 && ::stat(path.c_str(), &current) == 0 &&
            held.st_dev == current.st_dev && held.st_ino == current.st_ino) {
            fd_ = fd;
            return true;
        }
        ::close(fd);
    }
    return false;
#elif CICI_OS_WINDOWS
    if (handle_) {
        return false;
    }
    path_ = path;
    // Deny all sharing, including deletion while another owner holds the lock.
    HANDLE h = ::CreateFileW(path.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr,
                             OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        return false;
    }
    handle_ = h;
    return true;
#else
#error "Unsupported platform"
#endif
}

RandomAccessFile::~RandomAccessFile() {
    close();
}

std::error_code RandomAccessFile::open(const std::filesystem::path& path, Mode mode) {
    if (auto ec = close()) {
        return ec;
    }
    const bool create = mode == Mode::CreateOrTruncate;
#if CICI_OS_MACOS
    fd_ = ::open(path.c_str(), O_RDWR | O_CLOEXEC | O_NOFOLLOW | (create ? O_CREAT | O_TRUNC : 0), 0644);
    if (fd_ < 0) {
        return {errno, std::generic_category()};
    }
#elif CICI_OS_WINDOWS
    HANDLE h = ::CreateFileW(path.c_str(), GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ, nullptr,
                             create ? CREATE_ALWAYS : OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        return {static_cast<int>(::GetLastError()), std::system_category()};
    }
    handle_ = h;
#else
#error "Unsupported platform"
#endif
    return {};
}

std::error_code RandomAccessFile::resize(int64_t size) {
    if (size < 0) {
        return std::make_error_code(std::errc::invalid_argument);
    }
#if CICI_OS_MACOS
    if (::ftruncate(fd_, size) != 0) {
        return {errno, std::generic_category()};
    }
#elif CICI_OS_WINDOWS
    LARGE_INTEGER length{};
    length.QuadPart = size;
    if (!::SetFilePointerEx(handle_, length, nullptr, FILE_BEGIN) || !::SetEndOfFile(handle_)) {
        return {static_cast<int>(::GetLastError()), std::system_category()};
    }
#else
#error "Unsupported platform"
#endif
    return {};
}

std::error_code RandomAccessFile::writeAt(int64_t offset, const void* data, size_t size) {
    if (offset < 0 || size > static_cast<uint64_t>(INT64_MAX - offset) || (!data && size)) {
        return std::make_error_code(std::errc::invalid_argument);
    }
    auto* bytes = static_cast<const uint8_t*>(data);
    while (size > 0) {
        const auto count = std::min<size_t>(size, 64 * 1024 * 1024);
#if CICI_OS_MACOS
        const ssize_t written = ::pwrite(fd_, bytes, count, offset);
        if (written < 0) {
            if (errno == EINTR) {
                continue;
            }
            return {errno, std::generic_category()};
        }
#elif CICI_OS_WINDOWS
        OVERLAPPED pos{};
        pos.Offset = static_cast<DWORD>(offset);
        pos.OffsetHigh = static_cast<DWORD>(offset >> 32);
        DWORD written = 0;
        if (!::WriteFile(handle_, bytes, static_cast<DWORD>(count), &written, &pos)) {
            return {static_cast<int>(::GetLastError()), std::system_category()};
        }
#else
#error "Unsupported platform"
#endif
        if (!written) {
            return std::make_error_code(std::errc::io_error);
        }
        offset += written;
        bytes += written;
        size -= written;
    }
    return {};
}

std::error_code RandomAccessFile::flush() {
#if CICI_OS_MACOS
    while (::fsync(fd_) != 0) {
        if (errno != EINTR) {
            return {errno, std::generic_category()};
        }
    }
#elif CICI_OS_WINDOWS
    if (!::FlushFileBuffers(handle_)) {
        return {static_cast<int>(::GetLastError()), std::system_category()};
    }
#else
#error "Unsupported platform"
#endif
    return {};
}

std::error_code RandomAccessFile::close() {
#if CICI_OS_MACOS
    if (fd_ >= 0 && ::close(std::exchange(fd_, -1)) != 0) {
        return {errno, std::generic_category()};
    }
#elif CICI_OS_WINDOWS
    if (handle_ && !::CloseHandle(std::exchange(handle_, nullptr))) {
        return {static_cast<int>(::GetLastError()), std::system_category()};
    }
#else
#error "Unsupported platform"
#endif
    return {};
}

}  // namespace cici
