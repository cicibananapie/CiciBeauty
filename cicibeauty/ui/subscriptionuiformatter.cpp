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
    case SubscriptionType::FreeTrial:
    case SubscriptionType::WatermarkTrial:
        return QObject::tr("Trial");
    case SubscriptionType::DailyFree:
    case SubscriptionType::DailyFreeExhausted:
        return QObject::tr("Free");
    case SubscriptionType::Monthly:
    case SubscriptionType::OneMonth:
        return QObject::tr("Monthly");
    case SubscriptionType::Yearly:
    case SubscriptionType::OneYear:
        return QObject::tr("Yearly");
    case SubscriptionType::None:
    case SubscriptionType::Temporary:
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

}
