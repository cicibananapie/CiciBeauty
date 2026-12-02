// SPDX-FileCopyrightText: BANANAPIE LIMITED
// SPDX-License-Identifier: GPL-2.0-or-later
#include "gpuvideoclient.h"
#include "uuid.h"
#include "log.h"
#include <algorithm>
#include <cstring>
#include <utility>
#if CICI_OS_MACOS
#define GL_SILENCE_DEPRECATION
#include <OpenGL/gl3.h>
#include <IOSurface/IOSurface.h>
#elif CICI_OS_WINDOWS
#include "dxgiutils.h"
#include <dxgi.h>
#include <wrl/client.h>
#else
#error "Unsupported platform"
#endif

using namespace cici::protocol;
namespace {
constexpr std::size_t kRetiredPairLogThreshold = 3;

#if CICI_OS_MACOS
constexpr auto kFormat = GS_BGRA;
constexpr auto kBackend = GpuBackend::IOSurface;
#elif CICI_OS_WINDOWS
constexpr auto kFormat = GS_RGBA;
constexpr auto kBackend = GpuBackend::D3D11;
#else
#error "Unsupported platform"
#endif

class ObsGraphicsScope {
public:
    ObsGraphicsScope() {
        obs_enter_graphics();
    }
    ~ObsGraphicsScope() {
        obs_leave_graphics();
    }
    ObsGraphicsScope(const ObsGraphicsScope&) = delete;
    ObsGraphicsScope& operator=(const ObsGraphicsScope&) = delete;
};
} // namespace
struct GpuVideoClient::Pair {
    SHMFrame input, output;
    std::u8string channel;
    uint32_t width = 0, height = 0, nextInput = 0;
    uint64_t adapter = 0;
    gs_texture_t* inputs[kGpuSlots]{};
    gs_texture_t* outputs[kGpuSlots]{};
    uint32_t handles[kGpuSlots]{};
    uint64_t lastSubmitted = 0, lastPresented = 0;
#if CICI_OS_MACOS
    IOSurfaceRef surfaces[kGpuSlots]{};
#elif CICI_OS_WINDOWS
#else
#error "Unsupported platform"
#endif
    ~Pair() {
        for (auto t : inputs) {
            if (t) {
                gs_texture_destroy(t);
            }
        }
        for (auto t : outputs) {
            if (t) {
                gs_texture_destroy(t);
            }
        }
#if CICI_OS_MACOS
        for (auto s : surfaces) {
            if (s) {
                CFRelease(s);
            }
        }
#elif CICI_OS_WINDOWS
#else
#error "Unsupported platform"
#endif
    }
    bool importOutput(const GpuMessage& m) {
        if (outputs[0]) {
            return true;
        }
        if (m.adapter != adapter) {
            return false;
        }
        for (uint32_t i = 0; i < kGpuSlots; ++i) {
            if (!m.handles[i] || m.handles[i] == UINT32_MAX) {
                return false;
            }
#if CICI_OS_MACOS
            auto surface = IOSurfaceLookup(m.handles[i]);
            if (!surface) {
                return false;
            }
            outputs[i] = gs_texture_create_from_iosurface(surface);
            CFRelease(surface);
#elif CICI_OS_WINDOWS
            outputs[i] = gs_texture_open_shared(m.handles[i]);
#else
#error "Unsupported platform"
#endif
            if (!outputs[i] || gs_texture_get_width(outputs[i]) != width ||
                gs_texture_get_height(outputs[i]) != height || gs_texture_get_color_format(outputs[i]) != kFormat) {
                return false;
            }
        }
        return true;
    }
};

std::unique_ptr<GpuVideoClient::Pair> GpuVideoClient::createPair(uint32_t width, uint32_t height) {
    auto p = std::make_unique<Pair>();
    auto name = CiciUUID::generate();
    std::erase(name, u8'-');
    p->channel = u8"v" + name.substr(0, 20);
    p->width = width;
    p->height = height;
    if (!p->input.create(p->channel + u8"i", kGpuSlots, sizeof(GpuMessage)) ||
        !p->output.create(p->channel + u8"o", kGpuSlots, sizeof(GpuMessage))) {
        return {};
    }
    if (!width || !height) {
        return p;
    }
    for (uint32_t i = 0; i < kGpuSlots; ++i) {
#if CICI_OS_MACOS
        auto props =
            CFDictionaryCreateMutable(nullptr, 0, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
        const auto set = [&](CFStringRef key, int value) {
            auto n = CFNumberCreate(nullptr, kCFNumberIntType, &value);
            CFDictionarySetValue(props, key, n);
            CFRelease(n);
        };
        set(kIOSurfaceWidth, width);
        set(kIOSurfaceHeight, height);
        set(kIOSurfaceBytesPerElement, 4);
        set(kIOSurfacePixelFormat, 0x42475241);
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
        CFDictionarySetValue(props, kIOSurfaceIsGlobal, kCFBooleanTrue);
#pragma clang diagnostic pop
        p->surfaces[i] = IOSurfaceCreate(props);
        CFRelease(props);
        if (!p->surfaces[i]) {
            return {};
        }
        p->inputs[i] = gs_texture_create_from_iosurface(p->surfaces[i]);
        p->handles[i] = IOSurfaceGetID(p->surfaces[i]);
#elif CICI_OS_WINDOWS
        p->inputs[i] = gs_texture_create(width, height, kFormat, 1, nullptr, GS_RENDER_TARGET | GS_SHARED_KM_TEX);
        if (p->inputs[i]) {
            p->handles[i] = gs_texture_get_shared_handle(p->inputs[i]);
        }
#else
#error "Unsupported platform"
#endif
        if (!p->inputs[i] || !p->handles[i] || p->handles[i] == UINT32_MAX) {
            return {};
        }
    }
    return p;
}
GpuVideoClient::GpuVideoClient() = default;
GpuVideoClient::~GpuVideoClient() {
    stop();
}
void GpuVideoClient::close() {
    if (current_) {
        current_->input.close();
        current_->output.close();
    }
    current_.reset();
    retired_.clear();
    if (capture_) {
        gs_texrender_destroy(std::exchange(capture_, nullptr));
    }
    if (displayed_) {
        gs_texture_destroy(std::exchange(displayed_, nullptr));
    }
    sequence_ = tick_ = 0;
}
std::u8string GpuVideoClient::start() {
    ObsGraphicsScope graphics;
    close();
    adapterLuid_ = 0;
#if CICI_OS_MACOS
#elif CICI_OS_WINDOWS
    if (!cici::getAdapterLuid(static_cast<ID3D11Device*>(gs_get_device_obj()), adapterLuid_)) {
        LogError << "Failed to query OBS adapter LUID" << logEnd;
        return {};
    }
#else
#error "Unsupported platform"
#endif
    current_ = createPair();
    if (current_) {
        current_->adapter = adapterLuid_;
    }
    return current_ ? current_->channel : std::u8string{};
}
uint64_t GpuVideoClient::adapterLuid() {
    ObsGraphicsScope graphics;
    return adapterLuid_;
}
void GpuVideoClient::stop() {
    Statistics stats{};
    {
        ObsGraphicsScope graphics;
        close();
        stats = {submitted_, completed_, timeouts_};
        submitted_ = completed_ = timeouts_ = 0;
    }
    if (stats.submitted) {
        LogInfo << "GPU video submitted=" << stats.submitted << " completed=" << stats.completed
                << " timeouts=" << stats.timeouts << logEnd;
    }
}
GpuVideoClient::Statistics GpuVideoClient::statistics() {
    ObsGraphicsScope graphics;
    return {submitted_, completed_, timeouts_};
}
void GpuVideoClient::draw(obs_source_t* filter) {
    if (!displayed_) {
        obs_source_skip_video_filter(filter);
        return;
    }
    auto* effect = obs_get_base_effect(OBS_EFFECT_DEFAULT);
    gs_blend_state_push();
    gs_blend_function(GS_BLEND_ONE, GS_BLEND_INVSRCALPHA);
    gs_effect_set_texture(gs_effect_get_param_by_name(effect, "image"), displayed_);
    while (gs_effect_loop(effect, "Draw")) {
        gs_draw_sprite(displayed_, 0, 0, 0);
    }
    gs_blend_state_pop();
}
void GpuVideoClient::render(obs_source_t* filter, uint32_t transform) {
    if (!current_) {
        obs_source_skip_video_filter(filter);
        return;
    }
    auto* target = obs_filter_get_target(filter);
    if (!target) {
        return;
    }
    const auto w = obs_source_get_base_width(target), h = obs_source_get_base_height(target);
    const enum gs_color_space preferred[] = {GS_CS_SRGB};
    if (!w || !h || w > 8192 || h > 8192 || obs_source_get_color_space(target, 1, preferred) != GS_CS_SRGB ||
        gs_get_device_type() != (kBackend == GpuBackend::D3D11 ? GS_DEVICE_DIRECT3D_11 : GS_DEVICE_OPENGL)) {
        obs_source_skip_video_filter(filter);
        return;
    }
    if (current_->input.isClosed() || current_->output.isClosed()) {
        close();
        obs_source_skip_video_filter(filter);
        return;
    }
    std::erase_if(retired_, [](const auto& p) {
        return p->input.isDrained();
    });
    const auto tick = obs_get_video_frame_time();
    if (tick_ == tick && current_->width == w && current_->height == h && transform_ == transform) {
        draw(filter);
        return;
    }
    const auto deadline = std::chrono::steady_clock::now() + kGpuWaitBudget;
    tick_ = tick;
    if (current_->width != w || current_->height != h || transform_ != transform) {
        std::span<uint8_t> write;
        if (current_->input.acquireWrite(write) != SHMFrame::Result::Success) {
            obs_source_skip_video_filter(filter);
            return;
        }
        auto next = createPair(w, h);
        if (!next) {
            current_->input.cancelWrite();
            obs_source_skip_video_filter(filter);
            return;
        }
        GpuMessage change;
        change.kind = GpuMessageKind::Switch;
        change.backend = kBackend;
        change.frame.width = w;
        change.frame.height = h;
        change.frame.rotation = transform & 0xffff;
        change.frame.flipHorizontal = (transform >> 16) & 1;
        change.frame.flipVertical = (transform >> 17) & 1;
        change.adapter = adapterLuid_;
        next->adapter = adapterLuid_;
        std::copy(std::begin(next->handles), std::end(next->handles), change.handles);
        std::copy(next->channel.begin(), next->channel.end(), change.channel);
        std::memcpy(write.data(), &change, sizeof(change));
        if (current_->input.commitWrite(sizeof(change)) != SHMFrame::Result::Success) {
            return;
        }
        // All result reads finish their GPU copy before releasing the lease.
        retired_.push_back(std::move(current_));
        if (retired_.size() > kRetiredPairLogThreshold) {
            LogWarn << "GPU video retired pairs pending=" << retired_.size() << " channel=" << next->channel
                    << " width=" << w << " height=" << h << logEnd;
        }
        current_ = std::move(next);
        transform_ = transform;
        if (displayed_) {
            gs_texture_destroy(std::exchange(displayed_, nullptr));
        }
        if (capture_) {
            gs_texrender_destroy(std::exchange(capture_, nullptr));
        }
    }
    const uint64_t previous = current_->lastSubmitted;
    std::span<uint8_t> write;
    if (current_->input.acquireWrite(write) == SHMFrame::Result::Success) {
        bool ok = true;
        const auto slot = current_->nextInput;
#if CICI_OS_MACOS
#elif CICI_OS_WINDOWS
        ok = gs_texture_acquire_sync(current_->inputs[slot], 0, 0) == 0;
#else
#error "Unsupported platform"
#endif
        if (ok) {
            if (!capture_) {
                capture_ = gs_texrender_create(kFormat, GS_ZS_NONE);
            }
            gs_texrender_reset(capture_);
            ok = gs_texrender_begin(capture_, w, h);
            if (ok) {
                struct vec4 clear {};
                gs_clear(GS_CLEAR_COLOR, &clear, 0, 0);
                gs_ortho(0, float(w), 0, float(h), -100, 100);
                // This helper handles default/custom/async target drawing and the
                // remaining filter chain without recursively rendering our filter.
                gs_blend_state_push();
                gs_blend_function(GS_BLEND_ONE, GS_BLEND_INVSRCALPHA);
                obs_source_skip_video_filter(filter);
                gs_blend_state_pop();
                gs_texrender_end(capture_);
                gs_copy_texture(current_->inputs[slot], gs_texrender_get_texture(capture_));
#if CICI_OS_MACOS
                glFinish(); // publish only after IOSurface writes finish
#elif CICI_OS_WINDOWS
                ok = gs_texture_release_sync(current_->inputs[slot], 0) == 0;
#else
#error "Unsupported platform"
#endif
            }
        }
        if (ok) {
            GpuMessage m;
            m.backend = kBackend;
            m.frame.width = w;
            m.frame.height = h;
            m.frame.sequence = ++sequence_;
            m.frame.rotation = transform & 0xffff;
            m.frame.flipHorizontal = (transform >> 16) & 1;
            m.frame.flipVertical = (transform >> 17) & 1;
            m.slot = slot;
            std::memcpy(write.data(), &m, sizeof(m));
            if (current_->input.commitWrite(sizeof(m)) != SHMFrame::Result::Success) {
                close();
                return;
            }
            current_->lastSubmitted = m.frame.sequence;
            current_->nextInput = (slot + 1) % kGpuSlots;
            ++submitted_;
        } else {
            current_->input.cancelWrite();
            close();
            obs_source_skip_video_filter(filter);
            return;
        }
    }
    // Submit N, wait for N-1. Copy results into a local texture so cached display
    // never holds a shared slot and does not depend on later Luma resource reuse.
    for (uint32_t n = 0; previous > current_->lastPresented && n < kGpuSlots; ++n) {
        const auto read = current_->output.acquireReadUntil(deadline);
        if (read == SHMFrame::Result::TimedOut) {
            ++timeouts_;
            break;
        }
        if (read != SHMFrame::Result::Success) {
            break;
        }
        GpuMessage m;
        bool ok = readGpuMessage(current_->output.readView(), m) && m.kind == GpuMessageKind::Result &&
                  m.frame.width == w && m.frame.height == h && m.frame.rotation == (transform & 0xffff) &&
                  m.frame.flipHorizontal == ((transform >> 16) & 1) &&
                  m.frame.flipVertical == ((transform >> 17) & 1) && m.frame.sequence > current_->lastPresented &&
                  m.frame.sequence <= current_->lastSubmitted && current_->importOutput(m);
        if (ok) {
#if CICI_OS_MACOS
#elif CICI_OS_WINDOWS
            const auto remaining = std::chrono::duration_cast<std::chrono::milliseconds>(
                std::max(deadline - std::chrono::steady_clock::now(), std::chrono::steady_clock::duration::zero()));
            ok = gs_texture_acquire_sync(current_->outputs[m.slot], 0, uint32_t(remaining.count())) == 0;
#else
#error "Unsupported platform"
#endif
            if (ok) {
                if (!displayed_) {
                    displayed_ = gs_texture_create(w, h, kFormat, 1, nullptr, GS_RENDER_TARGET);
                }
                ok = displayed_ != nullptr;
                if (ok) {
                    gs_copy_texture(displayed_, current_->outputs[m.slot]);
                }
#if CICI_OS_MACOS
                glFinish(); // consumer read completes before releasing SHM lease
#elif CICI_OS_WINDOWS
                ok = gs_texture_release_sync(current_->outputs[m.slot], 0) == 0 && ok;
#else
#error "Unsupported platform"
#endif
            }
        }
        current_->output.releaseRead();
        if (!ok) {
            close();
            break;
        }
        current_->lastPresented = m.frame.sequence;
        ++completed_;
        if (m.frame.sequence >= previous) {
            break;
        }
    }
    draw(filter);
}
