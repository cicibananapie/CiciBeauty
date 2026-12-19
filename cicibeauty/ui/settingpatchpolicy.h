// SPDX-FileCopyrightText: BANANAPIE LIMITED
// SPDX-License-Identifier: GPL-2.0-or-later
// See LICENSES/GPL-2.0-or-later.txt for the full license text.

#pragma once

#include <algorithm>
#include <cstdint>
#include <string>

#include <nlohmann/json.hpp>

namespace CiciSettingPolicy {

inline bool isBrowseOrDisableOperation(const nlohmann::json& op) {
    if (!op.is_object() || !op.contains("op") || !op["op"].is_string() ||
        !op.contains("path") || !op["path"].is_string()) {
        return false;
    }

    const std::string& path = op["path"].get_ref<const std::string&>();
    if (op["op"] == "remove" ||
        path == "/selected" || path == "/filters/selectedTab" || path == "/makeup/selected" ||
        path == "/lensEffects/selected" || path == "/lensEffects/shotAtmosphere/selectedTab" ||
        path == "/spEffects/selected" || path == "/aiEffects/selected") {
        return true;
    }

    if (!op.contains("value")) {
        return false;
    }
    const auto& value = op["value"];
    if (value.is_boolean() && !value.get<bool>()) {
        return true;
    }
    if ((value.is_number_unsigned() && value.get<uint64_t>() == 0) ||
        (value.is_number_integer() && value.get<int64_t>() == 0)) {
        return path == "/keying/mode" || path == "/lensEffects/basicLens/selectedSplit" ||
               (path != "/beauty/selected" && path != "/bodyShaping/selected" &&
                path.ends_with("/selected"));
    }
    return false;
}

inline bool shouldPromptPurchaseForPatch(const nlohmann::json& patch) {
    if (!patch.is_array()) {
        return !isBrowseOrDisableOperation(patch);
    }
    return std::any_of(patch.begin(), patch.end(), [](const nlohmann::json& op) {
        return !isBrowseOrDisableOperation(op);
    });
}

} // namespace CiciSettingPolicy
