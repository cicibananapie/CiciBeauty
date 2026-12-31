// SPDX-FileCopyrightText: BANANAPIE LIMITED
// SPDX-License-Identifier: MIT
// See LICENSES/MIT.txt for the full license text.

#include "ipcworker.h"

#include "cicibase.h"

IPCWorker::IPCWorker(const std::u8string& key, EventLoop& loop)
    : loop_(loop), ipc_(key.c_str()) {
    makesureMainThread();
}

IPCWorker::~IPCWorker() {
    stop();
}

void IPCWorker::start() {
    makesureMainThread();
    if (!lifetime_ || state_ != State::Stopped) {
        return;
    }
    state_ = State::Connecting;
    thread_ = std::thread(&IPCWorker::runWorker, this);
    ipc_.addCallback(this);
    ipc_.start();
    asyncRunUILater([this, lifetime = std::weak_ptr<int>(lifetime_)] {
        if (!lifetime.expired() && state_ == State::Connecting) {
            loop_.quit(1);
        }
    }, 30000);
}

void IPCWorker::stop(Task cleanup) {
    makesureMainThread();
    if (state_ == State::Stopped || state_ == State::Stopping) {
        return;
    }
    ipc_.removeCallback(this);
    {
        std::lock_guard lock(mutex_);
        state_ = State::Stopping;
        cleanup_ = std::move(cleanup);
        lifetime_.reset();
    }
    pending_.notify_one();
    thread_.join();
    tasks_.clear();
    ipc_.stop();
    state_ = State::Stopped;
}

void IPCWorker::onConnected() {
    {
        std::lock_guard lock(mutex_);
        state_ = State::Connected;
    }
    onReady();
}

void IPCWorker::onClosed() {
    loop_.quit();
}

void IPCWorker::onIPCMsg(const BinaryStream& raw) {
    if (state_ == State::Connected) {
        onMessage(raw);
    }
}

bool IPCWorker::postMsg(const IPCMessage& message) {
    if (!ipc_.postMsg(message)) {
        loop_.quit(1);
        return false;
    }
    return true;
}

bool IPCWorker::runOnWorker(Task task, Task onFinished) {
    makesureMainThread();
    if (state_ != State::Connected || !task) {
        return false;
    }
    {
        std::lock_guard lock(mutex_);
        tasks_.push_back({std::move(task), std::move(onFinished)});
    }
    pending_.notify_one();
    return true;
}

void IPCWorker::runWorker() {
    for (;;) {
        WorkItem item;
        std::weak_ptr<int> lifetime;
        {
            std::unique_lock lock(mutex_);
            pending_.wait(lock, [this] { return state_ == State::Stopping || !tasks_.empty(); });
            if (state_ == State::Stopping) {
                break;
            }
            item = std::move(tasks_.front());
            tasks_.pop_front();
            lifetime = lifetime_;
        }
        item.task();
        if (item.onFinished) {
            asyncRunUI([lifetime, done = std::move(item.onFinished)] {
                if (!lifetime.expired()) {
                    done();
                }
            });
        }
    }
    if (cleanup_) {
        cleanup_();
    }
}
