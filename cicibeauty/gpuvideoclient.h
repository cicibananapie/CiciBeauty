// SPDX-FileCopyrightText: BANANAPIE LIMITED
// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <memory>
#include <string>
#include <vector>
#include "protocol/gpuvideo.h"
#include "shmframe.h"
#include <obs.h>

// Resources and state are serialized by the OBS graphics context.
class GpuVideoClient {
public:
    GpuVideoClient();
    ~GpuVideoClient();

public:
    std::u8string start();
    uint64_t adapterLuid();
    void stop();
    // Called by OBS with its graphics context already entered.
    void render(obs_source_t* filter, uint32_t transform);
    struct Statistics {
        uint64_t submitted, completed, inputDropped, resultsSkipped;
    };
    Statistics statistics();

private:
    struct Pair;
    // Internal helpers require the OBS graphics context to be entered.
    static std::unique_ptr<Pair> createPair(uint32_t width = 0, uint32_t height = 0);
    void close();
    void draw(obs_source_t* filter, uint32_t width, uint32_t height);
    void receiveResults();
    void submitInput(obs_source_t* filter, uint32_t width, uint32_t height, uint32_t transform);

private:
    uint64_t adapterLuid_ = 0;
    std::unique_ptr<Pair> current_;
    std::vector<std::unique_ptr<Pair>> retired_;
#if CICI_OS_MACOS
    gs_texrender_t* capture_ = nullptr;
    uint32_t copyFbo_ = 0;
#elif CICI_OS_WINDOWS
#else
#error "Unsupported platform"
#endif
    gs_texture_t* displayed_ = nullptr;
    uint64_t sequence_ = 0, tick_ = 0;
    uint32_t transform_ = 0;
    uint64_t submitted_ = 0, completed_ = 0, inputDropped_ = 0, resultsSkipped_ = 0;
};
