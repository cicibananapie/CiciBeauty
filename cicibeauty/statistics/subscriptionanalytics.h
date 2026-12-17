// SPDX-FileCopyrightText: BANANAPIE LIMITED
// SPDX-License-Identifier: GPL-2.0-or-later
// See LICENSES/GPL-2.0-or-later.txt for the full license text.

#pragma once

class GlobalModel;

enum class SubscriptionUiAction {
    PurchaseClick,
    PaymentCompletedClick,
    CheckRetryClick,
    CheckBackClick,
    TipCloseClick,
};

enum class SubscriptionUiSource {
    ExpirationTip,
    EffectIntercept,
    FloatingToast,
};

enum class SubscriptionPurchaseIntent {
    None,
    Subscribe,
};

void reportSubscriptionUiAction(GlobalModel* app, SubscriptionUiAction action,
    SubscriptionUiSource source,
    SubscriptionPurchaseIntent purchaseIntent = SubscriptionPurchaseIntent::None);
