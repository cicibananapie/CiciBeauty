// SPDX-FileCopyrightText: BANANAPIE LIMITED
// SPDX-License-Identifier: GPL-2.0-or-later
// See LICENSES/GPL-2.0-or-later.txt for the full license text.

#include "effectcatalog.h"
#include "modelapp.h"

#include <algorithm>
#include <limits>
#include <utility>

#include "log.h"
#include "lumaclient.h"
#include "protocol/catalog.h"

namespace {

// Temporarily unavailable; restore these entries after their AI dependencies are fixed.
bool isTemporarilyHiddenEffect(uint64_t id) {
    return id == 1300024 || id == 1470025;
}

void removeTemporarilyHiddenEffects(nlohmann::json& value) {
    if (value.is_array()) {
        std::erase_if(value.get_ref<nlohmann::json::array_t&>(), [](const auto& item) {
            const auto id = item.find("id");
            return id != item.end() && id->is_number_unsigned() &&
                   isTemporarilyHiddenEffect(id->template get<uint64_t>());
        });
    }
    if (value.is_object() || value.is_array()) {
        for (auto& item : value) {
            removeTemporarilyHiddenEffects(item);
        }
    }
    if (value.is_object() && value.contains("actionGroups")) {
        auto& groups = value["actionGroups"];
        if (groups.is_array()) {
            std::erase_if(groups.get_ref<nlohmann::json::array_t&>(), [](const auto& group) {
                const auto actions = group.find("actions");
                return actions != group.end() && actions->is_array() && actions->empty();
            });
        }
    }
}

} // namespace

EffectCatalog::EffectCatalog(GlobalModel* app) : app_(app) {
    for (const auto* name : cici::protocol::kEffectCatalogNames) {
        catalogs_[name] = nlohmann::json::object();
    }
}

EffectCatalog::~EffectCatalog() {
    if (auto client = app_->luma()) {
        client->removeListener(this);
    }
}

void EffectCatalog::load() {
    requests_.reset();
    auto client = app_->luma();
    if (!client) {
        return;
    }
    client->addListener(
        this,
        {},
        [this]() {
            requests_.reset();
            ready_ = false;
            LogWarn << "effect catalog service disconnected" << logEnd;
        },
        [this]() {
            requests_.callAsync(app_, u8"snapshot", "catalog.getSnapshot", nlohmann::json::object(),
                [this](cici::protocol::CallResult result) {
                    if (!result.ok()) {
                        LogError << "request effect catalog snapshot failed" << logEnd;
                        return;
                    }
                    if (!applySnapshot(result.body)) {
                        LogError << "invalid effect catalog snapshot" << logEnd;
                        return;
                    }
                    ready_ = true;
                    if (ready) {
                        ready();
                    }
                });
        });
}

bool EffectCatalog::applySnapshot(const nlohmann::json& body) {
    const auto catalogs = body.find("catalogs");
    const auto items = body.find("effects");
    if (catalogs == body.end() || !catalogs->is_object() || items == body.end() || !items->is_array()) {
        return false;
    }
    for (const auto* name : cici::protocol::kEffectCatalogNames) {
        const auto value = catalogs->find(name);
        if (value == catalogs->end() || !value->is_object()) {
            return false;
        }
    }

    std::vector<EffectInfo> effects;
    std::unordered_map<uint64_t, size_t> index;
    for (const auto& item : *items) {
        if (!item.is_object() || !item.contains("id") || !item["id"].is_number_unsigned() ||
            item["id"].get<uint64_t>() == 0 || !item.contains("hv") || !item["hv"].is_number_unsigned() ||
            item["hv"].get<uint64_t>() > (std::numeric_limits<uint32_t>::max)() || !item.contains("package")) {
            return false;
        }
        EffectInfo effect;
        effect.id_ = item["id"].get<uint64_t>();
        if (isTemporarilyHiddenEffect(effect.id_)) {
            continue;
        }
        effect.hv_ = item["hv"].get<uint32_t>();
        if (!item["package"].is_null()) {
            EffectAsset asset;
            if (!cici::protocol::readAsset(item["package"], asset)) {
                return false;
            }
            effect.package_ = std::move(asset);
        }
        if (!index.emplace(effect.id_, effects.size()).second) {
            return false;
        }
        effects.push_back(std::move(effect));
    }

    catalogs_ = *catalogs;
    removeTemporarilyHiddenEffects(catalogs_);
    effects_ = std::move(effects);
    effectIndex_ = std::move(index);
    return true;
}

bool EffectCatalog::isReady() const {
    return ready_;
}

const std::vector<EffectCatalog::EffectInfo>& EffectCatalog::allEffects() const {
    return effects_;
}

const EffectCatalog::EffectInfo* EffectCatalog::effectInfo(uint64_t id) const {
    const auto it = effectIndex_.find(id);
    if (it == effectIndex_.end()) {
        return nullptr;
    }
    return &effects_[it->second];
}

const nlohmann::json& EffectCatalog::filtersJson() const {
    return catalogs_["filters"];
}

const nlohmann::json& EffectCatalog::stylizedMakeupJson() const {
    return catalogs_["stylizedMakeup"];
}

const nlohmann::json& EffectCatalog::customizedMakeupJson() const {
    return catalogs_["customizedMakeup"];
}

const nlohmann::json& EffectCatalog::aiEffectsJson() const {
    return catalogs_["aiEffects"];
}

const nlohmann::json& EffectCatalog::specialEffectsJson() const {
    return catalogs_["specialEffects"];
}

const nlohmann::json& EffectCatalog::cameraEffectsJson() const {
    return catalogs_["cameraEffects"];
}

const nlohmann::json& EffectCatalog::cameraMovementJson() const {
    return catalogs_["cameraMovement"];
}

const nlohmann::json& EffectCatalog::shotAtmosphereJson() const {
    return catalogs_["shotAtmosphere"];
}
