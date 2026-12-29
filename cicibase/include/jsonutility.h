// SPDX-FileCopyrightText: BANANAPIE LIMITED
// SPDX-License-Identifier: MIT
// See LICENSES/MIT.txt for the full license text.

#pragma once

#include <algorithm>
#include <cassert>
#include <cstdint>
#include <limits>

#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "ciciglobal_pch.h"
#include "nlohmann/json.hpp"

namespace JsonUtility {

namespace detail {

CICI_FORCE_INLINE std::string_view jsonKeyView(std::u8string_view key) {
    return key.empty() ? std::string_view()
                       : std::string_view(to_char(key.data()), key.size());
}

using JsonPath = std::vector<std::string>;

enum class PathResult { Found, Missing, Invalid };

CICI_FORCE_INLINE bool decodeJsonPointer(const std::string& path, JsonPath& tokens) {
    tokens.clear();
    if (path.empty()) {
        return true;
    }
    if (path.front() != '/') {
        return false;
    }
    std::string token;
    for (size_t i = 1; i <= path.size(); ++i) {
        if (i == path.size() || path[i] == '/') {
            tokens.push_back(std::move(token));
            token.clear();
        } else if (path[i] == '~') {
            if (++i == path.size() || (path[i] != '0' && path[i] != '1')) {
                return false;
            }
            token.push_back(path[i] == '0' ? '~' : '/');
        } else {
            token.push_back(path[i]);
        }
    }
    return true;
}

CICI_FORCE_INLINE bool arrayIndexFromToken(const std::string& token, size_t& index) {
    if (token.empty() || (token.size() > 1 && token.front() == '0')) {
        return false;
    }
    size_t value = 0;
    for (const char c : token) {
        if (c < '0' || c > '9') {
            return false;
        }
        const size_t digit = static_cast<size_t>(c - '0');
        if (value > ((std::numeric_limits<size_t>::max)() - digit) / 10) {
            return false;
        }
        value = value * 10 + digit;
    }
    index = value;
    return true;
}

CICI_FORCE_INLINE PathResult findJsonValue(nlohmann::json& root, const JsonPath& tokens,
                                           size_t count, nlohmann::json*& value) {
    value = &root;
    for (size_t i = 0; i < count; ++i) {
        if (value->is_object()) {
            auto it = value->find(tokens[i]);
            if (it == value->end()) {
                return PathResult::Missing;
            }
            value = &*it;
        } else if (value->is_array()) {
            size_t index = 0;
            if (!arrayIndexFromToken(tokens[i], index)) {
                return PathResult::Invalid;
            }
            if (index >= value->size()) {
                return PathResult::Missing;
            }
            value = &(*value)[index];
        } else {
            return PathResult::Invalid;
        }
    }
    return PathResult::Found;
}

CICI_FORCE_INLINE nlohmann::json missingConfigContainer(const std::string& key) {
    // Configuration array fields. Numeric effect/category IDs are object keys:
    // never infer an array merely because the next path token is a number.
    const bool array = key == "categories" || key == "actionGroups" || key == "solutions" ||
                       key == "zones" || key == "sliders";
    return array ? nlohmann::json::array() : nlohmann::json::object();
}

CICI_FORCE_INLINE bool ensureJsonPointerParents(nlohmann::json& root, const JsonPath& tokens,
                                               size_t& growthBudget, nlohmann::json*& parent) {
    parent = &root;
    for (size_t i = 0; i + 1 < tokens.size(); ++i) {
        if (parent->is_object()) {
            auto it = parent->find(tokens[i]);
            if (it == parent->end()) {
                it = parent->emplace(tokens[i], missingConfigContainer(tokens[i])).first;
            }
            parent = &*it;
        } else if (parent->is_array()) {
            size_t index = 0;
            if (!arrayIndexFromToken(tokens[i], index)) {
                return false;
            }
            if (index >= parent->size()) {
                // Bound automatic expansion, including across all operations in a patch.
                if (index - parent->size() >= growthBudget) {
                    return false;
                }
                const size_t count = index - parent->size() + 1;
                growthBudget -= count;
                for (size_t n = 0; n < count; ++n) {
                    parent->push_back(nlohmann::json::object());
                }
            }
            parent = &(*parent)[index];
        } else {
            return false;
        }
    }
    return parent->is_object() || parent->is_array();
}

CICI_FORCE_INLINE bool addJsonValue(nlohmann::json& root, const JsonPath& tokens,
                                    const nlohmann::json& value, size_t& growthBudget) {
    if (tokens.empty()) {
        root = value;
        return true;
    }
    nlohmann::json* parent = nullptr;
    if (!ensureJsonPointerParents(root, tokens, growthBudget, parent)) {
        return false;
    }
    const auto& token = tokens.back();
    if (parent->is_object()) {
        (*parent)[token] = value;
        return true;
    }
    size_t index = parent->size();
    if (token != "-" && !arrayIndexFromToken(token, index)) {
        return false;
    }
    if (index > parent->size()) {
        return false;
    }
    parent->insert(parent->begin() + static_cast<nlohmann::json::difference_type>(index), value);
    return true;
}

CICI_FORCE_INLINE bool removeJsonValue(nlohmann::json& root, const JsonPath& tokens,
                                       bool allowMissing) {
    if (tokens.empty()) {
        return false; // A settings document cannot be removed.
    }
    nlohmann::json* parent = nullptr;
    const auto result = findJsonValue(root, tokens, tokens.size() - 1, parent);
    if (result != PathResult::Found) {
        return allowMissing && result == PathResult::Missing;
    }
    if (parent->is_object()) {
        return parent->erase(tokens.back()) != 0 || allowMissing;
    }
    size_t index = 0;
    if (!parent->is_array() || !arrayIndexFromToken(tokens.back(), index)) {
        return false;
    }
    if (index >= parent->size()) {
        return allowMissing;
    }
    parent->erase(parent->begin() + static_cast<nlohmann::json::difference_type>(index));
    return true;
}

}  // namespace detail

CICI_FORCE_INLINE const nlohmann::json& emptyObject() {
    static const auto object = nlohmann::json::object();
    return object;
}

CICI_FORCE_INLINE const nlohmann::json& emptyArray() {
    static const auto array = nlohmann::json::array();
    return array;
}

CICI_FORCE_INLINE const nlohmann::json& objectAt(const nlohmann::json& j,
                                                 std::u8string_view key) {
    if (!j.is_object()) {
        return emptyObject();
    }
    auto it = j.find(detail::jsonKeyView(key));
    return it != j.end() && it->is_object() ? *it : emptyObject();
}

CICI_FORCE_INLINE const nlohmann::json& objectAtIndex(const nlohmann::json& j,
                                                      uint32_t index) {
    return j.is_array() && index < j.size() && j[index].is_object()
        ? j[index]
        : emptyObject();
}

CICI_FORCE_INLINE const nlohmann::json& arrayAt(const nlohmann::json& j,
                                                std::u8string_view key) {
    if (!j.is_object()) {
        return emptyArray();
    }
    auto it = j.find(detail::jsonKeyView(key));
    return it != j.end() && it->is_array() ? *it : emptyArray();
}

CICI_FORCE_INLINE bool boolAt(const nlohmann::json& j,
                              std::u8string_view key,
                              bool fallback = false) {
    if (!j.is_object()) {
        return fallback;
    }
    auto it = j.find(detail::jsonKeyView(key));
    return it != j.end() && it->is_boolean() ? it->get<bool>() : fallback;
}

CICI_FORCE_INLINE uint32_t uintAt(const nlohmann::json& j,
                                  std::u8string_view key,
                                  uint32_t fallback = 0) {
    if (!j.is_object()) {
        return fallback;
    }
    auto it = j.find(detail::jsonKeyView(key));
    if (it == j.end()) {
        return fallback;
    }
    if (it->is_number_unsigned()) {
        return it->get<uint32_t>();
    }
    if (it->is_number_integer()) {
        const auto value = it->get<int64_t>();
        return value >= 0 ? static_cast<uint32_t>(value) : fallback;
    }

    return fallback;
}

CICI_FORCE_INLINE int intAt(const nlohmann::json& j,
                            std::u8string_view key,
                            int fallback = 0) {
    if (!j.is_object()) {
        return fallback;
    }
    auto it = j.find(detail::jsonKeyView(key));
    if (it == j.end()) {
        return fallback;
    }
    if (it->is_number_integer()) {
        return it->get<int>();
    }
    if (it->is_number_unsigned()) {
        return static_cast<int>(it->get<uint32_t>());
    }

    return fallback;
}

CICI_FORCE_INLINE int64_t int64At(const nlohmann::json& j,
                                  std::u8string_view key,
                                  int64_t fallback = 0) {
    if (!j.is_object()) {
        return fallback;
    }
    auto it = j.find(detail::jsonKeyView(key));
    if (it == j.end() || !it->is_number()) {
        return fallback;
    }
    return it->get<int64_t>();
}

CICI_FORCE_INLINE uint64_t uint64At(const nlohmann::json& j,
                                    std::u8string_view key,
                                    uint64_t fallback = 0) {
    if (!j.is_object()) {
        return fallback;
    }
    auto it = j.find(detail::jsonKeyView(key));
    if (it == j.end()) {
        return fallback;
    }
    if (it->is_number_unsigned()) {
        return it->get<uint64_t>();
    }
    if (it->is_number_integer()) {
        const auto value = it->get<int64_t>();
        return value >= 0 ? static_cast<uint64_t>(value) : fallback;
    }
    return fallback;
}

CICI_FORCE_INLINE float floatAt(const nlohmann::json& j,
                                std::u8string_view key,
                                float fallback = 0.0f) {
    if (!j.is_object()) {
        return fallback;
    }
    auto it = j.find(detail::jsonKeyView(key));
    return it != j.end() && it->is_number() ? it->get<float>() : fallback;
}

CICI_FORCE_INLINE double doubleAt(const nlohmann::json& j,
                                  std::u8string_view key,
                                  double fallback = 0.0) {
    if (!j.is_object()) {
        return fallback;
    }
    auto it = j.find(detail::jsonKeyView(key));
    return it != j.end() && it->is_number() ? it->get<double>() : fallback;
}

CICI_FORCE_INLINE std::u8string u8StringAt(const nlohmann::json& j,
                                           std::u8string_view key) {
    if (!j.is_object()) {
        return {};
    }
    auto it = j.find(detail::jsonKeyView(key));
    return it != j.end() && it->is_string() ? to_u8(*it) : std::u8string();
}

CICI_FORCE_INLINE std::string stringAt(const nlohmann::json& j,
                                       std::u8string_view key,
                                       std::string fallback = {}) {
    if (!j.is_object()) {
        return fallback;
    }
    auto it = j.find(detail::jsonKeyView(key));
    return it != j.end() && it->is_string() ? it->get<std::string>() : fallback;
}

CICI_FORCE_INLINE std::vector<std::string> stringArrayAt(const nlohmann::json& j,
                                                         std::u8string_view key) {
    std::vector<std::string> out;
    if (!j.is_object()) {
        return out;
    }
    auto it = j.find(detail::jsonKeyView(key));
    if (it == j.end() || !it->is_array()) {
        return out;
    }
    out.reserve(it->size());
    for (const auto& item : *it) {
        if (item.is_string()) {
            out.push_back(item.get<std::string>());
        }
    }
    return out;
}

CICI_FORCE_INLINE bool uiValueAt(const nlohmann::json& j,
                                 std::u8string_view key,
                                 uint32_t& value) {
    auto it = j.find(detail::jsonKeyView(key));
    if (it == j.end()) {
        return false;
    }
    if (it->is_number_unsigned()) {
        value = it->get<uint32_t>();
        return true;
    }
    if (it->is_number_integer()) {
        const auto n = it->get<int64_t>();
        if (n >= 0) {
            value = static_cast<uint32_t>(n);
            return true;
        }
    }

    assert(false);
    return false;
}

namespace Patch {

CICI_FORCE_INLINE bool apply(nlohmann::json& config, const nlohmann::json& patch) {
    if (!config.is_object() || !patch.is_array()) {
        return false;
    }

    // Work transactionally. No JSON Patch API is called: invalid input is handled
    // by explicit checks and false returns rather than library exceptions.
    auto nextConfig = config;
    size_t growthBudget = 4096;
    for (const auto& op : patch) {
        if (!op.is_object()) {
            return false;
        }
        const auto opName = op.find("op");
        const auto path = op.find("path");
        if (opName == op.end() || !opName->is_string() ||
            path == op.end() || !path->is_string()) {
            return false;
        }
        detail::JsonPath tokens;
        if (!detail::decodeJsonPointer(path->get_ref<const std::string&>(), tokens)) {
            return false;
        }
        const auto& name = opName->get_ref<const std::string&>();
        if (name == "add" || name == "replace" || name == "test") {
            const auto value = op.find("value");
            if (value == op.end()) {
                return false;
            }
            if (name == "add") {
                if (!detail::addJsonValue(nextConfig, tokens, *value, growthBudget)) {
                    return false;
                }
            } else {
                nlohmann::json* target = nullptr;
                if (detail::findJsonValue(nextConfig, tokens, tokens.size(), target) != detail::PathResult::Found) {
                    return false;
                }
                if (name == "test") {
                    if (*target != *value) {
                        return false;
                    }
                } else {
                    *target = *value;
                }
            }
        } else if (name == "remove") {
            // Existing callers rely on removing an already missing setting being a no-op.
            if (!detail::removeJsonValue(nextConfig, tokens, true)) {
                return false;
            }
        } else if (name == "copy" || name == "move") {
            const auto from = op.find("from");
            detail::JsonPath source;
            if (from == op.end() || !from->is_string() ||
                !detail::decodeJsonPointer(from->get_ref<const std::string&>(), source)) {
                return false;
            }
            nlohmann::json* target = nullptr;
            if (detail::findJsonValue(nextConfig, source, source.size(), target) != detail::PathResult::Found) {
                return false;
            }
            if (name == "move") {
                if (source == tokens) {
                    continue;
                }
                if (source.size() < tokens.size() && std::equal(source.begin(), source.end(), tokens.begin())) {
                    return false; // Cannot move a value into its own descendant.
                }
            }
            const auto value = *target;
            if (name == "move" && !detail::removeJsonValue(nextConfig, source, false)) {
                return false;
            }
            if (!detail::addJsonValue(nextConfig, tokens, value, growthBudget)) {
                return false;
            }
        } else {
            return false;
        }
    }
    if (!nextConfig.is_object()) {
        return false;
    }
    config = std::move(nextConfig);
    return true;
}

CICI_FORCE_INLINE void appendAdd(nlohmann::json& patch,
                                 std::u8string_view path,
                                 const nlohmann::json& value) {
    const std::u8string pathU8(path);
    patch.push_back({
        {to_char(u8"op"), to_char(u8"add")},
        {to_char(u8"path"), to_char(pathU8)},
        {to_char(u8"value"), value},
    });
}

CICI_FORCE_INLINE nlohmann::json add(std::u8string_view path,
                                     const nlohmann::json& value) {
    auto patch = nlohmann::json::array();
    appendAdd(patch, path, value);
    return patch;
}

CICI_FORCE_INLINE void appendRemove(nlohmann::json& patch,
                                    std::u8string_view path) {
    const std::u8string pathU8(path);
    patch.push_back({
        {to_char(u8"op"), to_char(u8"remove")},
        {to_char(u8"path"), to_char(pathU8)},
    });
}

CICI_FORCE_INLINE nlohmann::json remove(std::u8string_view path) {
    auto patch = nlohmann::json::array();
    appendRemove(patch, path);
    return patch;
}

}  // namespace Patch

}  // namespace JsonUtility
