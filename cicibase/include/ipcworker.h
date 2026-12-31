// SPDX-FileCopyrightText: BANANAPIE LIMITED
// SPDX-License-Identifier: MIT
// See LICENSES/MIT.txt for the full license text.

#pragma once

#include <deque>

#include "eventloop.h"
#include "ipcwrapper.h"

// One child-process connection. All methods except postMsg run on the main thread.
class IPCWorker final : private ISimpleIPCCallback {
public:
    using Task = std::function<void()>;
    using MessageCallback = std::function<void(const BinaryStream&)>;

    IPCWorker(const std::u8string& key, EventLoop& loop);
    ~IPCWorker() override;

    // Start once. Both callbacks run on the main thread.
    void start(MessageCallback onMessage, Task onConnected = {});
    // Discard queued tasks and run optional cleanup on the worker before joining.
    void stop(Task cleanup = {});
    bool postMsg(const IPCMessage& message);

    // Queue work asynchronously in FIFO order.
    bool runOnWorker(Task task);
    // Reject if busy. Completion runs on the main thread after releasing the slot, unless stopped.
    bool tryRunOnWorker(Task task, Task onFinished = {});

private:
    enum class State {
        Stopped,
        Connecting,
        Connected,
        Stopping,
    };

    void onConnected() override;
    void onClosed() override;
    void onIPCMsg(const BinaryStream& raw) override;
    void runWorker();
    void finishTask();

private:
    EventLoop& loop_;
    IPCClient ipc_;
    MessageCallback onMessage_;
    Task onConnected_;
    std::shared_ptr<int> lifetime_ = std::make_shared<int>(0);

    std::mutex mutex_;
    std::condition_variable pending_;
    State state_ = State::Stopped;
    std::deque<Task> tasks_;
    Task onFinished_;
    Task cleanup_;
    std::thread thread_;
};
