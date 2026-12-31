// SPDX-FileCopyrightText: BANANAPIE LIMITED
// SPDX-License-Identifier: MIT
// See LICENSES/MIT.txt for the full license text.

#pragma once

#include <cstdint>
#include <filesystem>
#include <system_error>

namespace cici {

// Non-blocking exclusive lock on a dedicated sidecar file. Never pass a data file.
class ScopedFileLock {
public:
    ScopedFileLock() = default;
    ~ScopedFileLock();
    ScopedFileLock(const ScopedFileLock&) = delete;
    ScopedFileLock& operator=(const ScopedFileLock&) = delete;

    bool tryAcquire(const std::filesystem::path& path);

private:
    std::filesystem::path path_;
#if CICI_OS_MACOS
    int fd_ = -1;
#elif CICI_OS_WINDOWS
    void* handle_ = nullptr;
#else
#error "Unsupported platform"
#endif
};

// Only writeAt may run concurrently, and only for non-overlapping ranges.
class RandomAccessFile {
public:
    RandomAccessFile() = default;
    ~RandomAccessFile();
    RandomAccessFile(const RandomAccessFile&) = delete;
    RandomAccessFile& operator=(const RandomAccessFile&) = delete;

    enum class Mode { CreateOrTruncate, OpenExisting };
    std::error_code open(const std::filesystem::path& path, Mode mode);
    std::error_code resize(int64_t size);
    std::error_code writeAt(int64_t offset, const void* data, size_t size);
    std::error_code flush();
    std::error_code close();

private:
#if CICI_OS_MACOS
    int fd_ = -1;
#elif CICI_OS_WINDOWS
    void* handle_ = nullptr;
#else
#error "Unsupported platform"
#endif
};

}  // namespace cici
