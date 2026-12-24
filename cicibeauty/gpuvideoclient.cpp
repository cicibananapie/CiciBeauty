// SPDX-FileCopyrightText: BANANAPIE LIMITED
// SPDX-License-Identifier: GPL-2.0-or-later
#include "gpuvideoclient.h"
#include "uuid.h"
#include "log.h"
#include <algorithm>
#include <cerrno>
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

bool copyMacTexture(GLuint& copyFbo, gs_texture_t* dst, bool dstIsIOSurface, gs_texture_t* src,
                    bool srcIsIOSurface) {
    if (!dst || !src) {
        return false;
    }
    if (gs_texture_get_color_format(dst) == gs_texture_get_color_format(src)) {
        gs_copy_texture(dst, src);
        return true;
    }
    const auto* srcObj = static_cast<const GLuint*>(gs_texture_get_obj(src));
    const auto* dstObj = static_cast<const GLuint*>(gs_texture_get_obj(dst));
    if (!srcObj || !dstObj || !*srcObj || !*dstObj) {
        return false;
    }
    const GLenum srcTarget = srcIsIOSurface ? GL_TEXTURE_RECTANGLE : GL_TEXTURE_2D;
    const GLenum dstTarget = dstIsIOSurface ? GL_TEXTURE_RECTANGLE : GL_TEXTURE_2D;
    const GLenum dstBindingQuery = dstIsIOSurface ? GL_TEXTURE_BINDING_RECTANGLE : GL_TEXTURE_BINDING_2D;
    const auto width = static_cast<GLsizei>(gs_texture_get_width(dst));
    const auto height = static_cast<GLsizei>(gs_texture_get_height(dst));

    if (!copyFbo) {
        glGenFramebuffers(1, &copyFbo);
        if (!copyFbo) {
            return false;
        }
    }

    GLint prevReadFbo = 0;
    GLint prevReadBuf = 0;
    GLint prevDstTex = 0;
    glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &prevReadFbo);
    glGetIntegerv(GL_READ_BUFFER, &prevReadBuf);
    glGetIntegerv(dstBindingQuery, &prevDstTex);

    glBindFramebuffer(GL_READ_FRAMEBUFFER, copyFbo);
    glFramebufferTexture2D(GL_READ_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, srcTarget, *srcObj, 0);
    glReadBuffer(GL_COLOR_ATTACHMENT0);
    const bool complete = glCheckFramebufferStatus(GL_READ_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
    if (!complete) {
        LogWarn << "copyMacTexture FBO incomplete status=" << glCheckFramebufferStatus(GL_READ_FRAMEBUFFER)
                << " srcIOSurf=" << srcIsIOSurface << " dstIOSurf=" << dstIsIOSurface
                << " srcFmt=" << static_cast<int>(gs_texture_get_color_format(src))
                << " dstFmt=" << static_cast<int>(gs_texture_get_color_format(dst)) << logEnd;
    }
    if (complete) {
        glBindTexture(dstTarget, *dstObj);
        glCopyTexSubImage2D(dstTarget, 0, 0, 0, 0, 0, width, height);
        glBindTexture(dstTarget, static_cast<GLuint>(prevDstTex));
    }
    glFramebufferTexture2D(GL_READ_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, srcTarget, 0, 0);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, static_cast<GLuint>(prevReadFbo));
    if (prevReadFbo != 0) {
        glReadBuffer(static_cast<GLenum>(prevReadBuf));
    }
    return complete;
}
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

void drawFilterInput(obs_source_t* filter, uint32_t width, uint32_t height) {
    struct vec4 clear {};
    gs_clear(GS_CLEAR_COLOR, &clear, 0, 0);
    gs_ortho(0, float(width), 0, float(height), -100, 100);
    constexpr enum gs_color_space kPreferredSpaces[] = {GS_CS_SRGB, GS_CS_SRGB_16F, GS_CS_709_EXTENDED};
    auto* target = obs_filter_get_target(filter);
    const auto sourceSpace =
        target ? obs_source_get_color_space(target, std::size(kPreferredSpaces), kPreferredSpaces) : GS_CS_SRGB;
    const bool needsLinearSrgb = sourceSpace != GS_CS_SRGB;
    const bool previousLinear = needsLinearSrgb ? gs_set_linear_srgb(true) : false;
    const bool previousFramebufferSrgb = needsLinearSrgb ? gs_framebuffer_srgb_enabled() : false;
    if (needsLinearSrgb) {
        gs_enable_framebuffer_srgb(true);
    }
    gs_blend_state_push();
    gs_blend_function(GS_BLEND_ONE, GS_BLEND_INVSRCALPHA);
    // Draw the source and the remaining filter chain without re-entering this filter.
    obs_source_skip_video_filter(filter);
    gs_blend_state_pop();
    if (needsLinearSrgb) {
        gs_enable_framebuffer_srgb(previousFramebufferSrgb);
        gs_set_linear_srgb(previousLinear);
    }
}

#if CICI_OS_MACOS
#elif CICI_OS_WINDOWS
void drawIntoSharedInput(obs_source_t* filter, gs_texture_t* input, gs_texture_t* previousTarget,
                         uint32_t width, uint32_t height) {
    // Mirror gs_texrender_begin/end, using the renderable slot already owned by this writer.
    auto* previousDepth = gs_get_zstencil_target();
    const auto previousSpace = gs_get_color_space();
    gs_viewport_push();
    gs_projection_push();
    gs_matrix_push();
    gs_matrix_identity();
    gs_set_render_target_with_color_space(input, nullptr, GS_CS_SRGB);
    gs_set_viewport(0, 0, width, height);

    drawFilterInput(filter, width, height);

    gs_set_render_target_with_color_space(previousTarget, previousDepth, previousSpace);
    gs_matrix_pop();
    gs_projection_pop();
    gs_viewport_pop();
}
#else
#error "Unsupported platform"
#endif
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
                gs_texture_get_height(outputs[i]) != height) {
                return false;
            }
            const auto format = gs_texture_get_color_format(outputs[i]);
#if CICI_OS_MACOS
            // OBS 30/31 reports GS_BGRA for BGRA IOSurface textures; OBS 32/33 may report
            // GS_BGRA_UNORM or raw GL_BGRA (0x80E1) due to an upstream libobs-opengl bug.
            const bool compatibleFormat = format == GS_BGRA || format == GS_BGRA_UNORM ||
                                          static_cast<uint32_t>(format) == GL_BGRA;
#elif CICI_OS_WINDOWS
            // OBS distinguishes typeless RGBA resources from MRE's UNORM resources.
            // Both support the same RGBA8 copy into the local display texture.
            const bool compatibleFormat = format == GS_RGBA || format == GS_RGBA_UNORM;
#else
#error "Unsupported platform"
#endif
            if (!compatibleFormat) {
                LogWarn << "importOutput incompatible format=" << static_cast<int>(format) << logEnd;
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
#if CICI_OS_MACOS
    if (capture_) {
        gs_texrender_destroy(std::exchange(capture_, nullptr));
    }
    if (copyFbo_) {
        GLuint fbo = std::exchange(copyFbo_, 0);
        glDeleteFramebuffers(1, &fbo);
    }
#elif CICI_OS_WINDOWS
#else
#error "Unsupported platform"
#endif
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
        stats = {submitted_, completed_, inputDropped_, resultsSkipped_};
        submitted_ = completed_ = inputDropped_ = resultsSkipped_ = 0;
    }
    if (stats.submitted) {
        LogInfo << "GPU video submitted=" << stats.submitted << " completed=" << stats.completed
                << " input_dropped=" << stats.inputDropped << " results_skipped=" << stats.resultsSkipped << logEnd;
    }
}
GpuVideoClient::Statistics GpuVideoClient::statistics() {
    ObsGraphicsScope graphics;
    return {submitted_, completed_, inputDropped_, resultsSkipped_};
}
void GpuVideoClient::draw(obs_source_t* filter, uint32_t width, uint32_t height) {
    if (!displayed_) {
        obs_source_skip_video_filter(filter);
        return;
    }
    auto* effect = obs_get_base_effect(OBS_EFFECT_DEFAULT);
    gs_blend_state_push();
    gs_blend_function_separate(GS_BLEND_SRCALPHA, GS_BLEND_INVSRCALPHA, GS_BLEND_ONE, GS_BLEND_INVSRCALPHA);
    gs_effect_set_texture(gs_effect_get_param_by_name(effect, "image"), displayed_);
    while (gs_effect_loop(effect, "Draw")) {
        gs_draw_sprite(displayed_, 0, width, height);
    }
    gs_blend_state_pop();
}
void GpuVideoClient::receiveResults() {
    const auto count = current_->output.readableCount();
    uint64_t sequence = current_->lastPresented;
    for (uint32_t i = 0; i < count; ++i) {
        if (current_->output.acquireRead() != SHMFrame::Result::Success) {
            return;
        }
        GpuMessage m;
        const bool valid = readGpuMessage(current_->output.readView(), m) && m.kind == GpuMessageKind::Result &&
                           m.backend == kBackend && m.frame.width == current_->width &&
                           m.frame.height == current_->height && m.frame.rotation == (transform_ & 0xffff) &&
                           m.frame.flipHorizontal == ((transform_ >> 16) & 1) &&
                           m.frame.flipVertical == ((transform_ >> 17) & 1) && m.frame.sequence > sequence &&
                           m.frame.sequence <= current_->lastSubmitted && m.adapter == current_->adapter;
        if (!valid) {
            current_->output.releaseRead();
            close();
            return;
        }
        sequence = m.frame.sequence;
        if (i + 1 < count) {
            current_->output.releaseRead();
            ++resultsSkipped_;
            continue;
        }
        if (!current_->importOutput(m)) {
            current_->output.releaseRead();
            close();
            return;
        }
#if CICI_OS_MACOS
#elif CICI_OS_WINDOWS
        const auto acquired = gs_texture_acquire_sync(current_->outputs[m.slot], 0, 0);
        if (acquired != 0) {
            current_->output.releaseRead();
            if (acquired == ETIMEDOUT) {
                ++resultsSkipped_;
            } else {
                close();
            }
            return;
        }
#else
#error "Unsupported platform"
#endif
        const bool replace = !displayed_ || gs_texture_get_width(displayed_) != current_->width ||
                             gs_texture_get_height(displayed_) != current_->height;
        auto* destination = replace
                                ? gs_texture_create(current_->width, current_->height, kFormat, 1, nullptr,
                                                    GS_RENDER_TARGET)
                                : displayed_;
        bool ok = true;
        if (destination) {
#if CICI_OS_MACOS
            ok = copyMacTexture(copyFbo_, destination, false, current_->outputs[m.slot], true);
#elif CICI_OS_WINDOWS
            gs_copy_texture(destination, current_->outputs[m.slot]);
#else
#error "Unsupported platform"
#endif
        }
#if CICI_OS_MACOS
        glFinish(); // Complete the shared-texture read before releasing its lease.
#elif CICI_OS_WINDOWS
        ok = gs_texture_release_sync(current_->outputs[m.slot], 0) == 0;
#else
#error "Unsupported platform"
#endif
        current_->output.releaseRead();
        if (!ok) {
            if (replace && destination) {
                gs_texture_destroy(destination);
            }
            close();
            return;
        }
        if (!destination) {
            ++resultsSkipped_; // Keep the existing cache if allocation failed.
            return;
        }
        if (replace) {
            if (displayed_) {
                gs_texture_destroy(displayed_);
            }
            displayed_ = destination;
        }
        current_->lastPresented = m.frame.sequence;
        ++completed_;
    }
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
    submitInput(filter, w, h, transform);
    std::erase_if(retired_, [](const auto& p) {
        return p->input.isDrained();
    });
    if (current_) {
        receiveResults();
    }
    if (!current_) {
        obs_source_skip_video_filter(filter);
        return;
    }
    draw(filter, w, h);
}

void GpuVideoClient::submitInput(obs_source_t* filter, uint32_t w, uint32_t h, uint32_t transform) {
    const auto tick = obs_get_video_frame_time();
    if (tick_ == tick && current_->width == w && current_->height == h && transform_ == transform) {
        return;
    }
#if CICI_OS_MACOS
#elif CICI_OS_WINDOWS
    auto* previousTarget = gs_get_render_target();
    // OBS does not expose the active cube face for restoration. Leave that pass intact.
    if (previousTarget && gs_get_texture_type(previousTarget) != GS_TEXTURE_2D) {
        return;
    }
#else
#error "Unsupported platform"
#endif
    tick_ = tick;
    if (current_->width != w || current_->height != h || transform_ != transform) {
        std::span<uint8_t> write;
        if (current_->input.acquireWrite(write) != SHMFrame::Result::Success) {
            return;
        }
        auto next = createPair(w, h);
        if (!next) {
            current_->input.cancelWrite();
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
        // The reserved input slot bounds remaining frames plus in-flight work
        // to kGpuSlots. Free existing outputs so the worker can reach Switch.
        const auto count = current_->output.readableCount();
        for (uint32_t i = 0; i < count; ++i) {
            if (current_->output.acquireRead() != SHMFrame::Result::Success) {
                break;
            }
            current_->output.releaseRead();
        }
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
#if CICI_OS_MACOS
        if (capture_) {
            gs_texrender_destroy(std::exchange(capture_, nullptr));
        }
#elif CICI_OS_WINDOWS
#else
#error "Unsupported platform"
#endif
    }
    std::span<uint8_t> write;
    if (current_->input.acquireWrite(write) == SHMFrame::Result::Success) {
        const auto slot = current_->nextInput;
        auto* input = current_->inputs[slot];
#if CICI_OS_MACOS
        if (!capture_) {
            capture_ = gs_texrender_create(kFormat, GS_ZS_NONE);
        }
        gs_texrender_reset(capture_);
        bool ok = gs_texrender_begin(capture_, w, h);
        if (ok) {
            drawFilterInput(filter, w, h);
            gs_texrender_end(capture_);
            ok = copyMacTexture(copyFbo_, input, true, gs_texrender_get_texture(capture_), false);
            glFinish(); // publish only after IOSurface writes finish
        }
#elif CICI_OS_WINDOWS
        const auto acquired = gs_texture_acquire_sync(input, 0, 0);
        if (acquired != 0) {
            current_->input.cancelWrite();
            if (acquired == ETIMEDOUT) {
                ++inputDropped_;
            } else {
                close();
            }
            return;
        }
        drawIntoSharedInput(filter, input, previousTarget, w, h);
        const bool ok = gs_texture_release_sync(input, 0) == 0;
#else
#error "Unsupported platform"
#endif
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
            return;
        }
    } else {
        ++inputDropped_;
    }
}
