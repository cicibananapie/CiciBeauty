// SPDX-FileCopyrightText: BANANAPIE LIMITED
// SPDX-License-Identifier: MIT
// See LICENSES/MIT.txt for the full license text.

#include "cicibase.h"
#include "ipcworker.h"
#include "uuid.h"

#include <chrono>
#include <cstdio>
#include <semaphore>

namespace {

#define CHECK(condition) do { if (!(condition)) { \
    std::fprintf(stderr, "Line %d: %s\n", __LINE__, #condition); return loop.quit(1); \
} } while (false)

class TestWorker final : public IPCWorker {
public:
    TestWorker(const std::u8string& key, EventLoop& eventLoop, bool stopEarly)
        : IPCWorker(key, eventLoop), loop(eventLoop), stopEarly_(stopEarly) {
        start();
    }

    ~TestWorker() override {
        stop();
    }

private:
    void onMessage(const BinaryStream&) override {}

    void onReady() override {
        CHECK(isMainThread());
        CHECK(!runOnWorker({}));
        if (stopEarly_) {
            testStop();
            return;
        }

        CHECK(runOnWorker([this] {
            CHECK(!isMainThread());
            workerId_ = std::this_thread::get_id();
        }, [this] {
            CHECK(isMainThread() && ++completions_ == 1);
        }));
        CHECK(runOnWorker([this] {
            CHECK(workerId_ == std::this_thread::get_id());
            secondRan_.release();
        }, [this] {
            CHECK(isMainThread() && ++completions_ == 2);
            CHECK(runOnWorker([this] { loop.quit(); }));
        }));
        // Both tasks must run even while the main thread has not processed any completions.
        CHECK(secondRan_.try_acquire_for(std::chrono::seconds(3)));
        CHECK(completions_ == 0);
    }

    void testStop() {
        CHECK(runOnWorker([this] {
            workerId_ = std::this_thread::get_id();
            asyncRunUI([this] {
                bool cleaned = false;
                stop([&] {
                    CHECK(workerId_ == std::this_thread::get_id());
                    cleaned = true;
                });
                CHECK(cleaned && !runOnWorker([] {}));
                // A completion queued before join must be ignored after stop.
                asyncRunUI([this] { loop.quit(); });
            });
        }, [this] { loop.quit(2); }));
    }

    EventLoop& loop;
    bool stopEarly_;
    std::thread::id workerId_;
    std::binary_semaphore secondRan_{0};
    int completions_ = 0;
};

}  // namespace

int main() {
    if (!initCiciBase()) {
        return 1;
    }
    for (bool stopEarly : {false, true}) {
        EventLoop loop;
        const auto key = CiciUUID::generate();
        IPCServer parent(key.c_str());
        parent.start();
        TestWorker worker(key, loop, stopEarly);
        if (loop.run() != 0) {
            return 1;
        }
    }
    return 0;
}
