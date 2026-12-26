// SPDX-FileCopyrightText: BANANAPIE LIMITED
// SPDX-License-Identifier: MIT
// See LICENSES/MIT.txt for the full license text.

#include <chrono>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

#include "imageutility.h"
#include "mediatype.h"

namespace {

class TemporaryDirectory {
public:
    TemporaryDirectory()
        : path_(std::filesystem::temp_directory_path() /
                ("cici-image-tests-" +
                 std::to_string(std::chrono::steady_clock::now()
                                    .time_since_epoch()
                                    .count()))) {
        std::error_code error;
        std::filesystem::create_directories(path_, error);
        if (error) {
            path_.clear();
        }
    }

    ~TemporaryDirectory() {
        if (!path_.empty()) {
            std::error_code error;
            std::filesystem::remove_all(path_, error);
        }
    }

    const std::filesystem::path& path() const { return path_; }

private:
    std::filesystem::path path_;
};

bool readFile(const std::filesystem::path& path, std::vector<uint8_t>& out) {
    std::ifstream in(path, std::ios::binary);
    if (!in.is_open()) {
        return false;
    }
    out.assign(std::istreambuf_iterator<char>(in), {});
    return !out.empty();
}

bool writeFile(const std::filesystem::path& path, const uint8_t* data, size_t size) {
    std::ofstream out(path, std::ios::binary);
    if (!out.is_open()) {
        return false;
    }
    out.write(reinterpret_cast<const char*>(data), static_cast<std::streamsize>(size));
    return out.good();
}

bool pixelNear(const uint8_t* px, uint8_t r, uint8_t g, uint8_t b, uint8_t a, int tol) {
    return std::abs(static_cast<int>(px[0]) - static_cast<int>(r)) <= tol &&
           std::abs(static_cast<int>(px[1]) - static_cast<int>(g)) <= tol &&
           std::abs(static_cast<int>(px[2]) - static_cast<int>(b)) <= tol &&
           std::abs(static_cast<int>(px[3]) - static_cast<int>(a)) <= tol;
}

#if defined(__APPLE__)
// Valid 1x1 lossless WebP (RIFF/WEBP/VP8L).
constexpr uint8_t kMinimalWebp[] = {
    0x52, 0x49, 0x46, 0x46, 0x1A, 0x00, 0x00, 0x00,
    0x57, 0x45, 0x42, 0x50, 0x56, 0x50, 0x38, 0x4C,
    0x0D, 0x00, 0x00, 0x00, 0x2F, 0x00, 0x00, 0x00,
    0x10, 0x07, 0x10, 0x11, 0x11, 0x88, 0x88, 0xFE,
    0x07, 0x00,
};

// Valid 4x4 solid-red AVIF (generated via ffmpeg libaom-av1 -still-picture 1).
constexpr uint8_t kMinimalAvif[] = {
    0x00, 0x00, 0x00, 0x20, 0x66, 0x74, 0x79, 0x70, 0x61, 0x76, 0x69, 0x66, 0x00, 0x00, 0x00, 0x00,
    0x61, 0x76, 0x69, 0x66, 0x6D, 0x69, 0x66, 0x31, 0x6D, 0x69, 0x61, 0x66, 0x4D, 0x41, 0x31, 0x42,
    0x00, 0x00, 0x00, 0xF9, 0x6D, 0x65, 0x74, 0x61, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x2F,
    0x68, 0x64, 0x6C, 0x72, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x70, 0x69, 0x63, 0x74,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x50, 0x69, 0x63, 0x74,
    0x75, 0x72, 0x65, 0x48, 0x61, 0x6E, 0x64, 0x6C, 0x65, 0x72, 0x00, 0x00, 0x00, 0x00, 0x0E, 0x70,
    0x69, 0x74, 0x6D, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x1E, 0x69, 0x6C, 0x6F,
    0x63, 0x00, 0x00, 0x00, 0x00, 0x44, 0x00, 0x00, 0x01, 0x00, 0x01, 0x00, 0x00, 0x00, 0x01, 0x00,
    0x00, 0x01, 0x21, 0x00, 0x00, 0x00, 0x1B, 0x00, 0x00, 0x00, 0x28, 0x69, 0x69, 0x6E, 0x66, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x1A, 0x69, 0x6E, 0x66, 0x65, 0x02, 0x00, 0x00,
    0x00, 0x00, 0x01, 0x00, 0x00, 0x61, 0x76, 0x30, 0x31, 0x43, 0x6F, 0x6C, 0x6F, 0x72, 0x00, 0x00,
    0x00, 0x00, 0x6A, 0x69, 0x70, 0x72, 0x70, 0x00, 0x00, 0x00, 0x4B, 0x69, 0x70, 0x63, 0x6F, 0x00,
    0x00, 0x00, 0x14, 0x69, 0x73, 0x70, 0x65, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x04, 0x00,
    0x00, 0x00, 0x04, 0x00, 0x00, 0x00, 0x10, 0x70, 0x69, 0x78, 0x69, 0x00, 0x00, 0x00, 0x00, 0x03,
    0x08, 0x08, 0x08, 0x00, 0x00, 0x00, 0x0C, 0x61, 0x76, 0x31, 0x43, 0x81, 0x00, 0x0C, 0x00, 0x00,
    0x00, 0x00, 0x13, 0x63, 0x6F, 0x6C, 0x72, 0x6E, 0x63, 0x6C, 0x78, 0x00, 0x02, 0x00, 0x02, 0x00,
    0x02, 0x00, 0x00, 0x00, 0x00, 0x17, 0x69, 0x70, 0x6D, 0x61, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x01, 0x00, 0x01, 0x04, 0x01, 0x02, 0x83, 0x04, 0x00, 0x00, 0x00, 0x23, 0x6D, 0x64, 0x61,
    0x74, 0x0A, 0x05, 0x18, 0x04, 0x7D, 0xB0, 0x08, 0x32, 0x12, 0x18, 0x00, 0x00, 0x00, 0x50, 0x00,
    0x00, 0x40, 0x03, 0x52, 0xED, 0xE7, 0x17, 0xF4, 0xF3, 0x45, 0xA6, 0x20,
};
#endif

// Builds a valid 16x16 solid-blue 32bpp BGRA ICO (accepted by both macOS ImageIO and Windows WIC).
std::vector<uint8_t> buildBlueIco16x16() {
    constexpr uint32_t w = 16;
    constexpr uint32_t h = 16;
    constexpr uint32_t xorSize = w * h * 4u;
    constexpr uint32_t andSize = 4u * h;  // 16 bits/row padded to 4 bytes
    constexpr uint32_t dibSize = 40u + xorSize + andSize;

    std::vector<uint8_t> buf;
    buf.reserve(22u + dibSize);
    auto push16 = [&](uint16_t v) {
        buf.push_back(static_cast<uint8_t>(v & 0xFF));
        buf.push_back(static_cast<uint8_t>((v >> 8) & 0xFF));
    };
    auto push32 = [&](uint32_t v) {
        buf.push_back(static_cast<uint8_t>(v & 0xFF));
        buf.push_back(static_cast<uint8_t>((v >> 8) & 0xFF));
        buf.push_back(static_cast<uint8_t>((v >> 16) & 0xFF));
        buf.push_back(static_cast<uint8_t>((v >> 24) & 0xFF));
    };

    // ICONDIR (6 bytes)
    push16(0); push16(1); push16(1);
    // ICONDIRENTRY (16 bytes)
    buf.push_back(w); buf.push_back(h); buf.push_back(0); buf.push_back(0);
    push16(1); push16(32); push32(dibSize); push32(22);
    // BITMAPINFOHEADER (40 bytes)
    push32(40); push32(w); push32(h * 2u); push16(1); push16(32);
    push32(0); push32(xorSize + andSize);
    push32(0); push32(0); push32(0); push32(0);
    // XOR pixels (BGRA = 255, 0, 0, 255 -> solid blue)
    for (uint32_t i = 0; i < w * h; ++i) {
        buf.push_back(0xFF); buf.push_back(0x00); buf.push_back(0x00); buf.push_back(0xFF);
    }
    // AND mask (all opaque)
    buf.insert(buf.end(), andSize, 0x00);
    return buf;
}

const std::vector<uint8_t>* gRawBootstrapPixels = nullptr;

bool decodeRawBootstrap(const uint8_t* data, size_t size, DecodedImage& out) {
    if (gRawBootstrapPixels && size == 4 &&
        data[0] == 'R' && data[1] == 'A' && data[2] == 'W' && data[3] == '4') {
        out.width = 16;
        out.height = 8;
        out.rgba = *gRawBootstrapPixels;
        return true;
    }
    return false;
}

bool syntheticFallbackDecoder(const uint8_t* data, size_t size, DecodedImage& out) {
    constexpr char kMagic[] = "CICI_FAKE_IMG";
    if (!data || size < sizeof(kMagic) - 1 ||
        std::char_traits<char>::compare(reinterpret_cast<const char*>(data), kMagic, sizeof(kMagic) - 1) != 0) {
        return false;
    }
    out.width = 2;
    out.height = 3;
    out.rgba.assign(2u * 3u * 4u, 0xAB);
    return true;
}

bool testMediaTypeWhitelist() {
    const std::u8string_view valid[] = {
        u8"/tmp/a.png", u8"/tmp/a.PNG", u8"/tmp/a.jpg", u8"/tmp/a.jpeg",
        u8"/tmp/a.jfif", u8"/tmp/a.webp", u8"/tmp/a.heic", u8"/tmp/a.HEIF",
        u8"/tmp/a.avif", u8"/tmp/a.bmp", u8"/tmp/a.gif", u8"/tmp/a.tif",
        u8"/tmp/a.tiff",
    };
    for (auto path : valid) {
        if (!BackgroundAsset::isImage(path)) {
            std::cerr << "expected image extension to be supported\n";
            return false;
        }
    }
    if (BackgroundAsset::isImage(u8"/tmp/readme.txt") || BackgroundAsset::isImage(u8"/tmp/clip.mp4")) {
        std::cerr << "non-image extension unexpectedly accepted\n";
        return false;
    }
    return true;
}

bool testUtf8AndRoundTrip(const std::filesystem::path& dir) {
    const std::filesystem::path imageDir =
        dir / std::filesystem::path(u8"\u4e2d\u6587\u80cc\u666f\u56fe\u7247");
    const std::filesystem::path input = imageDir / u8"\u6d4b\u8bd5\u8f93\u5165.png";
    const std::filesystem::path outPng = imageDir / u8"\u6d4b\u8bd5\u8f93\u51fa.png";
    const std::filesystem::path outJpg = imageDir / u8"\u6d4b\u8bd5\u8f93\u51fa.jpg";

    std::error_code ec;
    std::filesystem::create_directories(imageDir, ec);
    if (ec || !std::filesystem::copy_file(std::filesystem::path(CICI_TEST_IMAGE_PATH), input,
                                          std::filesystem::copy_options::overwrite_existing, ec)) {
        std::cerr << "failed to prepare UTF-8 image fixture\n";
        return false;
    }

    CiciImage image(input.u8string());
    if (!image.load() || !image.isValid() || image.width() == 0 || image.height() == 0 || image.channel() != 4) {
        std::cerr << "failed to load PNG from UTF-8 path\n";
        return false;
    }
    if (!CiciImage::isReadable(input.u8string())) {
        std::cerr << "CiciImage::isReadable returned false for valid PNG\n";
        return false;
    }

    if (!image.store(outPng.u8string(), ImageEncodeFormat::Png) || !std::filesystem::is_regular_file(outPng)) {
        std::cerr << "failed to store PNG at UTF-8 path\n";
        return false;
    }
    if (!image.store(outJpg.u8string(), ImageEncodeFormat::Jpeg, 92) || !std::filesystem::is_regular_file(outJpg)) {
        std::cerr << "failed to store JPEG at UTF-8 path\n";
        return false;
    }

    CiciImage reloadedJpg(outJpg.u8string());
    if (!reloadedJpg.load() || reloadedJpg.width() != image.width() || reloadedJpg.height() != image.height()) {
        std::cerr << "failed to reload encoded JPEG\n";
        return false;
    }

    std::vector<uint8_t> pngBytes;
    if (!readFile(outPng, pngBytes)) {
        std::cerr << "failed to read encoded PNG bytes\n";
        return false;
    }
    CiciImage memImg;
    if (!memImg.loadFromMemory(pngBytes.data(), pngBytes.size()) ||
        memImg.width() != image.width() || memImg.height() != image.height()) {
        std::cerr << "failed to decode PNG from memory\n";
        return false;
    }

    // Resize checks (stb_image_resize2).
    const uint32_t origW = image.width();
    const uint32_t origH = image.height();
    CiciImage resizedCopy = image.resizeTo(16, 16);
    if (!resizedCopy.isValid() || resizedCopy.width() != 16 || resizedCopy.height() != 16) {
        std::cerr << "resizeTo failed\n";
        return false;
    }
    image.resizeSelf(12, 10);
    if (image.width() != 12 || image.height() != 10) {
        std::cerr << "resizeSelf failed\n";
        return false;
    }
    image.resizeSelf(origW, origH);
    if (image.width() != origW || image.height() != origH) {
        std::cerr << "resizeSelf back to original failed\n";
        return false;
    }
    return true;
}

bool testAlphaPreservationAndExifOrientation(const std::filesystem::path& dir) {
    // 16x8 asymmetric image (quadrants are 8x4 so JPEG 4:2:0 chroma subsampling
    // does not bleed across the red/blue quadrant boundary):
    // Top-left (0..7, 0..3): RED (240, 20, 20, 255)
    // Top-right (8..15, 0..3): GREEN (20, 240, 20, 255)
    // Bottom-left (0..7, 4..7): BLUE (20, 20, 240, 255)
    // Bottom-right (8..15, 4..7): SEMI-TRANSPARENT ORANGE (200, 100, 40, 128)
    constexpr uint32_t kWidth = 16;
    constexpr uint32_t kHeight = 8;
    std::vector<uint8_t> srcRgba(kWidth * kHeight * 4u, 0);
    auto setPx = [&](uint32_t x, uint32_t y, uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
        uint8_t* p = srcRgba.data() + (y * kWidth + x) * 4u;
        p[0] = r; p[1] = g; p[2] = b; p[3] = a;
    };
    for (uint32_t y = 0; y < kHeight; ++y) {
        for (uint32_t x = 0; x < kWidth; ++x) {
            if (y < 4 && x < 8) setPx(x, y, 240, 20, 20, 255);
            else if (y < 4 && x >= 8) setPx(x, y, 20, 240, 20, 255);
            else if (y >= 4 && x < 8) setPx(x, y, 20, 20, 240, 255);
            else setPx(x, y, 200, 100, 40, 128);
        }
    }

    // Use fallback hook to bootstrap a CiciImage from raw pixels, then encode to PNG/JPEG.
    gRawBootstrapPixels = &srcRgba;
    CiciImage::registerFallbackDecoder(&decodeRawBootstrap);
    const uint8_t tag[4] = {'R', 'A', 'W', '4'};
    CiciImage synth;
    const bool loaded = synth.loadFromMemory(tag, sizeof(tag));
    CiciImage::clearFallbackDecoders();
    gRawBootstrapPixels = nullptr;
    if (!loaded) {
        std::cerr << "failed to bootstrap synthetic RGBA image\n";
        return false;
    }

    // 1. Straight RGBA alpha preservation round-trip via PNG.
    const auto alphaPng = dir / u8"alpha_roundtrip.png";
    if (!synth.store(alphaPng.u8string(), ImageEncodeFormat::Png)) {
        std::cerr << "failed to store alpha PNG\n";
        return false;
    }
    CiciImage alphaLoaded(alphaPng.u8string());
    if (!alphaLoaded.load() || alphaLoaded.width() != kWidth || alphaLoaded.height() != kHeight) {
        std::cerr << "failed to reload alpha PNG\n";
        return false;
    }
    const uint8_t* br = alphaLoaded.image() + ((kHeight - 1u) * kWidth + (kWidth - 1u)) * 4u;
    if (!pixelNear(br, 200, 100, 40, 128, 3)) {
        std::cerr << "semi-transparent straight RGBA alpha was corrupted: ("
                  << int(br[0]) << "," << int(br[1]) << "," << int(br[2]) << "," << int(br[3]) << ")\n";
        return false;
    }

    // 2. EXIF Orientation = 6 (90 deg CW): 16x8 -> 8x16.
    // Raw top-left (RED) should move to display top-right (x=7, y=0).
    // Raw bottom-left (BLUE) should move to display top-left (x=0, y=0).
    const auto baseJpg = dir / u8"exif_base.jpg";
    if (!synth.store(baseJpg.u8string(), ImageEncodeFormat::Jpeg, 100)) {
        std::cerr << "failed to store base JPEG for EXIF test\n";
        return false;
    }
    std::vector<uint8_t> jpgBytes;
    if (!readFile(baseJpg, jpgBytes) || jpgBytes.size() < 4 || jpgBytes[0] != 0xFF || jpgBytes[1] != 0xD8) {
        std::cerr << "unexpected base JPEG header\n";
        return false;
    }

    // Standard APP1 EXIF segment setting Orientation (0x0112) = 6 (little-endian TIFF).
    constexpr uint8_t kExifOrient6[] = {
        0xFF, 0xE1, 0x00, 0x22,
        'E',  'x',  'i',  'f',  0x00, 0x00,
        'I',  'I',  0x2A, 0x00, 0x08, 0x00, 0x00, 0x00,
        0x01, 0x00,
        0x12, 0x01, 0x03, 0x00, 0x01, 0x00, 0x00, 0x00, 0x06, 0x00, 0x00, 0x00,
        0x00, 0x00, 0x00, 0x00,
    };
    std::vector<uint8_t> exifJpg;
    exifJpg.reserve(jpgBytes.size() + sizeof(kExifOrient6));
    exifJpg.push_back(jpgBytes[0]);
    exifJpg.push_back(jpgBytes[1]);
    exifJpg.insert(exifJpg.end(), std::begin(kExifOrient6), std::end(kExifOrient6));
    exifJpg.insert(exifJpg.end(), jpgBytes.begin() + 2, jpgBytes.end());

    CiciImage oriented;
    if (!oriented.loadFromMemory(exifJpg.data(), exifJpg.size())) {
        std::cerr << "failed to decode EXIF Orientation=6 JPEG\n";
        return false;
    }
    if (oriented.width() != kHeight || oriented.height() != kWidth) {
        std::cerr << "EXIF Orientation=6 did not swap dimensions, got "
                  << oriented.width() << "x" << oriented.height() << "\n";
        return false;
    }
    const uint8_t* dispTopLeft = oriented.image() + (0u * kHeight + 0u) * 4u;
    const uint8_t* dispTopRight = oriented.image() + (0u * kHeight + (kHeight - 1u)) * 4u;
    // Allow JPEG compression tolerance while verifying color channels are clearly swapped.
    if (!(dispTopLeft[2] > 150 && dispTopLeft[0] < 90)) {
        std::cerr << "EXIF Orientation=6 display top-left should be BLUE, got ("
                  << int(dispTopLeft[0]) << "," << int(dispTopLeft[1]) << "," << int(dispTopLeft[2]) << ")\n";
        return false;
    }
    if (!(dispTopRight[0] > 150 && dispTopRight[2] < 90)) {
        std::cerr << "EXIF Orientation=6 display top-right should be RED, got ("
                  << int(dispTopRight[0]) << "," << int(dispTopRight[1]) << "," << int(dispTopRight[2]) << ")\n";
        return false;
    }
    return true;
}

bool testMultiFormatAndFallbacks(const std::filesystem::path& dir) {
#if defined(__APPLE__)
    // Verify macOS ImageIO decodes JPEG, JFIF, BMP, GIF, TIFF/TIF, HEIC/HEIF, WebP, AVIF, and ICO.
    const std::pair<const char*, const char*> sipsCases[] = {
        {"jpeg", "fixture.jpg"},
        {"jpeg", "fixture.jfif"},
        {"bmp", "fixture.bmp"},
        {"gif", "fixture.gif"},
        {"tiff", "fixture.tiff"},
        {"tiff", "fixture.tif"},
        {"heic", "fixture.heic"},
        {"heic", "fixture.heif"},
    };
    for (const auto& [fmt, filename] : sipsCases) {
        const auto outPath = dir / filename;
        const std::string cmd = std::string("sips -s format ") + fmt + " \"" +
                                CICI_TEST_IMAGE_PATH + "\" --out \"" + outPath.string() +
                                "\" >/dev/null 2>&1";
        if (std::system(cmd.c_str()) != 0 || !std::filesystem::is_regular_file(outPath)) {
            std::cerr << "failed to generate macOS fixture: " << filename << "\n";
            return false;
        }
        CiciImage img(outPath.u8string());
        if (!img.load() || img.width() == 0 || img.height() == 0) {
            std::cerr << "failed to decode format on macOS: " << filename << "\n";
            return false;
        }
    }

    // Real WebP file + memory decode.
    const auto webpPath = dir / u8"fixture.webp";
    if (!writeFile(webpPath, kMinimalWebp, sizeof(kMinimalWebp))) {
        std::cerr << "failed to write WebP fixture\n";
        return false;
    }
    CiciImage webpFileImg(webpPath.u8string());
    CiciImage webpMemImg;
    if (!webpFileImg.load() || webpFileImg.width() != 1 || webpFileImg.height() != 1 ||
        !webpMemImg.loadFromMemory(kMinimalWebp, sizeof(kMinimalWebp)) ||
        webpMemImg.width() != 1 || webpMemImg.height() != 1) {
        std::cerr << "failed to decode WebP on macOS\n";
        return false;
    }

    // Real AVIF file + memory decode + color verification (solid red).
    const auto avifPath = dir / u8"fixture.avif";
    if (!writeFile(avifPath, kMinimalAvif, sizeof(kMinimalAvif))) {
        std::cerr << "failed to write AVIF fixture\n";
        return false;
    }
    CiciImage avifFileImg(avifPath.u8string());
    CiciImage avifMemImg;
    if (!avifFileImg.load() || avifFileImg.width() != 4 || avifFileImg.height() != 4 ||
        !avifMemImg.loadFromMemory(kMinimalAvif, sizeof(kMinimalAvif)) ||
        avifMemImg.width() != 4 || avifMemImg.height() != 4) {
        std::cerr << "failed to decode AVIF on macOS\n";
        return false;
    }
    const uint8_t* avifPx = avifFileImg.image();
    if (!(avifPx[0] > 180 && avifPx[1] < 80 && avifPx[2] < 80)) {
        std::cerr << "AVIF decoded pixel mismatch, got ("
                  << int(avifPx[0]) << "," << int(avifPx[1]) << "," << int(avifPx[2]) << ")\n";
        return false;
    }
#endif

    // Real ICO file + memory decode (supported natively on both macOS ImageIO and Windows WIC).
    const auto icoBytes = buildBlueIco16x16();
    const auto icoPath = dir / u8"fixture.ico";
    if (!writeFile(icoPath, icoBytes.data(), icoBytes.size())) {
        std::cerr << "failed to write ICO fixture\n";
        return false;
    }
    CiciImage icoImg(icoPath.u8string());
    if (!icoImg.load() || icoImg.width() != 16 || icoImg.height() != 16) {
        std::cerr << "failed to decode ICO\n";
        return false;
    }
    const uint8_t* icoPx = icoImg.image();
    if (!(icoPx[2] > 200 && icoPx[0] < 30 && icoPx[1] < 30)) {
        std::cerr << "ICO decoded pixel mismatch, got ("
                  << int(icoPx[0]) << "," << int(icoPx[1]) << "," << int(icoPx[2]) << ")\n";
        return false;
    }

    // Verify fallback decoder hook & negative cases on all platforms.
    const auto fakePath = dir / u8"synthetic.fake";
    const char kFakePayload[] = "CICI_FAKE_IMG_PAYLOAD";
    if (!writeFile(fakePath, reinterpret_cast<const uint8_t*>(kFakePayload), sizeof(kFakePayload) - 1)) {
        std::cerr << "failed to write synthetic payload\n";
        return false;
    }

    if (CiciImage::isReadable(fakePath.u8string())) {
        std::cerr << "unregistered fake payload unexpectedly decoded\n";
        return false;
    }

    CiciImage::registerFallbackDecoder(&syntheticFallbackDecoder);
    CiciImage fallbackImg(fakePath.u8string());
    const bool fallbackOk = fallbackImg.load() && fallbackImg.width() == 2 && fallbackImg.height() == 3;
    CiciImage::clearFallbackDecoders();
    if (!fallbackOk) {
        std::cerr << "fallback decoder hook failed\n";
        return false;
    }

    if (CiciImage::isReadable((dir / u8"does_not_exist.png").u8string())) {
        std::cerr << "missing file unexpectedly reported as readable\n";
        return false;
    }
    return true;
}

}  // namespace

int main() {
    TemporaryDirectory temporary;
    if (temporary.path().empty()) {
        std::cerr << "failed to create temporary directory\n";
        return 1;
    }

    if (!testMediaTypeWhitelist()) return 1;
    if (!testUtf8AndRoundTrip(temporary.path())) return 1;
    if (!testAlphaPreservationAndExifOrientation(temporary.path())) return 1;
    if (!testMultiFormatAndFallbacks(temporary.path())) return 1;

    std::cout << "All CiciImage tests passed!\n";
    return 0;
}
