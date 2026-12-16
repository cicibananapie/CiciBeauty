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

enum SubscriptionType : unsigned int {
    NotSubscribed,
    Trial,
    Temporary,
    Monthly,
    OneMonth,
    Yearly,
    OneYear,
    Expired
};

enum class SubscriptionType2 : unsigned int {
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

struct SubscriptionInfo {
    SubscriptionType type_ = NotSubscribed;
    std::chrono::system_clock::time_point expireTime_;
    std::chrono::system_clock::time_point serverTime_;
};

struct SubscriptionStatus {
    std::u8string uid;
    bool isVip = false;
    uint32_t daysBeforeExpire = 0;
    SubscriptionType type = NotSubscribed;
    SubscriptionInfo info;
};

struct SubscriptionStatus2 {
    std::u8string uid;
    SubscriptionType2 type = SubscriptionType2::None;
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
            {"isVip", status.isVip},
            {"daysBeforeExpire", status.daysBeforeExpire},
            {"type", static_cast<unsigned>(status.type)},
            {"infoType", static_cast<unsigned>(status.info.type_)},
            {"expireAtMs", subscriptionTimeMs(status.info.expireTime_)},
            {"serverTimeMs", subscriptionTimeMs(status.info.serverTime_)}};
}

inline bool readSubscriptionStatus(const nlohmann::json& body, SubscriptionStatus& status) {
    if (!body.is_object() || !body.contains("uid") || !body["uid"].is_string() || !body.contains("isVip") ||
        !body["isVip"].is_boolean() || !body.contains("daysBeforeExpire") ||
        !body["daysBeforeExpire"].is_number_unsigned() || body["daysBeforeExpire"].get<uint64_t>() > UINT32_MAX) {
        return false;
    }
    for (const char* key : {"type", "infoType"}) {
        if (!body.contains(key) || !body[key].is_number_unsigned() || body[key].get<uint64_t>() > Expired) {
            return false;
        }
    }
    for (const char* key : {"expireAtMs", "serverTimeMs"}) {
        if (!body.contains(key) || !body[key].is_number_integer() ||
            (body[key].is_number_unsigned() && body[key].get<uint64_t>() > INT64_MAX)) {
            return false;
        }
        const auto milliseconds = body[key].get<int64_t>();
        const auto maximum = std::chrono::duration_cast<std::chrono::milliseconds>(
                                 (std::chrono::system_clock::duration::max)())
                                 .count();
        if (milliseconds < 0 || milliseconds > maximum) {
            return false;
        }
    }
    status = {to_u8(body["uid"].get<std::string>()),
              body["isVip"].get<bool>(),
              body["daysBeforeExpire"].get<uint32_t>(),
              static_cast<SubscriptionType>(body["type"].get<unsigned>()),
              {static_cast<SubscriptionType>(body["infoType"].get<unsigned>()),
               std::chrono::system_clock::time_point(std::chrono::milliseconds(body["expireAtMs"].get<int64_t>())),
               std::chrono::system_clock::time_point(std::chrono::milliseconds(body["serverTimeMs"].get<int64_t>()))}};
    return true;
}

inline nlohmann::json subscriptionStatusJson2(const SubscriptionStatus2& status) {
    return {{"uid", to_json(status.uid)},
            {"type", static_cast<unsigned>(status.type)},
            {"daysBeforeExpire", status.daysBeforeExpire},
            {"expireAtMs", subscriptionTimeMs(status.expireTime)},
            {"dailyRemainingSeconds", status.dailyRemainingSeconds}};
}

inline bool readSubscriptionStatus2(const nlohmann::json& body, SubscriptionStatus2& status) {
    if (!body.is_object() || !body.contains("uid") || !body["uid"].is_string() ||
        !body.contains("type") || !body["type"].is_number_unsigned() ||
        body["type"].get<uint64_t>() > static_cast<uint64_t>(SubscriptionType2::OneYear) ||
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
              static_cast<SubscriptionType2>(body["type"].get<unsigned>()),
              body["daysBeforeExpire"].get<uint32_t>(),
              std::chrono::system_clock::time_point(std::chrono::milliseconds(expireAtMs)),
              body["dailyRemainingSeconds"].get<uint32_t>()};
    return true;
}

} // namespace cici::protocol
