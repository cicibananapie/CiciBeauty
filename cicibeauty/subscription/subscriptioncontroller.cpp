// SPDX-FileCopyrightText: BANANAPIE LIMITED
// SPDX-License-Identifier: GPL-2.0-or-later
// See LICENSES/GPL-2.0-or-later.txt for the full license text.

#include "subscriptioncontroller.h"

#include "../lumaclient.h"
#include "../modelapp.h"
#include "log.h"

using namespace cici::protocol;

SubscriptionController::SubscriptionController(GlobalModel* app) : app_(app) {
    dailyCountdownTimer_.setSingleShot(true);
    QObject::connect(&dailyCountdownTimer_, &QTimer::timeout, this, [this]() {
        if (status_.type != SubscriptionType::DailyFree) {
            return;
        }
        scheduleDailyCountdown();
        emit subscriptionInfoUpdated();
    });
}

void SubscriptionController::applyStatus(SubscriptionStatus status) {
    status_ = std::move(status);
    if (status_.type == SubscriptionType::DailyFree && status_.dailyRemainingSeconds > 0) {
        dailyFreeEndTime_ =
            std::chrono::steady_clock::now() + std::chrono::seconds(status_.dailyRemainingSeconds);
        scheduleDailyCountdown();
    } else {
        dailyFreeEndTime_ = {};
        dailyCountdownTimer_.stop();
    }
}

void SubscriptionController::scheduleDailyCountdown() {
    const uint32_t remSec = dailyRemainingSeconds();
    if (remSec == 0) {
        dailyCountdownTimer_.stop();
        return;
    }
    const uint32_t delaySec = (remSec - 1) % 60 + 1;
    dailyCountdownTimer_.start(static_cast<int>(delaySec * 1000 + 50));
}

void SubscriptionController::bindLumaSession() {
    requests_.reset();
    auto client = app_->luma();
    if (!client) {
        return;
    }
    client->addListener(
        this,
        [this](const JsonMessage& message) {
            const auto& method = message.value["method"].get_ref<const std::string&>();
            const auto& body = message.value["body"];
            if (method != "subscription.updated" && method != "subscription.expired" &&
                method != "subscription.aboutToExpire") {
                return;
            }

            if (method == "subscription.expired" &&
                (!body.contains("previousType") || !body["previousType"].is_number_unsigned() ||
                 body["previousType"].get<uint64_t>() > static_cast<uint64_t>(SubscriptionType::OneYear))) {
                return;
            }

            SubscriptionStatus status;
            if (!readSubscriptionStatus(body, status)) {
                LogWarn << "invalid subscription status in notification: " << method << logEnd;
                return;
            }
            requests_.reset();
            applyStatus(std::move(status));
            if (method == "subscription.updated") {
                emit subscriptionInfoUpdated();
            } else if (method == "subscription.expired") {
                emit expired(static_cast<SubscriptionType>(body["previousType"].get<unsigned>()));
            } else {
                emit aboutToExpire(status_.type, status_.daysBeforeExpire);
            }
        },
        [this]() {
            requests_.reset();
            applyStatus(SubscriptionStatus{});
            emit subscriptionInfoUpdated();
        });
}

SubscriptionController::~SubscriptionController() {
    if (auto client = app_->luma()) {
        client->removeListener(this);
    }
}

void SubscriptionController::refresh() {
    requests_.callAsync(app_, u8"refresh", "subscription.refresh", nlohmann::json::object(), [this](CallResult result) {
        SubscriptionStatus status;
        if (result.ok() && readSubscriptionStatus(result.body, status)) {
            applyStatus(std::move(status));
            emit subscriptionInfoUpdated();
        } else {
            LogWarn << "subscription refresh failed, status=" << static_cast<int>(result.status) << logEnd;
        }
    });
}

void SubscriptionController::openPurchasePage() {
    auto client = app_->luma();
    if (!client || !client->postMsg(JsonMessage("subscription.openPurchase", nlohmann::json::object()))) {
        LogWarn << "send subscription purchase page request failed" << logEnd;
    }
}
