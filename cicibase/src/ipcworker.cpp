// SPDX-FileCopyrightText: BANANAPIE LIMITED
// SPDX-License-Identifier: MIT
// See LICENSES/MIT.txt for the full license text.

#include "ipcworker.h"

IPCWorker::IPCWorker(const std::u8string& key, EventLoop& loop)
    : loop_(loop), ipc_(key.c_str()) {
}

IPCWorker::~IPCWorker() {
    stop();
}

void IPCWorker::start(MessageCallback onMessage, Task onConnected) {
    if (!lifetime_ || state_ != State::Stopped) {
        return;
    }
    onMessage_ = std::move(onMessage);
    onConnected_ = std::move(onConnected);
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
    onFinished_ = {};
    ipc_.stop();
    state_ = State::Stopped;
}

void IPCWorker::onConnected() {
    {
        std::lock_guard lock(mutex_);
        state_ = State::Connected;
    }
    if (onConnected_) {
        onConnected_();
    }
}

void IPCWorker::onClosed() {
    loop_.quit();
}

void IPCWorker::onIPCMsg(const BinaryStream& raw) {
    if (state_ == State::Connected && onMessage_) {
        onMessage_(raw);
    }
}

bool IPCWorker::postMsg(const IPCMessage& message) {
    return ipc_.postMsg(message);
}

bool IPCWorker::runOnWorker(Task task) {
    std::lock_guard lock(mutex_);
    if (state_ != State::Connected || !task) {
        return false;
    }
    tasks_.push_back(std::move(task));
    pending_.notify_one();
    return true;
}

bool IPCWorker::tryRunOnWorker(Task task, Task onFinished) {
    std::lock_guard lock(mutex_);
    if (state_ != State::Connected || !task || !tasks_.empty()) {
        return false;
    }
    onFinished_ = std::move(onFinished);
    tasks_.push_back(std::move(task));
    pending_.notify_one();
    return true;
}

void IPCWorker::runWorker() {
    std::unique_lock lock(mutex_);
    for (;;) {
        pending_.wait(lock, [this] {
            return state_ == State::Stopping || (!tasks_.empty() && tasks_.front());
        });
        if (state_ == State::Stopping) {
            break;
        }

        // Keep the front slot reserved while executing the task and awaiting completion.
        Task task;
        task.swap(tasks_.front());
        lock.unlock();
        task();
        task = {};
        lock.lock();
        if (!onFinished_) {
            tasks_.pop_front();
        } else if (state_ == State::Connected) {
            asyncRunUI([this, lifetime = std::weak_ptr<int>(lifetime_)] {
                if (!lifetime.expired()) {
                    finishTask();
                }
            });
        }
    }
    lock.unlock();
    if (cleanup_) {
        cleanup_();
    }
}

void IPCWorker::finishTask() {
    Task done;
    {
        std::lock_guard lock(mutex_);
        done.swap(onFinished_);
        tasks_.pop_front();
    }
    pending_.notify_one();
    done();
}
