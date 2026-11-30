// SPDX-FileCopyrightText: BANANAPIE LIMITED
// SPDX-License-Identifier: GPL-2.0-or-later
// See LICENSES/GPL-2.0-or-later.txt for the full license text.

#include "loginlogic.h"

#include "../lumaclient.h"
#include "../modelapp.h"
#include "log.h"

using namespace cici::protocol;

bool LoginLogic::post(std::string_view method) {
    auto client = app_->luma();
    if (client && client->postMsg(JsonMessage(method, nlohmann::json::object()))) {
        return true;
    }
    LogWarn << "send login operation failed: " << method << logEnd;
    return false;
}

LoginLogic::LoginLogic(GlobalModel* app, QObject* parent) : QObject(parent), app_(app) {
}

void LoginLogic::switchState(LoginInfo info) {
    const auto previousState = info_.state;
    info_ = std::move(info);
    if (info_.state != previousState) {
        emit stateChanged();
    }
}

void LoginLogic::bindLumaSession() {
    auto client = app_->luma();
    if (!client) {
        return;
    }
    switchState(LoginInfo{});
    client->addListener(
        this,
        [this](const JsonMessage& message) {
            const auto& method = message.value["method"].get_ref<const std::string&>();
            const auto& body = message.value["body"];
            if (method == "login.interactiveReady") {
                emit interactiveLoginReady();
                return;
            }
            if (method != "login.ready" && method != "login.loggedOut" && method != "login.failed" &&
                method != "login.manualloginrequired") {
                return;
            }

            if (method == "login.ready" &&
                (!body.contains("source") || !body["source"].is_number_unsigned() ||
                 body["source"].get<uint64_t>() > static_cast<unsigned>(LoginReadySource::Server))) {
                return;
            }
            if (method == "login.failed" &&
                (!body.contains("reason") || !body["reason"].is_number_unsigned() ||
                 body["reason"].get<uint64_t>() > static_cast<unsigned>(LoginFailureReason::ServiceUnavailable) ||
                 !body.contains("error") || !body["error"].is_string())) {
                return;
            }

            LoginInfo info;
            if (!readLoginInfo(body, info)) {
                LogWarn << "invalid login info in notification: " << method << logEnd;
                return;
            }
            if (method == "login.manualloginrequired" && info.state != ManualLoginRequired) {
                return;
            }
            switchState(std::move(info));
            if (method == "login.ready") {
                emit loginReady(static_cast<LoginReadySource>(body["source"].get<unsigned>()), info_.uid);
            } else if (method == "login.manualloginrequired") {
                emit manualLoginRequired();
            } else if (method == "login.loggedOut") {
                emit logouted();
            } else if (method == "login.failed") {
                emit loginFailed(static_cast<LoginFailureReason>(body["reason"].get<unsigned>()),
                                 to_u8(body["error"].get<std::string>()));
            }
        },
        [this]() {
            switchState(LoginInfo{LoginFailed});
            emit loginFailed(LoginFailureReason::ServiceUnavailable, u8"Login service unavailable");
        });
}

LoginLogic::~LoginLogic() {
    if (auto client = app_->luma()) {
        client->removeListener(this);
    }
}

void LoginLogic::autoLogin() {
    post("login.autoLogin");
}
bool LoginLogic::canLogin() const {
    auto client = app_->luma();
    return info_.allowsManualLogin() && client && client->connectionId() != 0;
}

void LoginLogic::login() {
    if (!canLogin()) {
        return;
    }
    if (post("login.start")) {
        switchState(LoginInfo{Logining});
    } else {
        switchState(LoginInfo{LoginFailed});
        emit loginFailed(LoginFailureReason::ServiceUnavailable, u8"Login service unavailable");
    }
}
void LoginLogic::logout() {
    post("login.logout");
}
void LoginLogic::openProfilePage() {
    post("login.openProfile");
}
