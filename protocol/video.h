// SPDX-FileCopyrightText: BANANAPIE LIMITED
// SPDX-License-Identifier: MIT
// See LICENSES/MIT.txt for the full license text.

#pragma once

#include <cstdint>
#include <string_view>
#include <type_traits>

namespace cici::protocol {

// Shared-texture frame metadata. Never put pixels or native pointers here.
struct FrameHeader {
    uint32_t width = 0, height = 0;
    uint64_t sequence = 0;
    // Rotation in degrees; flips apply after rotation. Independent of MRE flags.
    uint32_t rotation = 0, flipHorizontal = 0, flipVertical = 0;
};
static_assert(std::is_trivially_copyable_v<FrameHeader>);
static_assert(sizeof(FrameHeader) == 32);

inline constexpr uint32_t kVideoChannelBytes = 24;
inline bool validVideoChannel(std::u8string_view channel) {
    if (channel.empty() || channel.size() >= kVideoChannelBytes) {
        return false;
    }
    for (auto c : channel) {
        if (!((c >= u8'a' && c <= u8'z') || (c >= u8'A' && c <= u8'Z') || (c >= u8'0' && c <= u8'9') || c == u8'_' ||
              c == u8'-')) {
            return false;
        }
    }
    return true;
}

} // namespace cici::protocol
