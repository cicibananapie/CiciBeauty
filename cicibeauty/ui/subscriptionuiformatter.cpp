// SPDX-FileCopyrightText: BANANAPIE LIMITED
// SPDX-License-Identifier: GPL-2.0-or-later
// See LICENSES/GPL-2.0-or-later.txt for the full license text.

#include "subscriptionuiformatter.h"

#include <chrono>

#include <QDateTime>
#include <QObject>

namespace SubscriptionUi {

QString membershipTypeName(SubscriptionType type) {
    switch (type) {
    case Trial:
        return QObject::tr("Trial");
    case Monthly:
    case OneMonth:
        return QObject::tr("Monthly");
    case Yearly:
    case OneYear:
        return QObject::tr("Yearly");
    default:
        return QObject::tr("VIP");
    }
}

QString membershipTypeName(SubscriptionType2 type) {
    switch (type) {
    case SubscriptionType2::FreeTrial:
    case SubscriptionType2::WatermarkTrial:
        return QObject::tr("Trial");
    case SubscriptionType2::DailyFree:
    case SubscriptionType2::DailyFreeExhausted:
        return QObject::tr("Free");
    case SubscriptionType2::Monthly:
    case SubscriptionType2::OneMonth:
        return QObject::tr("Monthly");
    case SubscriptionType2::Yearly:
    case SubscriptionType2::OneYear:
        return QObject::tr("Yearly");
    case SubscriptionType2::None:
    case SubscriptionType2::Temporary:
        return QObject::tr("VIP");
    }
    return QObject::tr("VIP");
}

QString expirationDate(std::chrono::system_clock::time_point expireTime) {
    const auto milliseconds = std::chrono::duration_cast<std::chrono::milliseconds>(
        expireTime.time_since_epoch()).count();
    return QDateTime::fromMSecsSinceEpoch(milliseconds)
        .toLocalTime()
        .date()
        .toString(Qt::ISODate);
}

QString expirationDate(const SubscriptionInfo& info) {
    return expirationDate(info.expireTime_);
}

}
