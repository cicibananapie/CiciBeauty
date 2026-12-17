// SPDX-FileCopyrightText: BANANAPIE LIMITED
// SPDX-License-Identifier: GPL-2.0-or-later
// See LICENSES/GPL-2.0-or-later.txt for the full license text.

#pragma once

#include <stdint.h>
#include <functional>
#include <string>
#include <vector>

#include "nlohmann/json_fwd.hpp"

class LoginLogic;
class EffectCatalog;
class ObsInfo;
class AssetsMgr;
class UpdateClient;
class ISettingConfig;
class SubscriptionController;
class LumaRequestScope;
class LumaAccess;
class QObject;
class QWidget;
enum class SubscriptionUiSource;
namespace CiciRoute {
class FeatureRouter;
}

class FilterModel {
public:
	virtual ~FilterModel() = default;
	virtual const std::u8string& filterUuid() const = 0;
	virtual ObsInfo *obsInfo() const = 0;
	virtual std::u8string sourceUuid() const = 0;
    // Returns resolved path/value pairs; missing parameters are omitted and request failure returns an empty object.
    virtual void queryEffectParamValues(LumaRequestScope& requests, const std::vector<std::u8string>& paths,
                                        std::function<void(const nlohmann::json&)> callback,
                                        bool defaultOnly = false) const = 0;
    // Reports request failure as false with an empty patch.
    virtual void canActivateEffect(QObject* owner, uint64_t effectId,
                                   std::function<void(bool, const nlohmann::json&)> callback) const = 0;
	virtual void retryEffectPackageDownload(uint64_t effectId) = 0;
        virtual void applySettingPatch(const nlohmann::json& patch) = 0;
};

class IFilterModelChangeObserver {
public:
	virtual ~IFilterModelChangeObserver() = default;
	virtual void onFilterModelChanged(FilterModel *oldModel, FilterModel *newModel) = 0;
};

class IEffectConflictResolver {
public:
	virtual ~IEffectConflictResolver() = default;
    virtual void confirmEffectActivation(QWidget* owner, uint64_t effectId,
                                         std::function<void(bool)> complete) = 0;
};

class GlobalModel {
public:
	virtual ~GlobalModel() = default;
	virtual LumaAccess luma() const = 0;
	virtual AssetsMgr *assets() const = 0;
	virtual LoginLogic *loginLogic() const = 0;
	virtual SubscriptionController *subscriptionController() const = 0;
	virtual ISettingConfig *settingConfig() const = 0;
	virtual const EffectCatalog *effectCatalog() const = 0;
	virtual FilterModel *filterModel() = 0;
	virtual bool hasCiciFilterOnSource(const std::u8string &sourceUuid) = 0;
	virtual bool applyCiciFilterToSource(const std::u8string &sourceUuid,
	                                     const std::u8string &trigger) = 0;
	virtual bool removeCiciFilterFromSource(const std::u8string &sourceUuid,
	                                        const std::u8string &trigger) = 0;
	virtual void registerFilterModelChangeObserver(IFilterModelChangeObserver *observer) = 0;
	virtual void unregisterFilterModelChangeObserver(IFilterModelChangeObserver *observer) = 0;
	virtual CiciRoute::FeatureRouter *featureRouter() const = 0;
	virtual void startSubscriptionPurchase(QWidget* parent, SubscriptionUiSource source) = 0;
	virtual void showSubscriptionPurchasePrompt(QWidget* parent, SubscriptionUiSource source) = 0;
};
