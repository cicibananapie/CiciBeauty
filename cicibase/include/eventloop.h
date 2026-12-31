// SPDX-FileCopyrightText: BANANAPIE LIMITED
// SPDX-License-Identifier: MIT
// See LICENSES/MIT.txt for the full license text.

#pragma once

#include <atomic>
#include <cstdint>

// One loop per run. Initialize cicibase and run on the process main thread.
class EventLoop {
public:
    // Optional flag for signal handlers, which cannot call quit() directly.
    int run(const std::atomic<bool>* interrupted = nullptr);

    // May be called from any thread, including before run(). First exit code wins.
    void quit(int exitCode = 0);

private:
    static constexpr int64_t kRunning = INT64_MAX;
    std::atomic<int64_t> exitCode_{kRunning};
};
