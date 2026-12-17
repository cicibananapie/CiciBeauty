// SPDX-FileCopyrightText: BANANAPIE LIMITED
// SPDX-License-Identifier: GPL-2.0-or-later
// See LICENSES/GPL-2.0-or-later.txt for the full license text.

#pragma once

#include <chrono>

#include <QObject>
#include <QTimer>

#include "protocol/account.h"
#include "../lumaclient.h"

// Qt interface with a local snapshot. ciciluma owns subscription checks and timers.
class SubscriptionController : public QObject {
    Q_OBJECT
public:
    explicit SubscriptionController(GlobalModel* app);
    ~SubscriptionController() override;

    void bindLumaSession();
    void refresh();
    void openPurchasePage();
    const std::u8string& uid() const {
        return status_.uid;
    }
    SubscriptionType subscriptionType() const {
        return status_.type;
    }
    uint32_t howManyDaysBeforeExpire() const {
        return status_.daysBeforeExpire;
    }
    std::chrono::system_clock::time_point expireTime() const {
        return status_.expireTime;
    }
    uint32_t dailyRemainingSeconds() const {
        if (status_.type != SubscriptionType::DailyFree ||
            dailyFreeEndTime_ == std::chrono::steady_clock::time_point{}) {
            return 0;
        }
        const auto remMs = std::chrono::duration_cast<std::chrono::milliseconds>(
                               dailyFreeEndTime_ - std::chrono::steady_clock::now())
                               .count();
        return remMs > 0 ? static_cast<uint32_t>((remMs + 999) / 1000) : 0;
    }

signals:
    void subscriptionInfoUpdated();
    void expired(SubscriptionType prevType);
    void aboutToExpire(SubscriptionType curType, uint32_t howManyDaysBeforeExpire);

private:
    void applyStatus(SubscriptionStatus status);
    void scheduleDailyCountdown();

private:
    GlobalModel* app_;
    LumaRequestScope requests_;
    SubscriptionStatus status_;
    QTimer dailyCountdownTimer_;
    std::chrono::steady_clock::time_point dailyFreeEndTime_{};
};
