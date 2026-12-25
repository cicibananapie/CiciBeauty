// SPDX-FileCopyrightText: BANANAPIE LIMITED
// SPDX-License-Identifier: MIT
// See LICENSES/MIT.txt for the full license text.

#include "imageutility.h"

#include <algorithm>
#include <cassert>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <vector>

#include "imagecodec_internal.h"
#include "log.h"
#include "stb/stb_image_resize2.h"

namespace {

std::mutex& fallbackMutex() {
    static std::mutex mutex;
    return mutex;
}

std::vector<CiciImage::FallbackDecoder>& fallbackRegistry() {
    static std::vector<CiciImage::FallbackDecoder> decoders;
    return decoders;
}

}  // namespace

namespace cici_image_detail {

bool tryFallbackDecoders(const uint8_t* data, size_t size, DecodedImage& out) {
    if (!data || size == 0) {
        return false;
    }

    std::vector<CiciImage::FallbackDecoder> snapshot;
    {
        std::lock_guard<std::mutex> lock(fallbackMutex());
        snapshot = fallbackRegistry();
    }

    for (auto decoder : snapshot) {
        if (!decoder) {
            continue;
        }
        DecodedImage candidate;
        if (decoder(data, size, candidate) && candidate.valid()) {
            out = std::move(candidate);
            return true;
        }
    }
    return false;
}

bool readFileBytes(const std::u8string& path, std::vector<uint8_t>& out) {
    out.clear();
    if (path.empty()) {
        return false;
    }

    std::error_code ec;
    const std::filesystem::path fsPath(path);
    const auto fileSize = std::filesystem::file_size(fsPath, ec);
    if (ec || fileSize == 0) {
        return false;
    }

    std::ifstream file(fsPath, std::ios::binary);
    if (!file.is_open()) {
        return false;
    }

    out.resize(static_cast<size_t>(fileSize));
    file.read(reinterpret_cast<char*>(out.data()), static_cast<std::streamsize>(out.size()));
    if (!file || static_cast<size_t>(file.gcount()) != out.size()) {
        out.clear();
        return false;
    }
    return true;
}

}  // namespace cici_image_detail

CiciImage::CiciImage(const char8_t* file)
    : file_(file ? file : u8""), channel_(4) {}

bool CiciImage::load() {
    img_.clear();
    width_ = 0;
    height_ = 0;
    img2_.clear();
    width2_ = 0;
    height2_ = 0;

    if (file_.empty()) {
        return false;
    }

    DecodedImage decoded;
    if (!cici_image_detail::decodeImageFilePlatform(file_, decoded)) {
        std::vector<uint8_t> bytes;
        if (!cici_image_detail::readFileBytes(file_, bytes) ||
            !cici_image_detail::tryFallbackDecoders(bytes.data(), bytes.size(), decoded)) {
            LogError << "CiciImage::load failed" << logEnd;
            return false;
        }
    }

    if (!decoded.valid()) {
        LogError << "CiciImage::load produced invalid image buffer" << logEnd;
        return false;
    }

    img_ = std::move(decoded.rgba);
    width_ = decoded.width;
    height_ = decoded.height;
    return true;
}

bool CiciImage::loadFromMemory(const uint8_t* data, size_t size) {
    img_.clear();
    width_ = 0;
    height_ = 0;
    img2_.clear();
    width2_ = 0;
    height2_ = 0;

    if (!data || size == 0) {
        return false;
    }

    DecodedImage decoded;
    if (!cici_image_detail::decodeImageMemoryPlatform(data, size, decoded) &&
        !cici_image_detail::tryFallbackDecoders(data, size, decoded)) {
        LogError << "CiciImage::loadFromMemory failed" << logEnd;
        return false;
    }

    if (!decoded.valid()) {
        LogError << "CiciImage::loadFromMemory produced invalid image buffer" << logEnd;
        return false;
    }

    img_ = std::move(decoded.rgba);
    width_ = decoded.width;
    height_ = decoded.height;
    return true;
}

bool CiciImage::isReadable(const char8_t* file) {
    if (!file || file[0] == u8'\0') {
        return false;
    }
    const std::u8string path(file);
    DecodedImage decoded;
    if (cici_image_detail::decodeImageFilePlatform(path, decoded) && decoded.valid()) {
        return true;
    }
    std::vector<uint8_t> bytes;
    return cici_image_detail::readFileBytes(path, bytes) &&
           cici_image_detail::tryFallbackDecoders(bytes.data(), bytes.size(), decoded) &&
           decoded.valid();
}

bool CiciImage::store(const char8_t* file, ImageEncodeFormat format, int jpegQuality) const {
    if (!file || file[0] == u8'\0' || !isValid()) {
        LogError << "CiciImage::store invalid state or empty path" << logEnd;
        return false;
    }

    const uint8_t* pixels = image();
    const uint32_t w = width();
    const uint32_t h = height();
    const int clampedQuality = std::clamp(jpegQuality, 1, 100);
    const bool ok = cici_image_detail::encodeImageFilePlatform(
        std::u8string(file), pixels, w, h, format, clampedQuality);
    if (!ok) {
        LogError << "CiciImage::store failed" << logEnd;
    }
    return ok;
}

CiciImage CiciImage::resizeTo(uint32_t newW, uint32_t newH) const {
    CiciImage result;
    if (!isValid() || newW == 0 || newH == 0) {
        return result;
    }

    const uint32_t srcW = width();
    const uint32_t srcH = height();
    const uint8_t* src = image();

    result.img_.resize(static_cast<size_t>(newW) * static_cast<size_t>(newH) * 4u);
    if (newW == srcW && newH == srcH) {
        std::copy_n(src, result.img_.size(), result.img_.data());
    } else {
        resize(src, static_cast<int32_t>(srcW), static_cast<int32_t>(srcH),
               result.img_.data(), static_cast<int32_t>(newW), static_cast<int32_t>(newH));
    }
    result.width_ = newW;
    result.height_ = newH;
    return result;
}

void CiciImage::resizeSelf(uint32_t newW, uint32_t newH) {
    if (!isValid() || newW == 0 || newH == 0) {
        return;
    }

    if (newW == width_ && newH == height_) {
        img2_.clear();
        width2_ = 0;
        height2_ = 0;
        return;
    }

    if (!img2_.empty() && newW == width2_ && newH == height2_) {
        return;
    }

    img2_.resize(static_cast<size_t>(newW) * static_cast<size_t>(newH) * 4u);
    stbir_resize_uint8_srgb(
        img_.data(), static_cast<int>(width_), static_cast<int>(height_), 0,
        img2_.data(), static_cast<int>(newW), static_cast<int>(newH), 0,
        STBIR_RGBA);
    width2_ = newW;
    height2_ = newH;
}

uint32_t CiciImage::width() const {
    return !img2_.empty() ? width2_ : width_;
}

uint32_t CiciImage::height() const {
    return !img2_.empty() ? height2_ : height_;
}

uint32_t CiciImage::channel() const {
    assert(channel_ == 4);
    return channel_;
}

uint8_t* CiciImage::image() {
    if (!img2_.empty()) {
        return img2_.data();
    }
    return img_.empty() ? nullptr : img_.data();
}

const uint8_t* CiciImage::image() const {
    if (!img2_.empty()) {
        return img2_.data();
    }
    return img_.empty() ? nullptr : img_.data();
}

void CiciImage::resize(const uint8_t* src, int32_t srcW, int32_t srcH,
                       uint8_t* dst, int32_t dstW, int32_t dstH) {
    stbir_resize_uint8_srgb(src, srcW, srcH, 0, dst, dstW, dstH, 0, STBIR_RGBA);
}

void CiciImage::registerFallbackDecoder(FallbackDecoder decoder) {
    if (!decoder) {
        return;
    }
    std::lock_guard<std::mutex> lock(fallbackMutex());
    auto& registry = fallbackRegistry();
    if (std::find(registry.begin(), registry.end(), decoder) == registry.end()) {
        registry.push_back(decoder);
    }
}

void CiciImage::clearFallbackDecoders() {
    std::lock_guard<std::mutex> lock(fallbackMutex());
    fallbackRegistry().clear();
}
