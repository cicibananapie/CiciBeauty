// SPDX-FileCopyrightText: BANANAPIE LIMITED
// SPDX-License-Identifier: MIT
// See LICENSES/MIT.txt for the full license text.

#include "fileio.h"

#include <chrono>
#include <fstream>
#include <iostream>
#include <thread>

namespace {

bool testLock(const std::filesystem::path& path) {
    cici::ScopedFileLock contender;
    {
        cici::ScopedFileLock owner;
        if (!owner.tryAcquire(path) || contender.tryAcquire(path)) {
            return false;
        }
    }
    return !std::filesystem::exists(path) && contender.tryAcquire(path);
}

bool testWrites(const std::filesystem::path& path) {
    using Mode = cici::RandomAccessFile::Mode;
    cici::RandomAccessFile file;
    if (!file.open(path, Mode::OpenExisting) || std::filesystem::exists(path) ||
        file.open(path, Mode::CreateOrTruncate) || file.resize(8)) {
        return false;
    }
    if (!file.resize(-1) || !file.writeAt(-1, "a", 1) || !file.writeAt(INT64_MAX, "a", 1)) {
        return false;
    }
    std::error_code first, second;
    std::thread left([&] { first = file.writeAt(0, "abcd", 4); });
    std::thread right([&] { second = file.writeAt(4, "efgh", 4); });
    left.join();
    right.join();
    if (first || second || file.flush() || file.close() ||
        file.open(path, Mode::OpenExisting) || file.writeAt(2, "XY", 2) || file.close()) {
        return false;
    }
    {
        std::ifstream input(path, std::ios::binary);
        std::string result;
        if (!std::getline(input, result) || result != "abXYefgh") {
            return false;
        }
    }
    return !file.open(path, Mode::CreateOrTruncate) && !file.close() && std::filesystem::file_size(path) == 0;
}

}  // namespace

int main() {
    namespace fs = std::filesystem;
    const auto root = fs::temp_directory_path() /
        ("cici-fileio-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    if (!fs::create_directory(root)) {
        return 1;
    }
    const bool ok = testLock(root / "test.lock") && testWrites(root / u8"测试.bin");
    fs::remove_all(root);
    if (!ok) {
        std::cerr << "File locking or positional write failed\n";
        return 1;
    }
    return 0;
}
