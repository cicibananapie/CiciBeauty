// SPDX-FileCopyrightText: BANANAPIE LIMITED
// SPDX-License-Identifier: MIT
// See LICENSES/MIT.txt for the full license text.

#pragma once

#include <deque>

#include "eventloop.h"
#include "ipcwrapper.h"

// One child-process connection. All methods except postMsg run on the main thread.
class IPCWorker : private ISimpleIPCCallback {
public:
    using Task = std::function<void()>;

    IPCWorker(const std::u8string& key, EventLoop& loop);
    ~IPCWorker() override;

protected:
    // Start once after initialization. Derived destructors must stop before members are destroyed.
    void start();
    void stop(Task cleanup = {});
    bool postMsg(const IPCMessage& message);

    // FIFO execution on the worker. Optional completions run on the main thread unless stopped.
    bool runOnWorker(Task task, Task onFinished = {});

    virtual void onReady() {}
    virtual void onMessage(const BinaryStream& raw) = 0;

private:
    enum class State {
        Stopped,
        Connecting,
        Connected,
        Stopping,
    };

    struct WorkItem {
        Task task;
        Task onFinished;
    };

    void onConnected() final;
    void onClosed() final;
    void onIPCMsg(const BinaryStream& raw) final;
    void runWorker();

private:
    EventLoop& loop_;
    IPCClient ipc_;
    std::shared_ptr<int> lifetime_ = std::make_shared<int>(0);

    std::mutex mutex_;
    std::condition_variable pending_;
    State state_ = State::Stopped;
    std::deque<WorkItem> tasks_;
    Task cleanup_;
    std::thread thread_;
};
