// SPDX-FileCopyrightText: BANANAPIE LIMITED
// SPDX-License-Identifier: MIT
#pragma once

#include "video.h"
#include <chrono>
#include <cstring>
#include <span>
#include <iterator>
#include <algorithm>

namespace cici::protocol {
inline constexpr uint32_t kGpuMagic = 0x47564343; // CCVG
inline constexpr uint32_t kGpuVersion = 4;
inline constexpr uint32_t kGpuSlots = 3;
inline constexpr auto kGpuWaitBudget = std::chrono::milliseconds(8);
enum class GpuMessageKind : uint32_t { Switch = 1, Frame, Result };
// Texture format/color contract: D3D11 uses RGBA8, IOSurface uses BGRA8;
// both carry SDR sRGB pixels. Native resources are checked when imported.
enum class GpuBackend : uint32_t { D3D11 = 1, IOSurface };

// Fixed-size SHM records, never pixels or process-local pointers. A switch is
// the last record in the old input; its release retires the old GPU resources.
// Each new pair contains only frames/results, whose successful FIFO commits
// rotate through the corresponding three texture slots. Cancel does not advance.
struct GpuMessage {
    uint32_t magic = kGpuMagic;
    uint32_t version = kGpuVersion;
    GpuMessageKind kind = GpuMessageKind::Frame;
    GpuBackend backend = GpuBackend::IOSurface;
    FrameHeader frame;
    uint64_t adapter = 0;
    uint32_t slot = 0;
    uint32_t handles[kGpuSlots]{};
    char8_t channel[kVideoChannelBytes]{};
};
static_assert(std::is_trivially_copyable_v<GpuMessage>);
static_assert(sizeof(GpuMessage) == 96);
inline bool readGpuMessage(std::span<const uint8_t> bytes, GpuMessage& m) {
    if (bytes.size() != sizeof(m)) {
        return false;
    }
    std::memcpy(&m, bytes.data(), sizeof(m));
    return m.magic == kGpuMagic && m.version == kGpuVersion &&
           (m.backend == GpuBackend::D3D11 || m.backend == GpuBackend::IOSurface) &&
           (m.kind == GpuMessageKind::Switch || m.kind == GpuMessageKind::Frame || m.kind == GpuMessageKind::Result) &&
           m.slot < kGpuSlots && m.frame.width && m.frame.height && m.frame.width <= 8192 && m.frame.height <= 8192 &&
           (m.frame.rotation == 0 || m.frame.rotation == 90 || m.frame.rotation == 180 || m.frame.rotation == 270) &&
           m.frame.flipHorizontal <= 1 && m.frame.flipVertical <= 1;
}
inline bool validGpuSwitch(const GpuMessage& m) {
    const auto end = static_cast<const char8_t*>(std::memchr(m.channel, 0, sizeof(m.channel)));
    return m.kind == GpuMessageKind::Switch && end && validVideoChannel({m.channel, size_t(end - m.channel)}) &&
           std::all_of(std::begin(m.handles), std::end(m.handles), [](auto h) {
               return h && h != UINT32_MAX;
           });
}
} // namespace cici::protocol
