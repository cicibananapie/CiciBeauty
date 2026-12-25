// SPDX-FileCopyrightText: BANANAPIE LIMITED
// SPDX-License-Identifier: MIT
// See LICENSES/MIT.txt for the full license text.

#include "../src/imagecodec_internal.h"

#import <CoreGraphics/CoreGraphics.h>
#import <Foundation/Foundation.h>
#import <ImageIO/ImageIO.h>

#include <cmath>
#include <cstdint>
#include <filesystem>

namespace {

int readExifOrientation(CGImageSourceRef source) {
    CFDictionaryRef props = CGImageSourceCopyPropertiesAtIndex(source, 0, nullptr);
    if (!props) {
        return 1;
    }

    int orientation = 1;
    CFNumberRef value = static_cast<CFNumberRef>(
        CFDictionaryGetValue(props, kCGImagePropertyOrientation));
    if (value && CFGetTypeID(value) == CFNumberGetTypeID()) {
        CFNumberGetValue(value, kCFNumberIntType, &orientation);
    }
    CFRelease(props);
    return (orientation >= 1 && orientation <= 8) ? orientation : 1;
}

void unpremultiplyRgba(uint8_t* data, size_t pixelCount) {
    for (size_t i = 0; i < pixelCount; ++i) {
        uint8_t* px = data + i * 4u;
        const uint8_t a = px[3];
        if (a == 0 || a == 255) {
            continue;
        }
        px[0] = static_cast<uint8_t>((static_cast<uint32_t>(px[0]) * 255u + a / 2u) / a);
        px[1] = static_cast<uint8_t>((static_cast<uint32_t>(px[1]) * 255u + a / 2u) / a);
        px[2] = static_cast<uint8_t>((static_cast<uint32_t>(px[2]) * 255u + a / 2u) / a);
    }
}

bool decodeFromImageSource(CGImageSourceRef source, DecodedImage& out) {
    if (!source) {
        return false;
    }

    CGImageRef cgImage = CGImageSourceCreateImageAtIndex(source, 0, nullptr);
    if (!cgImage) {
        return false;
    }

    const size_t srcW = CGImageGetWidth(cgImage);
    const size_t srcH = CGImageGetHeight(cgImage);
    if (srcW == 0 || srcH == 0) {
        CGImageRelease(cgImage);
        return false;
    }

    const int orientation = readExifOrientation(source);
    const bool swapDims = (orientation >= 5 && orientation <= 8);
    const size_t dstW = swapDims ? srcH : srcW;
    const size_t dstH = swapDims ? srcW : srcH;

    std::vector<uint8_t> rgba(dstW * dstH * 4u, 0);
    CGColorSpaceRef colorSpace = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
    if (!colorSpace) {
        CGImageRelease(cgImage);
        return false;
    }

    const CGBitmapInfo bitmapInfo =
        static_cast<CGBitmapInfo>(kCGImageAlphaPremultipliedLast) | kCGBitmapByteOrder32Big;
    CGContextRef ctx = CGBitmapContextCreate(
        rgba.data(), dstW, dstH, 8, dstW * 4u, colorSpace, bitmapInfo);
    CGColorSpaceRelease(colorSpace);
    if (!ctx) {
        CGImageRelease(cgImage);
        return false;
    }

    CGContextSetBlendMode(ctx, kCGBlendModeCopy);
    const CGFloat fw = static_cast<CGFloat>(dstW);
    const CGFloat fh = static_cast<CGFloat>(dstH);

    switch (orientation) {
        case 2:  // Flip horizontal
            CGContextTranslateCTM(ctx, fw, 0.0);
            CGContextScaleCTM(ctx, -1.0, 1.0);
            break;
        case 3:  // Rotate 180
            CGContextTranslateCTM(ctx, fw, fh);
            CGContextRotateCTM(ctx, M_PI);
            break;
        case 4:  // Flip vertical
            CGContextTranslateCTM(ctx, 0.0, fh);
            CGContextScaleCTM(ctx, 1.0, -1.0);
            break;
        case 5:  // Transpose (top-left stays top-left, axes swapped)
            CGContextTranslateCTM(ctx, fw, fh);
            CGContextScaleCTM(ctx, -1.0, 1.0);
            CGContextRotateCTM(ctx, -M_PI_2);
            break;
        case 6:  // Rotate 90 CW
            CGContextTranslateCTM(ctx, 0.0, fh);
            CGContextRotateCTM(ctx, -M_PI_2);
            break;
        case 7:  // Transverse
            CGContextScaleCTM(ctx, 1.0, -1.0);
            CGContextRotateCTM(ctx, -M_PI_2);
            break;
        case 8:  // Rotate 90 CCW
            CGContextTranslateCTM(ctx, fw, 0.0);
            CGContextRotateCTM(ctx, M_PI_2);
            break;
        case 1:
        default:
            break;
    }

    CGContextDrawImage(ctx, CGRectMake(0.0, 0.0, static_cast<CGFloat>(srcW), static_cast<CGFloat>(srcH)), cgImage);
    CGContextRelease(ctx);
    CGImageRelease(cgImage);

    unpremultiplyRgba(rgba.data(), dstW * dstH);

    out.rgba = std::move(rgba);
    out.width = static_cast<uint32_t>(dstW);
    out.height = static_cast<uint32_t>(dstH);
    return true;
}

}  // namespace

namespace cici_image_detail {

bool decodeImageFilePlatform(const std::u8string& path, DecodedImage& out) {
    if (path.empty()) {
        return false;
    }

    CFURLRef url = CFURLCreateFromFileSystemRepresentation(
        nullptr,
        reinterpret_cast<const UInt8*>(path.data()),
        static_cast<CFIndex>(path.size()),
        false);
    if (!url) {
        return false;
    }

    CGImageSourceRef source = CGImageSourceCreateWithURL(url, nullptr);
    CFRelease(url);
    if (!source) {
        return false;
    }

    const bool ok = decodeFromImageSource(source, out);
    CFRelease(source);
    return ok;
}

bool decodeImageMemoryPlatform(const uint8_t* data, size_t size, DecodedImage& out) {
    if (!data || size == 0) {
        return false;
    }

    CFDataRef cfData = CFDataCreateWithBytesNoCopy(
        nullptr, data, static_cast<CFIndex>(size), kCFAllocatorNull);
    if (!cfData) {
        return false;
    }

    CGImageSourceRef source = CGImageSourceCreateWithData(cfData, nullptr);
    CFRelease(cfData);
    if (!source) {
        return false;
    }

    const bool ok = decodeFromImageSource(source, out);
    CFRelease(source);
    return ok;
}

bool encodeImageFilePlatform(const std::u8string& path,
                             const uint8_t* rgba,
                             uint32_t width,
                             uint32_t height,
                             ImageEncodeFormat format,
                             int jpegQuality) {
    if (path.empty() || !rgba || width == 0 || height == 0) {
        return false;
    }

    std::error_code ec;
    const std::filesystem::path fsPath(path);
    if (fsPath.has_parent_path()) {
        std::filesystem::create_directories(fsPath.parent_path(), ec);
    }

    const size_t byteSize = static_cast<size_t>(width) * static_cast<size_t>(height) * 4u;
    CGColorSpaceRef colorSpace = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
    if (!colorSpace) {
        return false;
    }

    CGDataProviderRef provider = CGDataProviderCreateWithData(nullptr, rgba, byteSize, nullptr);
    if (!provider) {
        CGColorSpaceRelease(colorSpace);
        return false;
    }

    const CGBitmapInfo bitmapInfo =
        static_cast<CGBitmapInfo>(format == ImageEncodeFormat::Jpeg
                                      ? kCGImageAlphaNoneSkipLast
                                      : kCGImageAlphaLast) |
        kCGBitmapByteOrder32Big;
    CGImageRef cgImage = CGImageCreate(
        width, height, 8, 32, static_cast<size_t>(width) * 4u,
        colorSpace, bitmapInfo, provider, nullptr, false, kCGRenderingIntentDefault);
    CGDataProviderRelease(provider);
    CGColorSpaceRelease(colorSpace);
    if (!cgImage) {
        return false;
    }

    CFURLRef url = CFURLCreateFromFileSystemRepresentation(
        nullptr,
        reinterpret_cast<const UInt8*>(path.data()),
        static_cast<CFIndex>(path.size()),
        false);
    if (!url) {
        CGImageRelease(cgImage);
        return false;
    }

    CFStringRef uti = (format == ImageEncodeFormat::Jpeg) ? CFSTR("public.jpeg") : CFSTR("public.png");
    CGImageDestinationRef dest = CGImageDestinationCreateWithURL(url, uti, 1, nullptr);
    CFRelease(url);
    if (!dest) {
        CGImageRelease(cgImage);
        return false;
    }

    if (format == ImageEncodeFormat::Jpeg) {
        const double quality = static_cast<double>(jpegQuality) / 100.0;
        NSDictionary* opts = @{
            (__bridge NSString*)kCGImageDestinationLossyCompressionQuality: @(quality),
        };
        CGImageDestinationAddImage(dest, cgImage, (__bridge CFDictionaryRef)opts);
    } else {
        CGImageDestinationAddImage(dest, cgImage, nullptr);
    }

    const bool ok = CGImageDestinationFinalize(dest);
    CFRelease(dest);
    CGImageRelease(cgImage);
    return ok;
}

}  // namespace cici_image_detail
