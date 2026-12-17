// SPDX-FileCopyrightText: BANANAPIE LIMITED
// SPDX-License-Identifier: MIT
// See LICENSES/MIT.txt for the full license text.

#pragma once

#include <chrono>
#include <cstdint>
#include <string>

#include "protocol/message.h"

enum class LoginReadySource {
    LocalCache,
    Server
};
enum class LoginFailureReason {
    None,
    Other,
    Unauthorized,
    Forbidden,
    ServiceUnavailable
};

struct LoginInfo {
    enum State {
        InitialState,
        ManualLoginRequired,
        Logining,
        LocalLogined,
        Logined,
        LoginFailed
    };

    State state = InitialState;
    std::u8string uid;
    std::u8string email;
    std::u8string nickname;
    std::u8string avatarUrl;

    bool allowsManualLogin() const {
        return state == ManualLoginRequired || state == LoginFailed;
    }

    bool hasUsableSession() const {
        return state == LocalLogined || state == Logined;
    }
};

enum class SubscriptionType : unsigned int {
    None,
    Temporary,
    FreeTrial,
    WatermarkTrial,
    DailyFree,
    DailyFreeExhausted,
    Monthly,
    OneMonth,
    Yearly,
    OneYear
};

inline bool canUseEffects(SubscriptionType type) {
    return type != SubscriptionType::None && type != SubscriptionType::DailyFreeExhausted;
}

inline bool requiresWatermark(SubscriptionType type) {
    return type == SubscriptionType::WatermarkTrial || type == SubscriptionType::DailyFree;
}

inline bool isPaidVip(SubscriptionType type) {
    return type == SubscriptionType::Monthly || type == SubscriptionType::OneMonth ||
           type == SubscriptionType::Yearly || type == SubscriptionType::OneYear;
}

struct SubscriptionStatus {
    std::u8string uid;
    SubscriptionType type = SubscriptionType::None;
    uint32_t daysBeforeExpire = 0;
    std::chrono::system_clock::time_point expireTime;
    uint32_t dailyRemainingSeconds = 0;
};

namespace cici::protocol {

// subscription.refresh: asynchronous request, reply with subscriptionStatusJson or an error.

inline nlohmann::json loginInfoJson(const LoginInfo& info) {
    return {{"state", static_cast<unsigned>(info.state)},
            {"uid", to_json(info.uid)},
            {"email", to_json(info.email)},
            {"nickname", to_json(info.nickname)},
            {"avatarUrl", to_json(info.avatarUrl)}};
}

inline bool readLoginInfo(const nlohmann::json& body, LoginInfo& info) {
    if (!body.is_object() || !body.contains("state") || !body["state"].is_number_unsigned() ||
        body["state"].get<uint64_t>() > LoginInfo::LoginFailed) {
        return false;
    }
    for (const char* key : {"uid", "email", "nickname", "avatarUrl"}) {
        if (!body.contains(key) || !body[key].is_string()) {
            return false;
        }
    }
    info = {static_cast<LoginInfo::State>(body["state"].get<unsigned>()), to_u8(body["uid"].get<std::string>()),
            to_u8(body["email"].get<std::string>()), to_u8(body["nickname"].get<std::string>()),
            to_u8(body["avatarUrl"].get<std::string>())};
    return true;
}

inline int64_t subscriptionTimeMs(std::chrono::system_clock::time_point time) {
    return std::chrono::duration_cast<std::chrono::milliseconds>(time.time_since_epoch()).count();
}

inline nlohmann::json subscriptionStatusJson(const SubscriptionStatus& status) {
    return {{"uid", to_json(status.uid)},
            {"type", static_cast<unsigned>(status.type)},
            {"daysBeforeExpire", status.daysBeforeExpire},
            {"expireAtMs", subscriptionTimeMs(status.expireTime)},
            {"dailyRemainingSeconds", status.dailyRemainingSeconds}};
}

inline bool readSubscriptionStatus(const nlohmann::json& body, SubscriptionStatus& status) {
    if (!body.is_object() || !body.contains("uid") || !body["uid"].is_string() ||
        !body.contains("type") || !body["type"].is_number_unsigned() ||
        body["type"].get<uint64_t>() > static_cast<uint64_t>(SubscriptionType::OneYear) ||
        !body.contains("daysBeforeExpire") || !body["daysBeforeExpire"].is_number_unsigned() ||
        body["daysBeforeExpire"].get<uint64_t>() > UINT32_MAX ||
        !body.contains("dailyRemainingSeconds") || !body["dailyRemainingSeconds"].is_number_unsigned() ||
        body["dailyRemainingSeconds"].get<uint64_t>() > UINT32_MAX ||
        !body.contains("expireAtMs") || !body["expireAtMs"].is_number_integer() ||
        (body["expireAtMs"].is_number_unsigned() && body["expireAtMs"].get<uint64_t>() > INT64_MAX)) {
        return false;
    }
    const auto expireAtMs = body["expireAtMs"].get<int64_t>();
    const auto maximum = std::chrono::duration_cast<std::chrono::milliseconds>(
                             (std::chrono::system_clock::duration::max)())
                             .count();
    if (expireAtMs < 0 || expireAtMs > maximum) {
        return false;
    }
    status = {to_u8(body["uid"].get<std::string>()),
              static_cast<SubscriptionType>(body["type"].get<unsigned>()),
              body["daysBeforeExpire"].get<uint32_t>(),
              std::chrono::system_clock::time_point(std::chrono::milliseconds(expireAtMs)),
              body["dailyRemainingSeconds"].get<uint32_t>()};
    return true;
}

} // namespace cici::protocol
