// SPDX-FileCopyrightText: BANANAPIE LIMITED
// SPDX-License-Identifier: MIT
// See LICENSES/MIT.txt for the full license text.

#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

enum class ImageEncodeFormat {
    Png,
    Jpeg,
};

struct DecodedImage {
    std::vector<uint8_t> rgba;  // Straight (non-premultiplied) sRGB RGBA8, EXIF orientation applied.
    uint32_t width = 0;
    uint32_t height = 0;

    bool valid() const {
        return width > 0 && height > 0 &&
               rgba.size() == static_cast<size_t>(width) * static_cast<size_t>(height) * 4u;
    }
};

class CiciImage {
public:
    using FallbackDecoder = bool (*)(const uint8_t* data, size_t size, DecodedImage& out);

    CiciImage() = default;
    explicit CiciImage(const char8_t* file);
    explicit CiciImage(const std::u8string& file) : CiciImage(file.c_str()) {}
    ~CiciImage() = default;

    bool load();
    bool loadFromMemory(const uint8_t* data, size_t size);

    static bool isReadable(const char8_t* file);
    static bool isReadable(const std::u8string& file) { return isReadable(file.c_str()); }

    bool store(const char8_t* file,
               ImageEncodeFormat format = ImageEncodeFormat::Png,
               int jpegQuality = 90) const;
    bool store(const std::u8string& file,
               ImageEncodeFormat format = ImageEncodeFormat::Png,
               int jpegQuality = 90) const {
        return store(file.c_str(), format, jpegQuality);
    }

    CiciImage resizeTo(uint32_t newW, uint32_t newH) const;
    void resizeSelf(uint32_t newW, uint32_t newH);

    bool isValid() const { return !img_.empty() && width_ > 0 && height_ > 0; }
    uint32_t width() const;
    uint32_t height() const;
    uint32_t channel() const;
    uint8_t* image();
    const uint8_t* image() const;

    static void resize(const uint8_t* src, int32_t srcW, int32_t srcH,
                       uint8_t* dst, int32_t dstW, int32_t dstH);

    static void registerFallbackDecoder(FallbackDecoder decoder);
    static void clearFallbackDecoders();

private:
    std::u8string file_;
    std::vector<uint8_t> img_;
    uint32_t width_ = 0;
    uint32_t height_ = 0;
    std::vector<uint8_t> img2_;
    uint32_t width2_ = 0;
    uint32_t height2_ = 0;
    uint32_t channel_ = 4;
};
