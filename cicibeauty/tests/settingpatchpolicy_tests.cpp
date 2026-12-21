// SPDX-FileCopyrightText: BANANAPIE LIMITED
// SPDX-License-Identifier: GPL-2.0-or-later
// See LICENSES/GPL-2.0-or-later.txt for the full license text.

#include "ui/settingpatchpolicy.h"

#include <cstdlib>
#include <iostream>

namespace {

int gFailures = 0;

void check(bool condition, const char* expr, int line) {
    if (!condition) {
        std::cerr << "[FAIL] settingpatchpolicy_tests.cpp:" << line << ": " << expr << '\n';
        ++gFailures;
    }
}

#define CHECK(expr) check((expr), #expr, __LINE__)

void testBrowseAndDisableOperationsDoNotPrompt() {
    using CiciSettingPolicy::isBrowseOrDisableOperation;
    using CiciSettingPolicy::shouldPromptPurchaseForPatch;

    const nlohmann::json allowedOps = nlohmann::json::array({
        {{"op", "replace"}, {"path", "/selected"}, {"value", 2}},
        {{"op", "replace"}, {"path", "/filters/selectedTab"}, {"value", 1}},
        {{"op", "replace"}, {"path", "/makeup/selected"}, {"value", 3}},
        {{"op", "replace"}, {"path", "/lensEffects/selected"}, {"value", 1}},
        {{"op", "replace"}, {"path", "/lensEffects/shotAtmosphere/selectedTab"}, {"value", 2}},
        {{"op", "replace"}, {"path", "/spEffects/selected"}, {"value", 1}},
        {{"op", "replace"}, {"path", "/aiEffects/selected"}, {"value", 4}},
        {{"op", "remove"}, {"path", "/filters/strength"}},
        {{"op", "replace"}, {"path", "/beauty/enabled"}, {"value", false}},
        {{"op", "replace"}, {"path", "/keying/mode"}, {"value", 0}},
        {{"op", "replace"}, {"path", "/lensEffects/basicLens/selectedSplit"}, {"value", 0}},
        {{"op", "replace"}, {"path", "/filters/selected"}, {"value", 0}},
        {{"op", "replace"}, {"path", "/makeup/lipstick/selected"}, {"value", 0}},
        {{"op", "replace"}, {"path", "/keying/naturalKeying/blendSmoothEnabled"}, {"value", false}},
    });

    for (const auto& op : allowedOps) {
        CHECK(isBrowseOrDisableOperation(op));
        CHECK(!shouldPromptPurchaseForPatch(op));
    }
    CHECK(!shouldPromptPurchaseForPatch(allowedOps));
    CHECK(!shouldPromptPurchaseForPatch(nlohmann::json::array()));
}

void testEffectActivationAndSliderOperationsPrompt() {
    using CiciSettingPolicy::isBrowseOrDisableOperation;
    using CiciSettingPolicy::shouldPromptPurchaseForPatch;

    const nlohmann::json promptOps = nlohmann::json::array({
        {{"op", "replace"}, {"path", "/beauty/enabled"}, {"value", true}},
        {{"op", "replace"}, {"path", "/beauty/smooth"}, {"value", 60}},
        {{"op", "replace"}, {"path", "/beauty/smooth"}, {"value", 0}},
        {{"op", "replace"}, {"path", "/beauty/selected"}, {"value", 0}},
        {{"op", "replace"}, {"path", "/bodyShaping/selected"}, {"value", 0}},
        {{"op", "replace"}, {"path", "/filters/selected"}, {"value", 100001}},
        {{"op", "replace"}, {"path", "/keying/mode"}, {"value", 1}},
        {{"op", "replace"}, {"path", "/keying/mode"}, {"value", 2}},
        {{"op", "add"}, {"path", "/keying/naturalKeying/backgroundBlur"}, {"value", 40}},
        {{"op", "add"}, {"path", "/keying/naturalKeying/bkFile"}, {"value", "/tmp/bg.png"}},
        {{"op", "replace"}, {"path", "/lensEffects/basicLens/selectedSplit"}, {"value", 2}},
        // Malformed operations fail closed (prompt purchase).
        nlohmann::json::object(),
        {{"op", "replace"}, {"path", "/beauty/smooth"}},
        "not-an-object",
    });

    for (const auto& op : promptOps) {
        CHECK(!isBrowseOrDisableOperation(op));
        CHECK(shouldPromptPurchaseForPatch(op));
    }
}

void testMixedBatchPatchPromptsWhenAnyOperationActivates() {
    using CiciSettingPolicy::shouldPromptPurchaseForPatch;

    const nlohmann::json mixedPatch = nlohmann::json::array({
        {{"op", "replace"}, {"path", "/selected"}, {"value", 1}},
        {{"op", "replace"}, {"path", "/filters/enabled"}, {"value", false}},
        {{"op", "replace"}, {"path", "/filters/selected"}, {"value", 42}},
    });
    CHECK(shouldPromptPurchaseForPatch(mixedPatch));
}

} // namespace

int main() {
    testBrowseAndDisableOperationsDoNotPrompt();
    testEffectActivationAndSliderOperationsPrompt();
    testMixedBatchPatchPromptsWhenAnyOperationActivates();

    if (gFailures != 0) {
        std::cerr << "settingpatchpolicy_tests FAILED (" << gFailures << " failures)\n";
        return EXIT_FAILURE;
    }
    std::cout << "settingpatchpolicy_tests PASSED\n";
    return EXIT_SUCCESS;
}
