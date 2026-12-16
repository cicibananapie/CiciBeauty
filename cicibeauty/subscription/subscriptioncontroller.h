// SPDX-FileCopyrightText: BANANAPIE LIMITED
// SPDX-License-Identifier: GPL-2.0-or-later
// See LICENSES/GPL-2.0-or-later.txt for the full license text.

#pragma once

#include <QObject>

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
    bool isVip() const {
        return status_.isVip;
    }
    SubscriptionType subscriptionType() const {
        return status_.type;
    }
    SubscriptionType2 subscriptionType2() const {
        switch (status_.type) {
        case NotSubscribed:
            return SubscriptionType2::None;
        case Temporary:
            return SubscriptionType2::Temporary;
        case Trial:
            return SubscriptionType2::FreeTrial;
        case Monthly:
            return SubscriptionType2::Monthly;
        case OneMonth:
            return SubscriptionType2::OneMonth;
        case Yearly:
            return SubscriptionType2::Yearly;
        case OneYear:
            return SubscriptionType2::OneYear;
        case Expired:
            return SubscriptionType2::DailyFreeExhausted;
        }
        return SubscriptionType2::None;
    }
    uint32_t howManyDaysBeforeExpire() const {
        return status_.daysBeforeExpire;
    }
    std::chrono::system_clock::time_point expireTime() const {
        return status_.info.expireTime_;
    }
    uint32_t dailyRemainingSeconds() const {
        return 0;
    }
    SubscriptionInfo subscriptionInfo() const {
        return status_.info;
    }

signals:
    void subscriptionInfoUpdated();
    void expired(SubscriptionType prevType);
    void aboutToExpire(SubscriptionType curType, uint32_t howManyDaysBeforeExpire);

private:
    GlobalModel* app_;
  LumaRequestScope requests_;
  SubscriptionStatus status_;
};
