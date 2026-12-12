// SPDX-FileCopyrightText: BANANAPIE LIMITED
// SPDX-License-Identifier: GPL-2.0-or-later
// See LICENSES/GPL-2.0-or-later.txt for the full license text.

#include <cstdlib>
#include <iostream>
#include <string>
#include <vector>

#include <QApplication>
#include <QPushButton>
#include <QTranslator>

#include "cicibase.h"
#include "log.h"
#include "ui/assetsmgr.h"
#include "ui/commonui.h"
#include "update/updateui.h"

// Minimal stubs for symbols referenced by updateui.cpp (not exercised in local-only notice tests).
void applyCiciWindowIcon(QWidget*) {}
RemoteImageStatus* AssetsMgr::requestRemoteImage(const QString&) { return nullptr; }
RemoteImageState RemoteImageStatus::state() const { return RemoteImageState::Ready; }
const QString& RemoteImageStatus::localPath() const {
    static const QString empty;
    return empty;
}

namespace {

int gFailures = 0;

void check(bool condition, const char* expr, int line) {
    if (!condition) {
        std::cerr << "FAIL line " << line << ": " << expr << std::endl;
        ++gFailures;
    }
}

#define CHECK(expr) check((expr), #expr, __LINE__)

QPushButton* findButtonByText(UpdateDialog& dialog, const QString& text) {
    for (auto* btn : dialog.findChildren<QPushButton*>()) {
        if (btn->text() == text) {
            return btn;
        }
    }
    return nullptr;
}

std::vector<QPushButton*> visibleButtons(UpdateDialog& dialog) {
    std::vector<QPushButton*> result;
    for (auto* btn : dialog.findChildren<QPushButton*>()) {
        if (!btn->isHidden()) {
            result.push_back(btn);
        }
    }
    return result;
}

void testNoticeWithActionRouteTryNowClick() {
    UpdateDialog dialog(nullptr);
    dialog.setNewVersion(u8"1.2.0");
    dialog.setActionRoute(u8"cici://settings/lens_effect/camera_movement");

    bool readyEmitted = false;
    std::vector<std::u8string> requestedRoutes;
    QObject::connect(&dialog, &UpdateDialog::contentReady, [&]() { readyEmitted = true; });
    QObject::connect(&dialog, &UpdateDialog::tryNowRequested, [&](const std::u8string& route) {
        requestedRoutes.push_back(route);
    });

    dialog.setupUI({{u8"Camera movement upgrade", u8""}}, UpdateDialog::Purpose::Notice);
    CHECK(readyEmitted);

    dialog.show();
    dialog.startNoticeCountdown();
    QApplication::processEvents();

    const auto visible = visibleButtons(dialog);
    CHECK(visible.size() == 2);

    auto* tryNowBtn = findButtonByText(dialog, QStringLiteral("Try Now"));
    auto* gotItBtn = findButtonByText(dialog, QStringLiteral("Got it (5s)"));
    CHECK(tryNowBtn != nullptr && !tryNowBtn->isHidden());
    CHECK(gotItBtn != nullptr && !gotItBtn->isHidden());

    if (tryNowBtn != nullptr) {
        tryNowBtn->click();
        QApplication::processEvents();
    }

    CHECK(dialog.result() == QDialog::Accepted);
    CHECK(dialog.isHidden());
    CHECK(requestedRoutes.size() == 1);
    if (!requestedRoutes.empty()) {
        CHECK(requestedRoutes[0] == u8"cici://settings/lens_effect/camera_movement");
    }
}

void testNoticeWithActionRouteGotItClickDoesNotNavigate() {
    UpdateDialog dialog(nullptr);
    dialog.setNewVersion(u8"1.2.0");
    dialog.setActionRoute(u8"cici://settings/keying");

    int tryNowCount = 0;
    QObject::connect(&dialog, &UpdateDialog::tryNowRequested, [&](const std::u8string&) {
        ++tryNowCount;
    });

    dialog.setupUI({{u8"Keying upgrade", u8""}}, UpdateDialog::Purpose::Notice);
    dialog.show();
    dialog.startNoticeCountdown();
    QApplication::processEvents();

    auto* gotItBtn = findButtonByText(dialog, QStringLiteral("Got it (5s)"));
    CHECK(gotItBtn != nullptr && !gotItBtn->isHidden());
    if (gotItBtn != nullptr) {
        gotItBtn->click();
        QApplication::processEvents();
    }

    CHECK(dialog.result() == QDialog::Accepted);
    CHECK(tryNowCount == 0);
}

void testNoticeWithoutActionRouteSingleButton() {
    UpdateDialog dialog(nullptr);
    dialog.setNewVersion(u8"1.2.0");

    int tryNowCount = 0;
    QObject::connect(&dialog, &UpdateDialog::tryNowRequested, [&](const std::u8string&) {
        ++tryNowCount;
    });

    dialog.setupUI({{u8"Bug fixes", u8""}}, UpdateDialog::Purpose::Notice);
    dialog.show();
    dialog.startNoticeCountdown();
    QApplication::processEvents();

    const auto visible = visibleButtons(dialog);
    CHECK(visible.size() == 1);
    CHECK(findButtonByText(dialog, QStringLiteral("Try Now")) == nullptr);

    auto* gotItBtn = findButtonByText(dialog, QStringLiteral("Got it (5s)"));
    CHECK(gotItBtn != nullptr && !gotItBtn->isHidden());
    if (gotItBtn != nullptr) {
        gotItBtn->click();
        QApplication::processEvents();
    }

    CHECK(dialog.result() == QDialog::Accepted);
    CHECK(tryNowCount == 0);
}

void testNoticeTranslations(QApplication& app) {
    const QString translationsDir = QString::fromUtf8(CICI_TRANSLATIONS_DIR);

    {
        QTranslator translator;
        CHECK(translator.load(translationsDir + QStringLiteral("/cicibeauty_zh_CN.qm")));
        app.installTranslator(&translator);

        UpdateDialog dialog(nullptr);
        dialog.setNewVersion(u8"1.2.0");
        dialog.setActionRoute(u8"cici://settings/basic");
        dialog.setupUI({{u8"新功能", u8""}}, UpdateDialog::Purpose::Notice);
        dialog.show();
        dialog.startNoticeCountdown();
        QApplication::processEvents();

        CHECK(findButtonByText(dialog, QString::fromUtf8("去体验")) != nullptr);
        CHECK(findButtonByText(dialog, QString::fromUtf8("知道了（5秒）")) != nullptr);

        app.removeTranslator(&translator);
    }

    {
        QTranslator translator;
        CHECK(translator.load(translationsDir + QStringLiteral("/cicibeauty_zh_TW.qm")));
        app.installTranslator(&translator);

        UpdateDialog dialog(nullptr);
        dialog.setNewVersion(u8"1.2.0");
        dialog.setActionRoute(u8"cici://settings/basic");
        dialog.setupUI({{u8"新功能", u8""}}, UpdateDialog::Purpose::Notice);
        dialog.show();
        dialog.startNoticeCountdown();
        QApplication::processEvents();

        CHECK(findButtonByText(dialog, QString::fromUtf8("立即體驗")) != nullptr);
        CHECK(findButtonByText(dialog, QString::fromUtf8("知道了（5秒）")) != nullptr);

        app.removeTranslator(&translator);
    }
}

} // namespace

int main(int argc, char* argv[]) {
    qInstallMessageHandler([](QtMsgType, const QMessageLogContext&, const QString& msg) {
        std::cerr << "[Qt] " << msg.toStdString() << std::endl;
    });
    qputenv("QT_QPA_PLATFORM", "minimal");
    QApplication app(argc, argv);

    LogImpl::instance().setLogFileName(u8"updatenotice_ui_tests.log");
    LogImpl::instance().init();
    initCiciBase();

    testNoticeWithActionRouteTryNowClick();
    testNoticeWithActionRouteGotItClickDoesNotNavigate();
    testNoticeWithoutActionRouteSingleButton();
    testNoticeTranslations(app);

    if (gFailures != 0) {
        std::cerr << "updatenotice_ui_tests FAILED (" << gFailures << " failures)" << std::endl;
        return EXIT_FAILURE;
    }
    std::cout << "updatenotice_ui_tests PASSED" << std::endl;
    return EXIT_SUCCESS;
}
