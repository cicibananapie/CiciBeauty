// SPDX-FileCopyrightText: BANANAPIE LIMITED
// SPDX-License-Identifier: MIT
// See LICENSES/MIT.txt for the full license text.

#include "cicibase.h"
#include "ipcworker.h"
#include "uuid.h"

#include <cstdio>

namespace {

#define CHECK(condition) do { if (!(condition)) { \
    std::fprintf(stderr, "Line %d: %s\n", __LINE__, #condition); return loop.quit(1); \
} } while (false)

struct Test {
    EventLoop loop;
    std::u8string key = CiciUUID::generate();
    IPCServer parent{key.c_str()};
    IPCWorker worker{key, loop};
    std::thread::id workerId;
    int sequence = 0;
    bool cleaned = false;

    void start(bool stopEarly) {
        parent.start();
        CHECK(!worker.runOnWorker([] {}));
        worker.start({}, [this, stopEarly] {
            if (stopEarly) {
                stopWithPendingWork();
                return;
            }
            CHECK(isMainThread());
            CHECK(worker.tryRunOnWorker([this] {
                CHECK(!isMainThread());
                workerId = std::this_thread::get_id();
                ++sequence;
            }, [this] {
                CHECK(isMainThread() && sequence == 1);
                // The completion may immediately submit another exclusive task.
                CHECK(worker.tryRunOnWorker([this] { ++sequence; }));
                CHECK(worker.runOnWorker([this] {
                    CHECK(workerId == std::this_thread::get_id() && sequence == 2);
                    loop.quit();
                }));
            }));
            CHECK(!worker.tryRunOnWorker([] {}));
        });
    }

    void stopWithPendingWork() {
        CHECK(worker.tryRunOnWorker([this] {
            workerId = std::this_thread::get_id();
            asyncRunUI([this] {
                CHECK(!worker.tryRunOnWorker([] {}));
                CHECK(worker.runOnWorker([this] { loop.quit(2); }));
                worker.stop([this] {
                    CHECK(workerId == std::this_thread::get_id());
                    cleaned = true;
                });
                CHECK(cleaned && !worker.runOnWorker([] {}));
                loop.quit();
            });
        }, [this] { loop.quit(3); }));
    }
};

}  // namespace

int main() {
    if (!initCiciBase()) {
        return 1;
    }
    for (bool stopEarly : {false, true}) {
        Test test;
        test.start(stopEarly);
        if (test.loop.run() != 0) {
            return 1;
        }
    }
    return 0;
}
