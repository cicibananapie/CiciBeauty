// SPDX-FileCopyrightText: BANANAPIE LIMITED
// SPDX-License-Identifier: MIT
// See LICENSES/MIT.txt for the full license text.

#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

#include "imageutility.h"

namespace cici_image_detail {

bool decodeImageFilePlatform(const std::u8string& path, DecodedImage& out);
bool decodeImageMemoryPlatform(const uint8_t* data, size_t size, DecodedImage& out);
bool encodeImageFilePlatform(const std::u8string& path,
                             const uint8_t* rgba,
                             uint32_t width,
                             uint32_t height,
                             ImageEncodeFormat format,
                             int jpegQuality);

bool tryFallbackDecoders(const uint8_t* data, size_t size, DecodedImage& out);
bool readFileBytes(const std::u8string& path, std::vector<uint8_t>& out);

}  // namespace cici_image_detail
