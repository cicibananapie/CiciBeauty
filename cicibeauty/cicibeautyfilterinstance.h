// SPDX-FileCopyrightText: BANANAPIE LIMITED
// SPDX-License-Identifier: GPL-2.0-or-later
// See LICENSES/GPL-2.0-or-later.txt for the full license text.

#pragma once

#include <stdint.h>

#include <atomic>
#include <memory>
#include <mutex>
#include <string>

#include "modelapp.h"
#include "obsinfo.h"

class CiciBeautyApp;
class GpuVideoClient;
typedef struct obs_source obs_source_t;
struct obs_source_frame;

class CiciBeautyFilterInstance : public FilterModel, private IObsEventCallback {
public:
    CiciBeautyFilterInstance(CiciBeautyApp* app, obs_source_t* filterSource);
    ~CiciBeautyFilterInstance();
    CiciBeautyFilterInstance(const CiciBeautyFilterInstance&) = delete;
    CiciBeautyFilterInstance& operator=(const CiciBeautyFilterInstance&) = delete;
    ObsInfo* obsInfo() const override;
    const std::u8string& filterUuid() const override;
    std::u8string sourceUuid() const override;
    void queryEffectParamValues(LumaRequestScope& requests, const std::vector<std::u8string>& paths,
                                std::function<void(const nlohmann::json&)> callback,
                                bool defaultOnly = false) const override;
    void canActivateEffect(QObject* owner, uint64_t id,
                           std::function<void(bool, const nlohmann::json&)> callback) const override;
    void retryEffectPackageDownload(uint64_t id) override;
    void applySettingPatch(const nlohmann::json& patch) override;

private:
    friend class CiciBeautyApp;
    void onHVModeChanged(ObsInfo::HVMode mode) override; // IObsEventCallback
    void onCanvasTransformChanged(const ObsInfo::CanvasTransform& transform) override;

    void onVideoRender();
    void onFilterRemove();
    void onFilterAdd(obs_source_t* source);

    void setPendingApplyTrigger(const std::u8string& trigger);
    void setPendingRemoveTrigger(const std::u8string& trigger);
    std::u8string consumePendingApplyTrigger(const std::u8string& defaultTrigger);
    std::u8string consumePendingRemoveTrigger(const std::u8string& defaultTrigger);
    CiciBeautyApp* app() const;
    void detachObsBindings();

private:
    CiciBeautyApp* app_ = nullptr;

    const std::u8string filterUuid_;
    std::u8string parentUuid_;
    std::atomic_bool working_ = false;

    std::unique_ptr<ObsInfo> obsInfo_;
    obs_source_t* filterSource_ = nullptr; // OBS owns this source for our callback lifetime.
    std::unique_ptr<GpuVideoClient> video_;
    std::atomic<uint32_t> canvasTransform_{0};

    std::atomic_bool cameraOpenReported_ = false;
    std::u8string pendingApplyTrigger_;
    std::u8string pendingRemoveTrigger_;
    std::mutex triggerMutex_;
    mutable std::mutex lifecycleMutex_;
};
