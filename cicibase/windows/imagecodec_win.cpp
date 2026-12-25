// SPDX-FileCopyrightText: BANANAPIE LIMITED
// SPDX-License-Identifier: MIT
// See LICENSES/MIT.txt for the full license text.

#include "../src/imagecodec_internal.h"

#include <Windows.h>
#include <objbase.h>
#include <propvarutil.h>
#include <wincodec.h>
#include <wrl/client.h>

#include <filesystem>
#include <vector>

using Microsoft::WRL::ComPtr;

namespace {

class ScopedComInit {
public:
    ScopedComInit() {
        const HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        if (SUCCEEDED(hr)) {
            shouldUninit_ = true;
            ok_ = true;
        } else if (hr == RPC_E_CHANGED_MODE) {
            // Calling thread already initialized COM in STA mode; WIC works fine.
            ok_ = true;
        }
    }

    ~ScopedComInit() {
        if (shouldUninit_) {
            CoUninitialize();
        }
    }

    bool ok() const { return ok_; }

private:
    bool shouldUninit_ = false;
    bool ok_ = false;
};

int readWicExifOrientation(IWICBitmapFrameDecode* frame) {
    ComPtr<IWICMetadataQueryReader> metadata;
    if (FAILED(frame->GetMetadataQueryReader(&metadata)) || !metadata) {
        return 1;
    }

    const wchar_t* queries[] = {
        L"System.Photo.Orientation",
        L"/app1/ifd/{ushort=274}",
        L"/ifd/{ushort=274}",
    };

    for (const wchar_t* query : queries) {
        PROPVARIANT value;
        PropVariantInit(&value);
        if (SUCCEEDED(metadata->GetMetadataByName(query, &value))) {
            int orientation = 1;
            if (value.vt == VT_UI2) {
                orientation = static_cast<int>(value.uiVal);
            } else if (value.vt == VT_UI4) {
                orientation = static_cast<int>(value.ulVal);
            } else if (value.vt == VT_I2) {
                orientation = static_cast<int>(value.iVal);
            } else if (value.vt == VT_I4) {
                orientation = static_cast<int>(value.lVal);
            }
            PropVariantClear(&value);
            if (orientation >= 1 && orientation <= 8) {
                return orientation;
            }
        } else {
            PropVariantClear(&value);
        }
    }

    return 1;
}

WICBitmapTransformOptions toWicTransform(int orientation) {
    switch (orientation) {
        case 2: return WICBitmapTransformFlipHorizontal;
        case 3: return WICBitmapTransformRotate180;
        case 4: return WICBitmapTransformFlipVertical;
        case 5: return static_cast<WICBitmapTransformOptions>(
            WICBitmapTransformRotate90 | WICBitmapTransformFlipHorizontal);
        case 6: return WICBitmapTransformRotate90;
        case 7: return static_cast<WICBitmapTransformOptions>(
            WICBitmapTransformRotate270 | WICBitmapTransformFlipHorizontal);
        case 8: return WICBitmapTransformRotate270;
        case 1:
        default:
            return WICBitmapTransformRotate0;
    }
}

bool decodeFrame(IWICImagingFactory* factory, IWICBitmapDecoder* decoder, DecodedImage& out) {
    ComPtr<IWICBitmapFrameDecode> frame;
    if (FAILED(decoder->GetFrame(0, &frame)) || !frame) {
        return false;
    }

    ComPtr<IWICBitmapSource> source = frame;
    const int orientation = readWicExifOrientation(frame.Get());
    const WICBitmapTransformOptions transform = toWicTransform(orientation);
    if (transform != WICBitmapTransformRotate0) {
        ComPtr<IWICBitmapFlipRotator> rotator;
        if (SUCCEEDED(factory->CreateBitmapFlipRotator(&rotator)) && rotator &&
            SUCCEEDED(rotator->Initialize(source.Get(), transform))) {
            source = rotator;
        }
    }

    ComPtr<IWICFormatConverter> converter;
    if (FAILED(factory->CreateFormatConverter(&converter)) || !converter) {
        return false;
    }

    if (FAILED(converter->Initialize(
            source.Get(),
            GUID_WICPixelFormat32bppRGBA,
            WICBitmapDitherTypeNone,
            nullptr,
            0.0,
            WICBitmapPaletteTypeCustom))) {
        return false;
    }

    UINT width = 0;
    UINT height = 0;
    if (FAILED(converter->GetSize(&width, &height)) || width == 0 || height == 0) {
        return false;
    }

    const UINT stride = width * 4u;
    const UINT bufferSize = stride * height;
    std::vector<uint8_t> rgba(bufferSize);
    if (FAILED(converter->CopyPixels(nullptr, stride, bufferSize, rgba.data()))) {
        return false;
    }

    out.rgba = std::move(rgba);
    out.width = width;
    out.height = height;
    return true;
}

}  // namespace

namespace cici_image_detail {

bool decodeImageFilePlatform(const std::u8string& path, DecodedImage& out) {
    if (path.empty()) {
        return false;
    }

    ScopedComInit com;
    if (!com.ok()) {
        return false;
    }

    ComPtr<IWICImagingFactory> factory;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                                IID_PPV_ARGS(&factory))) || !factory) {
        return false;
    }

    const std::wstring widePath = std::filesystem::path(path).wstring();
    ComPtr<IWICBitmapDecoder> decoder;
    if (FAILED(factory->CreateDecoderFromFilename(
            widePath.c_str(), nullptr, GENERIC_READ,
            WICDecodeMetadataCacheOnLoad, &decoder)) || !decoder) {
        return false;
    }

    return decodeFrame(factory.Get(), decoder.Get(), out);
}

bool decodeImageMemoryPlatform(const uint8_t* data, size_t size, DecodedImage& out) {
    if (!data || size == 0) {
        return false;
    }

    ScopedComInit com;
    if (!com.ok()) {
        return false;
    }

    ComPtr<IWICImagingFactory> factory;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                                IID_PPV_ARGS(&factory))) || !factory) {
        return false;
    }

    ComPtr<IWICStream> stream;
    if (FAILED(factory->CreateStream(&stream)) || !stream) {
        return false;
    }
    if (FAILED(stream->InitializeFromMemory(
            const_cast<BYTE*>(reinterpret_cast<const BYTE*>(data)),
            static_cast<DWORD>(size)))) {
        return false;
    }

    ComPtr<IWICBitmapDecoder> decoder;
    if (FAILED(factory->CreateDecoderFromStream(
            stream.Get(), nullptr, WICDecodeMetadataCacheOnLoad, &decoder)) || !decoder) {
        return false;
    }

    return decodeFrame(factory.Get(), decoder.Get(), out);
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

    ScopedComInit com;
    if (!com.ok()) {
        return false;
    }

    ComPtr<IWICImagingFactory> factory;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                                IID_PPV_ARGS(&factory))) || !factory) {
        return false;
    }

    ComPtr<IWICStream> stream;
    if (FAILED(factory->CreateStream(&stream)) || !stream) {
        return false;
    }
    if (FAILED(stream->InitializeFromFilename(fsPath.wstring().c_str(), GENERIC_WRITE))) {
        return false;
    }

    const GUID containerGuid = (format == ImageEncodeFormat::Jpeg)
        ? GUID_ContainerFormatJpeg
        : GUID_ContainerFormatPng;
    ComPtr<IWICBitmapEncoder> encoder;
    if (FAILED(factory->CreateEncoder(containerGuid, nullptr, &encoder)) || !encoder) {
        return false;
    }
    if (FAILED(encoder->Initialize(stream.Get(), WICBitmapEncoderNoCache))) {
        return false;
    }

    ComPtr<IWICBitmapFrameEncode> frame;
    ComPtr<IPropertyBag2> props;
    if (FAILED(encoder->CreateNewFrame(&frame, &props)) || !frame) {
        return false;
    }

    if (format == ImageEncodeFormat::Jpeg && props) {
        PROPBAG2 option{};
        option.pstrName = const_cast<LPOLESTR>(L"ImageQuality");
        VARIANT varValue;
        VariantInit(&varValue);
        varValue.vt = VT_R4;
        varValue.fltVal = static_cast<float>(jpegQuality) / 100.0f;
        props->Write(1, &option, &varValue);
    }

    if (FAILED(frame->Initialize(props.Get()))) {
        return false;
    }
    if (FAILED(frame->SetSize(width, height))) {
        return false;
    }

    const UINT stride = width * 4u;
    const UINT bufferSize = stride * height;
    ComPtr<IWICBitmap> bitmap;
    if (FAILED(factory->CreateBitmapFromMemory(
            width, height, GUID_WICPixelFormat32bppRGBA, stride, bufferSize,
            const_cast<BYTE*>(reinterpret_cast<const BYTE*>(rgba)), &bitmap)) || !bitmap) {
        return false;
    }

    WICPixelFormatGUID targetFormat = (format == ImageEncodeFormat::Jpeg)
        ? GUID_WICPixelFormat24bppBGR
        : GUID_WICPixelFormat32bppBGRA;
    if (FAILED(frame->SetPixelFormat(&targetFormat))) {
        return false;
    }

    ComPtr<IWICFormatConverter> converter;
    if (FAILED(factory->CreateFormatConverter(&converter)) || !converter) {
        return false;
    }
    if (FAILED(converter->Initialize(
            bitmap.Get(), targetFormat, WICBitmapDitherTypeNone, nullptr, 0.0,
            WICBitmapPaletteTypeCustom))) {
        return false;
    }

    if (FAILED(frame->WriteSource(converter.Get(), nullptr))) {
        return false;
    }
    if (FAILED(frame->Commit())) {
        return false;
    }
    return SUCCEEDED(encoder->Commit());
}

}  // namespace cici_image_detail
