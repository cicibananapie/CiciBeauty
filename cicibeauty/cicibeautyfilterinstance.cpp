// SPDX-FileCopyrightText: BANANAPIE LIMITED
// SPDX-License-Identifier: GPL-2.0-or-later
// See LICENSES/GPL-2.0-or-later.txt for the full license text.

#include "cicibeautyfilterinstance.h"

#include <algorithm>
#include <obs.h>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "cicibeautyapp.h"
#include "lumaclient.h"
#include "gpuvideoclient.h"
#include "protocol/settings.h"
#include "log.h"
#include "nlohmann/json.hpp"
#include "obsinfo.h"
#include "settingconfig.h"
#include "statistics/eventid.h"
#include "statistics/cicireport.h"

namespace {

std::u8string obsSourceUuid(obs_source_t* source) {
    const char8_t* uuid = source != nullptr ? to_u8(obs_source_get_uuid(source)) : nullptr;
    return uuid != nullptr ? std::u8string(uuid) : std::u8string();
}

std::u8string obsSourceType(obs_source_t* source) {
    const char8_t* type = source != nullptr ? to_u8(obs_source_get_id(source)) : nullptr;
    return type != nullptr ? std::u8string(type) : std::u8string();
}

std::u8string obsSourceTypeByUuid(std::u8string_view sourceUuid) {
    if (sourceUuid.empty()) {
        return {};
    }

    const std::u8string uuid(sourceUuid);
    obs_source_t* source = obs_get_source_by_uuid(to_char(uuid));
    if (source == nullptr) {
        return {};
    }

    const std::u8string sourceType = obsSourceType(source);
    obs_source_release(source);
    return sourceType;
}

} // namespace

CiciBeautyFilterInstance::CiciBeautyFilterInstance(CiciBeautyApp* app, obs_source_t* filterSource)
    : app_(app), filterUuid_(obsSourceUuid(filterSource)) {

    obsInfo_ = std::make_unique<ObsInfo>();
    obsInfo_->registerObserver(this);
    filterSource_ = filterSource;
    video_ = std::make_unique<GpuVideoClient>();

    LogInfo << "CiciBeautyFilterInstance created filter_uuid=" << filterUuid_ << logEnd;
}

CiciBeautyFilterInstance::~CiciBeautyFilterInstance() {
    detachObsBindings();
    obsInfo_->unregisterObserver(this);
    LogInfo << "CiciBeautyFilterInstance destroyed filter_uuid=" << filterUuid_ << logEnd;
}

void CiciBeautyFilterInstance::onVideoRender() {
    auto* target = obs_filter_get_target(filterSource_);
    const uint32_t w = target ? obs_source_get_base_width(target) : 0;
    const uint32_t h = target ? obs_source_get_base_height(target) : 0;
    if (w && h) {
        obsInfo_->setFrameSize(w, h);
        if (!cameraOpenReported_.exchange(true)) {
            const auto id = sourceUuid();
            CiciReport::reportEvent(app_, KEVT_APP_CAMERA_OPEN_SUCCESS, nlohmann::json::object({
                {"source_uuid", to_char(id)}, {"source_type", to_char(obsSourceTypeByUuid(id))},
                {"width", w}, {"height", h}}));
        }
    }
    auto client = app_->luma();
    if (!client || !client->connectionId() || !working_.load()) {
        obs_source_skip_video_filter(filterSource_);
        return;
    }
    video_->render(filterSource_, canvasTransform_.load(std::memory_order_relaxed));
}

void CiciBeautyFilterInstance::onFilterRemove() {
    const std::u8string parentUuid = sourceUuid();
    LogInfo << "CiciBeautyFilterInstance::onFilterRemove source_uuid=" << parentUuid << " filter_uuid=" << filterUuid_
            << logEnd;
    detachObsBindings();
}

void CiciBeautyFilterInstance::onFilterAdd(obs_source_t* source) {
    const std::u8string parentUuid = obsSourceUuid(source);
    LogInfo << "CiciBeautyFilterInstance::onFilterAdd source_uuid=" << parentUuid << " filter_uuid=" << filterUuid_
            << logEnd;
    {
        std::lock_guard<std::mutex> guard(lifecycleMutex_);
        parentUuid_ = parentUuid;
    }
    // Binding can notify onHVModeChanged(), which reads the source UUID under the same lock.
    obsInfo_->bindSource(source);
    const auto videoChannel = video_->start();
    if (videoChannel.empty()) {
        working_.store(false);
        LogError << "Failed to start instance video channel" << logEnd;
        return;
    }
    nlohmann::json fields = {{"sourceType", to_json(obsSourceType(source))},
                             {"videoChannel", to_json(videoChannel)}};
#if CICI_OS_MACOS
#elif CICI_OS_WINDOWS
    fields["adapterLuid"] = video_->adapterLuid();
#else
#error "Unsupported platform"
#endif
    if (auto client = app_->luma()) {
        working_.store(client->postMsg(cici::protocol::instanceMessage("instance.create", parentUuid, fields)));
    }
    onHVModeChanged(obsInfo_->hvMode());
    onCanvasTransformChanged(obsInfo_->canvasTransform());
}

void CiciBeautyFilterInstance::setPendingApplyTrigger(const std::u8string& trigger) {
    std::lock_guard<std::mutex> guard(triggerMutex_);
    pendingApplyTrigger_ = trigger;
}

void CiciBeautyFilterInstance::setPendingRemoveTrigger(const std::u8string& trigger) {
    std::lock_guard<std::mutex> guard(triggerMutex_);
    pendingRemoveTrigger_ = trigger;
}

CiciBeautyApp* CiciBeautyFilterInstance::app() const {
    return app_;
}

const std::u8string& CiciBeautyFilterInstance::filterUuid() const {
    return filterUuid_;
}

ObsInfo* CiciBeautyFilterInstance::obsInfo() const {
    return obsInfo_.get();
}

std::u8string CiciBeautyFilterInstance::sourceUuid() const {
    std::lock_guard<std::mutex> guard(lifecycleMutex_);
    return parentUuid_;
}

void CiciBeautyFilterInstance::detachObsBindings() {
    std::u8string parentUuid;
    bool wasWorking;
    {
        std::lock_guard<std::mutex> guard(lifecycleMutex_);
        wasWorking = working_.exchange(false);
        parentUuid = std::exchange(parentUuid_, std::u8string{});
    }
    // Rendering already holds the OBS graphics lock when it reads sourceUuid().
    // Never hold lifecycleMutex_ while stopping video (which takes that lock),
    // sending IPC, or disconnecting OBS listeners. Taking the UUID above also
    // ensures repeated detach calls send instance.destroy at most once.
    video_->stop();
    if (wasWorking && !parentUuid.empty()) {
        if (auto client = app_->luma()) {
            client->postMsg(cici::protocol::instanceMessage("instance.destroy", parentUuid));
        }
    }
    obsInfo_->unbindSource();
}

void CiciBeautyFilterInstance::onCanvasTransformChanged(const ObsInfo::CanvasTransform& transform) {
    uint32_t rotation = transform.rotation_ == ObsInfo::Rotate_90    ? 90
                        : transform.rotation_ == ObsInfo::Rotate_180 ? 180
                        : transform.rotation_ == ObsInfo::Rotate_270 ? 270
                                                                     : 0;
    canvasTransform_.store(rotation | (uint32_t(transform.flipHorizontal_) << 16) |
                               (uint32_t(transform.flipVertical_) << 17),
                           std::memory_order_relaxed);
}

std::u8string CiciBeautyFilterInstance::consumePendingApplyTrigger(const std::u8string& defaultTrigger) {
    std::lock_guard<std::mutex> guard(triggerMutex_);
    std::u8string trigger = std::move(pendingApplyTrigger_);
    pendingApplyTrigger_.clear();
    return trigger.empty() ? defaultTrigger : trigger;
}

std::u8string CiciBeautyFilterInstance::consumePendingRemoveTrigger(const std::u8string& defaultTrigger) {
    std::lock_guard<std::mutex> guard(triggerMutex_);
    std::u8string trigger = std::move(pendingRemoveTrigger_);
    pendingRemoveTrigger_.clear();
    return trigger.empty() ? defaultTrigger : trigger;
}

void CiciBeautyFilterInstance::queryEffectParamValues(
    LumaRequestScope& requests, const std::vector<std::u8string>& paths,
    std::function<void(const nlohmann::json&)> callback, bool defaultOnly) const {
    if (!working_.load()) {
        callback(nlohmann::json::object());
        return;
    }
    auto queryPaths = nlohmann::json::array();
    for (const auto& path : paths) {
        queryPaths.push_back(to_json(path));
    }
    requests.callAsync(app_,
        u8"params", "instance.queryParamValues",
        {{"instanceId", to_json(sourceUuid())}, {"paths", std::move(queryPaths)}, {"defaultOnly", defaultOnly}},
        [callback = std::move(callback)](cici::protocol::CallResult result) {
            const auto values = result.body.find("values");
            if (!result.ok() || values == result.body.end() || !values->is_object() ||
                !std::all_of(values->begin(), values->end(), [](const auto& value) {
                    return value.is_number_integer();
                })) {
                LogWarn << "query effect parameters failed, status=" << static_cast<int>(result.status) << logEnd;
                callback(nlohmann::json::object());
                return;
            }
            callback(*values);
        });
}
void CiciBeautyFilterInstance::canActivateEffect(
    QObject* owner, uint64_t id, std::function<void(bool, const nlohmann::json&)> callback) const {
    const auto instanceId = sourceUuid();
    auto client = app_->luma();
    if (!client || !working_.load()) {
        callback(false, nlohmann::json::array());
        return;
    }
    client->callAsync(
        owner, "instance.canActivateEffect", {{"instanceId", to_json(instanceId)}, {"effectId", id}},
        [callback = std::move(callback)](cici::protocol::CallResult result) {
            const auto& body = result.body;
            if (!result.ok() || !body.contains("allowed") || !body["allowed"].is_boolean() ||
                !body.contains("disablePatch") || !body["disablePatch"].is_array() ||
                body["allowed"].get<bool>() != body["disablePatch"].empty()) {
                LogWarn << "query effect conflict failed, status=" << static_cast<int>(result.status) << logEnd;
                callback(false, nlohmann::json::array());
                return;
            }
            callback(body["allowed"].get<bool>(), body["disablePatch"]);
        });
}
void CiciBeautyFilterInstance::retryEffectPackageDownload(uint64_t id) {
    const auto instanceId = sourceUuid();
    if (auto client = app_->luma(); client && working_.load()) {
        client->postMsg(
            cici::protocol::instanceMessage("instance.retryPackage", instanceId, {{"effectId", id}}));
    }
}
void CiciBeautyFilterInstance::applySettingPatch(const nlohmann::json& patch) {
    if (!working_.load()) {
        return;
    }
    auto* settings = app_->settingConfig();
    const auto id = sourceUuid();
    if (id.empty()) {
        return;
    }
    settings->applyPatch(id, patch);
}
void CiciBeautyFilterInstance::onHVModeChanged(ObsInfo::HVMode mode) {
    const auto instanceId = sourceUuid();
    if (auto client = app_->luma()) {
        if (working_.load()) {
            client->postMsg(
                cici::protocol::instanceMessage("instance.setMode", instanceId, {{"mode", static_cast<uint32_t>(mode)}}));
        }
    }
}
