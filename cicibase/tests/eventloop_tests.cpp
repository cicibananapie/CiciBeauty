// SPDX-FileCopyrightText: BANANAPIE LIMITED
// SPDX-License-Identifier: MIT
// See LICENSES/MIT.txt for the full license text.

#include "eventloop.h"
#include "cicibase.h"
#include "gcd.h"

#include <chrono>
#include <thread>

int main() {
    if (!initCiciBase()) {
        return 1;
    }
    EventLoop early;
    early.quit(7);
    early.quit(0);
    if (early.run() != 7) {
        return 2;
    }

    EventLoop callbacks;
    std::thread sender([&] {
        asyncRunUI([&] {
            if (!isMainThread()) {
                callbacks.quit(-1);
                return;
            }
            asyncRunUILater([&] { callbacks.quit(isMainThread() ? 42 : -1); }, 10);
        });
    });
    const int result = callbacks.run();
    sender.join();
    if (result != 42) {
        return 3;
    }

    EventLoop worker;
    std::thread closer([&] {
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
        worker.quit(-2);
    });
    const int code = worker.run();
    closer.join();
    if (code != -2) {
        return 4;
    }

    EventLoop interruptible;
    std::atomic<bool> interrupted{false};
    std::thread signal([&] {
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
        interrupted.store(true);
    });
    const int interruptedCode = interruptible.run(&interrupted);
    signal.join();
    return interruptedCode;
}
