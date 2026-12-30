// SPDX-FileCopyrightText: BANANAPIE LIMITED
// SPDX-License-Identifier: MIT
// See LICENSES/MIT.txt for the full license text.

#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>

#include "misc.h"

int main() {
    namespace fs = std::filesystem;
    const auto root = fs::temp_directory_path() /
        ("cici-remove-file-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    if (!fs::create_directory(root)) {
        return 1;
    }
    const auto file = root / u8"测试.txt";
    unsigned long error = 0;
    auto rejectsDirectory = [&]() {
        return !FileSystemOp::removeFile(root, &error) && error != 0 && fs::is_directory(root);
    };
    bool ok = rejectsDirectory();
    std::ofstream(file) << "test";
    ok = ok && fs::is_regular_file(file) && rejectsDirectory();
    std::error_code ec;
    const auto link = root / "link";
    fs::create_symlink(file, link, ec);
    if (!ec) {
        ok = ok && FileSystemOp::removeFile(link) && !fs::is_symlink(link) && fs::exists(file);
    }
    ok = ok && FileSystemOp::removeFile(file, &error) && error == 0 && !fs::exists(file);
    error = 1;
    ok = ok && FileSystemOp::removeFile(file, &error) && error == 0;
    fs::remove_all(root);
    if (!ok) {
        std::cerr << "removeFile must reject directories and allow repeated file deletion\n";
        return 1;
    }
    return 0;
}
