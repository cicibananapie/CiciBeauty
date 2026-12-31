// SPDX-FileCopyrightText: BANANAPIE LIMITED
// SPDX-License-Identifier: MIT
// See LICENSES/MIT.txt for the full license text.

#include "eventloop.h"

#include "cicibase.h"
#include "gcd.h"

#if CICI_OS_MACOS
#include <CoreFoundation/CoreFoundation.h>
#elif CICI_OS_WINDOWS
#include <Windows.h>
#else
#error "Unsupported platform"
#endif

int EventLoop::run(const std::atomic<bool>* interrupted) {
    makesureMainThread();
    while (exitCode_.load() == kRunning) {
        if (interrupted && interrupted->load()) {
            return 0;
        }
#if CICI_OS_MACOS
        const auto result = CFRunLoopRunInMode(kCFRunLoopDefaultMode, interrupted ? 0.15 : 1.0e10, true);
        if (result == kCFRunLoopRunFinished || result == kCFRunLoopRunStopped) {
            return result == kCFRunLoopRunFinished ? -1 : 0;
        }
#elif CICI_OS_WINDOWS
        const auto wait = MsgWaitForMultipleObjectsEx(0, nullptr, interrupted ? 150 : INFINITE,
                                                      QS_ALLINPUT, MWMO_INPUTAVAILABLE);
        if (wait == WAIT_FAILED) {
            return -1;
        }
        MSG msg{};
        if (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT) {
                return static_cast<int>(msg.wParam);
            }
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
#endif
    }
    return static_cast<int>(exitCode_.load());
}

void EventLoop::quit(int exitCode) {
    auto expected = kRunning;
    if (exitCode_.compare_exchange_strong(expected, exitCode) && !isMainThread()) {
        // Wake the native message loop without capturing the EventLoop's lifetime.
        asyncRunUI([] {});
    }
}
