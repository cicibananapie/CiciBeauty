// SPDX-FileCopyrightText: BANANAPIE LIMITED
// SPDX-License-Identifier: GPL-2.0-or-later
// See LICENSES/GPL-2.0-or-later.txt for the full license text.

// Standalone OBS test plugin for interactive & automated verification of the floating toast
// module (ToastController + FloatingToastWidget + ToastPlatform) inside real OBS Studio.

#include <algorithm>
#include <cstdlib>
#include <memory>

#include <obs-frontend-api.h>
#include <obs-module.h>
#include <obs.h>

#include <QAction>
#include <QApplication>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QMainWindow>
#include <QMenu>
#include <QMetaObject>
#include <QObject>
#include <QProcess>
#include <QProcessEnvironment>
#include <QRect>
#include <QScreen>
#include <QStandardPaths>
#include <QString>
#include <QStringList>
#include <QTextStream>
#include <QTimer>

#include "ui/toastcontroller.h"

namespace {

constexpr const char* kActionSingleDemo = "Run Single-Display Regression Demo (Steps 1-12)";
constexpr const char* kActionMultiDemo = "Run Multi-Monitor Demo (M1-M14)";

QString resolveLogPath() {
    if (qEnvironmentVariableIsSet("CICI_TOAST_TEST_LOG_PATH")) {
        const QString envPath = qEnvironmentVariable("CICI_TOAST_TEST_LOG_PATH");
        if (!envPath.isEmpty()) {
            return envPath;
        }
    }
    return QDir(QStandardPaths::writableLocation(QStandardPaths::TempLocation))
        .filePath(QStringLiteral("cici_toast_obs_test.log"));
}

QString resolveExternalSimPath() {
    if (qEnvironmentVariableIsSet("CICI_TOAST_EXTERNAL_SIM_PATH")) {
        const QString envPath = qEnvironmentVariable("CICI_TOAST_EXTERNAL_SIM_PATH");
        if (!envPath.isEmpty() && QFileInfo::exists(envPath)) {
            return envPath;
        }
    }
#ifdef CICI_TOAST_DEFAULT_SIM_PATH
    const QString compiledPath = QString::fromUtf8(CICI_TOAST_DEFAULT_SIM_PATH);
    if (!compiledPath.isEmpty() && QFileInfo::exists(compiledPath)) {
        return compiledPath;
    }
#endif
    return QString();
}

void appendLogLine(const QString& logPath, const QString& line) {
    blog(LOG_INFO, "[cici-toast-test] %s", line.toUtf8().constData());
    QFile file(logPath);
    if (file.open(QIODevice::Append | QIODevice::Text)) {
        QTextStream out(&file);
        out << line << "\n";
    }
}

void launchExternalSim(const QString& simPath, const QStringList& args, const QString& logPath) {
    if (simPath.isEmpty()) {
        appendLogLine(logPath, QStringLiteral("WARN externalSim path is empty; skipping launch"));
        return;
    }

    QProcess proc;
    proc.setProgram(simPath);
    proc.setArguments(args);

#if CICI_OS_WINDOWS
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    QStringList pathEntries;
#ifdef CICI_TOAST_QT_BIN_DIR
    const QString qtBinDir = QString::fromUtf8(CICI_TOAST_QT_BIN_DIR);
    if (!qtBinDir.isEmpty() && QFileInfo::exists(qtBinDir)) {
        pathEntries.push_back(QDir::toNativeSeparators(qtBinDir));
    }
#endif
    const QString obsDir = QCoreApplication::applicationDirPath();
    if (!obsDir.isEmpty() && QFileInfo::exists(obsDir)) {
        pathEntries.push_back(QDir::toNativeSeparators(obsDir));
    }
    const QString existingPath = env.value(QStringLiteral("PATH"));
    if (!existingPath.isEmpty()) {
        pathEntries.push_back(existingPath);
    }
    env.insert(QStringLiteral("PATH"), pathEntries.join(QLatin1Char(';')));

#ifdef CICI_TOAST_QT_PLUGINS_DIR
    const QString qtPluginsDir = QString::fromUtf8(CICI_TOAST_QT_PLUGINS_DIR);
    if (!qtPluginsDir.isEmpty() && QFileInfo::exists(qtPluginsDir)) {
        env.insert(QStringLiteral("QT_PLUGIN_PATH"), QDir::toNativeSeparators(qtPluginsDir));
    } else if (!obsDir.isEmpty()) {
        env.insert(QStringLiteral("QT_PLUGIN_PATH"), QDir::toNativeSeparators(obsDir));
    }
#else
    if (!obsDir.isEmpty()) {
        env.insert(QStringLiteral("QT_PLUGIN_PATH"), QDir::toNativeSeparators(obsDir));
    }
#endif
    proc.setProcessEnvironment(env);
    proc.setWorkingDirectory(QFileInfo(simPath).absolutePath());
#endif

    if (!proc.startDetached()) {
        appendLogLine(logPath, QStringLiteral("ERROR failed to launch externalSim [%1] args=[%2]")
                                   .arg(simPath, args.join(QLatin1Char(' '))));
    }
}

void placeWindowOnScreen(QMainWindow* mainWin, QScreen* screen, int offsetX, int offsetY, int prefW, int prefH) {
    if (mainWin == nullptr || screen == nullptr) {
        return;
    }
    const QRect avail = screen->availableGeometry();
    const int w = (std::min)(prefW, (std::max)(480, avail.width() - 40));
    const int h = (std::min)(prefH, (std::max)(360, avail.height() - 40));
    const int maxX = (std::max)(avail.left(), avail.right() - w + 1);
    const int maxY = (std::max)(avail.top(), avail.bottom() - h + 1);
    const int x = std::clamp(avail.left() + offsetX, avail.left(), maxX);
    const int y = std::clamp(avail.top() + offsetY, avail.top(), maxY);
    mainWin->setGeometry(x, y, w, h);
}

QString modeName(ToastAnchorMode mode) {
    return mode == ToastAnchorMode::ObsCorner ? QStringLiteral("ObsCorner")
                                              : QStringLiteral("DesktopFallback");
}

QString reasonName(ToastDismissReason reason) {
    switch (reason) {
    case ToastDismissReason::UserClose:
        return QStringLiteral("UserClose");
    case ToastDismissReason::Timeout:
        return QStringLiteral("Timeout");
    case ToastDismissReason::ActionClicked:
        return QStringLiteral("ActionClicked");
    case ToastDismissReason::Replaced:
        return QStringLiteral("Replaced");
    case ToastDismissReason::Programmatic:
        return QStringLiteral("Programmatic");
    }
    return QStringLiteral("Unknown");
}

class ToastObsTestHarness final : public QObject {
public:
    explicit ToastObsTestHarness(QObject* parent = nullptr)
        : QObject(parent) {}

    ~ToastObsTestHarness() override {
        shutdown();
    }

    void onFrontendLoaded() {
        ensureControllerAttached();
        installToolsMenu();

        if (qEnvironmentVariableIsSet("CICI_TOAST_LIVE_DEMO")) {
            const QString mode = qEnvironmentVariable("CICI_TOAST_LIVE_DEMO");
            QTimer::singleShot(2000, this, [this, mode]() {
                if (mode == QLatin1String("single")) {
                    runSingleDisplayDemo();
                } else {
                    runMultiMonitorDemo();
                }
            });
        }
    }

    void shutdown() {
        if (controller_ != nullptr) {
            controller_->detach();
            controller_.reset();
        }
    }

private:
    void ensureControllerAttached() {
        if (controller_ == nullptr) {
            ToastController::Dependencies deps;
            deps.obsMainWindow = []() {
                return reinterpret_cast<QWidget*>(obs_frontend_get_main_window());
            };
            controller_ = std::make_unique<ToastController>(std::move(deps));
        }
        controller_->attach();
    }

    void installToolsMenu() {
        if (menuAdded_) {
            return;
        }
        auto* rootAction = static_cast<QAction*>(obs_frontend_add_tools_menu_qaction("Cici Toast Test (Plugin)"));
        if (rootAction == nullptr) {
            return;
        }
        auto* mainWin = reinterpret_cast<QWidget*>(obs_frontend_get_main_window());
        auto* menu = new QMenu(QStringLiteral("Cici Toast Test (Plugin)"), mainWin);

        auto triggerManual = [this](ToastTone tone, const QString& title, const QString& msg,
                                    const QString& actionText, int autoHideMs, int delayMs) {
            ToastRequest req;
            req.tone = tone;
            req.title = title;
            req.message = msg;
            req.actionText = actionText;
            req.autoHideMs = autoHideMs;
            req.onShown = [](ToastAnchorMode m) {
                blog(LOG_INFO, "[cici-toast-test] manual onShown mode=%s", modeName(m).toUtf8().constData());
            };
            req.onAction = [](ToastAnchorMode m) {
                blog(LOG_INFO, "[cici-toast-test] manual onAction mode=%s", modeName(m).toUtf8().constData());
            };
            req.onDismissed = [](ToastAnchorMode m, ToastDismissReason r) {
                blog(LOG_INFO, "[cici-toast-test] manual onDismissed mode=%s reason=%s",
                     modeName(m).toUtf8().constData(), reasonName(r).toUtf8().constData());
            };
            auto fire = [this, req = std::move(req)]() {
                if (controller_ != nullptr) {
                    controller_->show(req);
                }
            };
            if (delayMs > 0) {
                QTimer::singleShot(delayMs, this, std::move(fire));
            } else {
                fire();
            }
        };

        menu->addAction(QStringLiteral("Now: Info Toast (7s)"), this, [triggerManual]() {
            triggerManual(ToastTone::Info, QStringLiteral("Watermark Trial (Stage 2)"),
                          QStringLiteral("Your watermark-free trial has ended. Brand watermark is active."),
                          QStringLiteral("Remove Watermark"), 7000, 0);
        });
        menu->addAction(QStringLiteral("Now: Warning Toast (10s)"), this, [triggerManual]() {
            triggerManual(ToastTone::Warning, QStringLiteral("2 Minutes Left Today"),
                          QStringLiteral("Only 2 minutes remain in today's free preview before beauty effects pause."),
                          QStringLiteral("Subscribe"), 10000, 0);
        });
        menu->addAction(QStringLiteral("Now: Urgent Persistent Toast"), this, [triggerManual]() {
            triggerManual(ToastTone::Urgent, QStringLiteral("Daily Free Limit Reached"),
                          QStringLiteral("Today's 10-minute free preview has ended and resets tomorrow."),
                          QStringLiteral("Subscribe Now"), 0, 0);
        });
        menu->addAction(QStringLiteral("In 5s: Urgent Persistent Toast"), this, [triggerManual]() {
            triggerManual(ToastTone::Urgent, QStringLiteral("Daily Free Limit Reached"),
                          QStringLiteral("Triggered 5s after click to test background / minimized / fullscreen states."),
                          QStringLiteral("Subscribe Now"), 0, 5000);
        });
        menu->addSeparator();
        menu->addAction(QString::fromUtf8(kActionSingleDemo), this, [this]() {
            runSingleDisplayDemo();
        });
        menu->addAction(QString::fromUtf8(kActionMultiDemo), this, [this]() {
            runMultiMonitorDemo();
        });
        menu->addSeparator();
        menu->addAction(QStringLiteral("Dismiss Active && Clear Pending"), this, [this]() {
            if (controller_ != nullptr) {
                controller_->dismiss(true);
            }
        });

        rootAction->setMenu(menu);
        menuAdded_ = true;
    }

    void runSingleDisplayDemo() {
        QMetaObject::invokeMethod(this, [this]() {
            auto* mainWin = reinterpret_cast<QMainWindow*>(obs_frontend_get_main_window());
            if (mainWin == nullptr || controller_ == nullptr) {
                return;
            }
            const QString logPath = resolveLogPath();
            const QString simPath = resolveExternalSimPath();
            QFile::remove(logPath);
            auto logLine = [logPath](const QString& line) { appendLogLine(logPath, line); };

            logLine(QStringLiteral("=== START SINGLE-DISPLAY REGRESSION DEMO (STANDALONE PLUGIN) ==="));
            logLine(QStringLiteral("ENV externalSim=[%1]").arg(simPath));

            auto* sampler = new QTimer(this);
            sampler->setInterval(400);
            QObject::connect(sampler, &QTimer::timeout, this, [logLine, mainWin]() {
                bool visible = false;
                for (QWidget* w : QApplication::topLevelWidgets()) {
                    if (w->objectName() == QLatin1String("ciciFloatingToastWidget") && w->isVisible()) {
                        const QRect g = w->frameGeometry();
                        const QRect mg = mainWin->frameGeometry();
                        logLine(QStringLiteral("SAMPLE toast=(%1,%2 %3x%4) obs=(%5,%6 %7x%8) obsVis=%9 obsMin=%10 obsFS=%11 rec=%12")
                                    .arg(g.x()).arg(g.y()).arg(g.width()).arg(g.height())
                                    .arg(mg.x()).arg(mg.y()).arg(mg.width()).arg(mg.height())
                                    .arg(mainWin->isVisible() ? 1 : 0)
                                    .arg(mainWin->isMinimized() ? 1 : 0)
                                    .arg(mainWin->isFullScreen() ? 1 : 0)
                                    .arg(obs_frontend_recording_active() ? 1 : 0));
                        visible = true;
                        break;
                    }
                }
                if (!visible) {
                    logLine(QStringLiteral("SAMPLE toast=HIDDEN obsVis=%1 obsMin=%2 obsFS=%3 rec=%4")
                                .arg(mainWin->isVisible() ? 1 : 0)
                                .arg(mainWin->isMinimized() ? 1 : 0)
                                .arg(mainWin->isFullScreen() ? 1 : 0)
                                .arg(obs_frontend_recording_active() ? 1 : 0));
                }
            });
            sampler->start();
            QTimer::singleShot(42500, sampler, &QTimer::deleteLater);

            const QRect primaryAvail = QGuiApplication::primaryScreen() != nullptr
                                           ? QGuiApplication::primaryScreen()->availableGeometry()
                                           : QRect(0, 25, 1440, 875);
            mainWin->showNormal();
            mainWin->setGeometry(primaryAvail.left() + 120, primaryAvail.top() + 80, 960, 620);
            mainWin->raise();
            mainWin->activateWindow();

            auto makeReq = [logLine]() {
                ToastRequest req;
                req.tone = ToastTone::Warning;
                req.title = QStringLiteral("Cici Beauty Reminder");
                req.message = QStringLiteral("Must stay visible everywhere EXCEPT when a non-OBS fullscreen app occupies OBS's display.");
                req.actionText = QStringLiteral("Subscribe");
                req.autoHideMs = 0;
                req.onShown = [logLine](ToastAnchorMode m) {
                    logLine(QStringLiteral("EVENT onShown mode=%1").arg(modeName(m)));
                };
                req.onDismissed = [logLine](ToastAnchorMode m, ToastDismissReason r) {
                    logLine(QStringLiteral("EVENT onDismissed mode=%1 reason=%2").arg(modeName(m), reasonName(r)));
                };
                return req;
            };

            QTimer::singleShot(600, this, [this, logLine, makeReq]() {
                logLine(QStringLiteral("STEP 1: Show single persistent toast in ObsCorner"));
                controller_->show(makeReq());
            });
            QTimer::singleShot(2800, this, [mainWin, primaryAvail, logLine]() {
                logLine(QStringLiteral("STEP 2: Move OBS -> toast tracks ObsCorner"));
                mainWin->move(primaryAvail.left() + 240, primaryAvail.top() + 140);
            });
            QTimer::singleShot(4800, this, [mainWin, primaryAvail, logLine]() {
                logLine(QStringLiteral("STEP 3a: Shrink OBS -> toast tracks ObsCorner"));
                mainWin->setGeometry(primaryAvail.left() + 160, primaryAvail.top() + 100, 867, 420);
            });
            QTimer::singleShot(6800, this, [mainWin, primaryAvail, logLine]() {
                logLine(QStringLiteral("STEP 3b: Expand OBS -> toast tracks ObsCorner"));
                mainWin->setGeometry(primaryAvail.left() + 120, primaryAvail.top() + 80, 1020, 660);
            });
            QTimer::singleShot(8800, this, [mainWin, primaryAvail, logLine]() {
                logLine(QStringLiteral("STEP 4a: Drag OBS half off right/bottom edge -> toast clamps inside screen"));
                mainWin->move(primaryAvail.right() - 420, primaryAvail.bottom() - 300);
            });
            QTimer::singleShot(10800, this, [mainWin, primaryAvail, logLine]() {
                logLine(QStringLiteral("STEP 4b: Restore OBS inside screen"));
                mainWin->setGeometry(primaryAvail.left() + 120, primaryAvail.top() + 80, 960, 620);
            });
            QTimer::singleShot(12400, this, [mainWin, logLine, simPath, logPath]() {
                const QRect fg = mainWin->frameGeometry();
                const int toastLeft = fg.right() - 348 - 16 + 1;
                const int toastTop = fg.bottom() - 150 - 32 + 1;
                const QRect sliver(toastLeft - 250, toastTop, 300, 180);
                logLine(QStringLiteral("STEP 5: 14%% sliver external window (2200ms) -> MUST stay ObsCorner"));
                launchExternalSim(simPath, {QStringLiteral("--occlude"), QString::number(sliver.x()),
                                            QString::number(sliver.y()), QString::number(sliver.width()),
                                            QString::number(sliver.height()), QStringLiteral("2200")},
                                  logPath);
            });
            QTimer::singleShot(15400, this, [mainWin, logLine, simPath, logPath]() {
                const QRect fg = mainWin->frameGeometry();
                const QRect heavy(fg.right() - 420, fg.bottom() - 260, 440, 280);
                logLine(QStringLiteral("STEP 6: >50%% heavy external window (2600ms) -> MUST jump to DesktopFallback, then return"));
                launchExternalSim(simPath, {QStringLiteral("--occlude"), QString::number(heavy.x()),
                                            QString::number(heavy.y()), QString::number(heavy.width()),
                                            QString::number(heavy.height()), QStringLiteral("2600")},
                                  logPath);
            });
            QTimer::singleShot(19400, this, [mainWin, logLine]() {
                logLine(QStringLiteral("STEP 7a: mainWin->hide() -> MUST jump to DesktopFallback"));
                mainWin->hide();
            });
            QTimer::singleShot(21400, this, [mainWin, logLine]() {
                logLine(QStringLiteral("STEP 7b: mainWin->show() -> MUST return to ObsCorner"));
                mainWin->show();
                mainWin->raise();
                mainWin->activateWindow();
            });
            QTimer::singleShot(22800, this, [mainWin, logLine]() {
                logLine(QStringLiteral("STEP 8: Minimize OBS -> MUST jump to DesktopFallback"));
                mainWin->showMinimized();
            });
            QTimer::singleShot(24200, this, [logLine]() {
                logLine(QStringLiteral("STEP 9a: Start REAL OBS recording while minimized -> toast MUST STAY VISIBLE in DesktopFallback!"));
                obs_frontend_recording_start();
            });
            QTimer::singleShot(26200, this, [logLine]() {
                logLine(QStringLiteral("STEP 9b: Stop REAL OBS recording -> toast stays visible"));
                if (obs_frontend_recording_active()) {
                    obs_frontend_recording_stop();
                }
            });
            QTimer::singleShot(27200, this, [logLine, simPath, logPath]() {
                if (char* lastRec = obs_frontend_get_last_recording(); lastRec != nullptr) {
                    const QString recPath = QString::fromUtf8(lastRec);
                    bfree(lastRec);
                    if (!recPath.isEmpty() && QFile::exists(recPath)) {
                        const bool removed = QFile::remove(recPath);
                        logLine(QStringLiteral("STEP 9c: Cleaned up temp recording [%1] removed=%2")
                                    .arg(recPath).arg(removed ? 1 : 0));
                    }
                }
                logLine(QStringLiteral("STEP 10: Launch NON-OBS fullscreen app (3200ms) -> ONLY NOW toast MUST HIDE (deferred)!"));
                launchExternalSim(simPath, {QStringLiteral("--fullscreen"), QStringLiteral("3200")}, logPath);
            });
            QTimer::singleShot(32200, this, [mainWin, logLine]() {
                logLine(QStringLiteral("STEP 11a: Restore OBS & enter OBS native fullscreen -> existing toast MUST STAY VISIBLE in ObsCorner!"));
                mainWin->showNormal();
                mainWin->raise();
                mainWin->activateWindow();
                QTimer::singleShot(600, mainWin, [mainWin]() {
                    mainWin->showFullScreen();
                });
            });
            QTimer::singleShot(35600, this, [this, logLine, makeReq]() {
                logLine(QStringLiteral("STEP 11b: While OBS is ALREADY fullscreen, dismiss and call show() freshly -> MUST show in ObsCorner!"));
                controller_->dismiss(false);
                QTimer::singleShot(900, this, [this, makeReq]() {
                    controller_->show(makeReq());
                });
            });
            QTimer::singleShot(38800, this, [mainWin, logLine]() {
                logLine(QStringLiteral("STEP 12: Exit OBS native fullscreen -> returns to normal ObsCorner"));
                mainWin->showNormal();
                mainWin->raise();
                mainWin->activateWindow();
            });
            QTimer::singleShot(41400, this, [this, logLine]() {
                controller_->dismiss(true);
                logLine(QStringLiteral("=== SINGLE-DISPLAY REGRESSION DEMO COMPLETE ==="));
            });
        }, Qt::QueuedConnection);
    }

    void runMultiMonitorDemo() {
        QMetaObject::invokeMethod(this, [this]() {
            auto* mainWin = reinterpret_cast<QMainWindow*>(obs_frontend_get_main_window());
            if (mainWin == nullptr || controller_ == nullptr) {
                return;
            }
            const QString logPath = resolveLogPath();
            const QString simPath = resolveExternalSimPath();
            QFile::remove(logPath);
            auto logLine = [logPath](const QString& line) { appendLogLine(logPath, line); };

            logLine(QStringLiteral("=== START MULTI-MONITOR 3-DISPLAY DEMO (M1-M14, STANDALONE PLUGIN) ==="));
            logLine(QStringLiteral("ENV externalSim=[%1]").arg(simPath));

            const QList<QScreen*> screens = QGuiApplication::screens();
            auto screenIdxOf = [&screens](QScreen* s) -> int {
                return s != nullptr ? static_cast<int>(screens.indexOf(s)) : -1;
            };
            for (int i = 0; i < static_cast<int>(screens.size()); ++i) {
                const QRect g = screens[i]->geometry();
                const QRect a = screens[i]->availableGeometry();
                logLine(QStringLiteral("SCREEN[%1] name=[%2] dpr=%3 geom=(%4,%5 %6x%7) avail=(%8,%9 %10x%11)")
                            .arg(i).arg(screens[i]->name()).arg(screens[i]->devicePixelRatio(), 0, 'f', 1)
                            .arg(g.x()).arg(g.y()).arg(g.width()).arg(g.height())
                            .arg(a.x()).arg(a.y()).arg(a.width()).arg(a.height()));
            }

            QScreen* s0 = QGuiApplication::primaryScreen();
            if (s0 == nullptr && !screens.isEmpty()) {
                s0 = screens.first();
            }
            if (s0 == nullptr) {
                return;
            }
            QScreen* s1 = nullptr;
            QScreen* s2 = nullptr;
            for (QScreen* sc : screens) {
                if (sc == s0) {
                    continue;
                }
                if (sc->geometry().height() > sc->geometry().width() && s1 == nullptr) {
                    s1 = sc;
                } else if (s2 == nullptr) {
                    s2 = sc;
                }
            }
            if (s1 == nullptr) {
                s1 = (s2 != nullptr) ? s2 : s0;
            }
            if (s2 == nullptr) {
                s2 = s1;
            }
            const int idx0 = screenIdxOf(s0);
            const int idx1 = screenIdxOf(s1);
            const int idx2 = screenIdxOf(s2);
            logLine(QStringLiteral("ROLES: s0(primary)=[%1] s1(portrait)=[%2] s2(extLandscape)=[%3]")
                        .arg(idx0).arg(idx1).arg(idx2));

            auto* sampler = new QTimer(this);
            sampler->setInterval(400);
            QObject::connect(sampler, &QTimer::timeout, this, [logLine, mainWin, screens]() {
                auto findScrIdx = [&screens](const QPoint& pt) -> int {
                    QScreen* sc = QGuiApplication::screenAt(pt);
                    return sc != nullptr ? static_cast<int>(screens.indexOf(sc)) : -1;
                };
                const QRect mg = mainWin->frameGeometry();
                const int oScr = mainWin->screen() != nullptr
                                     ? static_cast<int>(screens.indexOf(mainWin->screen()))
                                     : findScrIdx(mg.center());
                bool visible = false;
                for (QWidget* w : QApplication::topLevelWidgets()) {
                    if (w->objectName() == QLatin1String("ciciFloatingToastWidget") && w->isVisible()) {
                        const QRect g = w->frameGeometry();
                        const int tScr = findScrIdx(g.center());
                        logLine(QStringLiteral("SAMPLE toast=(%1,%2 %3x%4) tScr=%5 dpr=%6 | obs=(%7,%8 %9x%10) oScr=%11 min=%12 fs=%13")
                                    .arg(g.x()).arg(g.y()).arg(g.width()).arg(g.height())
                                    .arg(tScr).arg(w->devicePixelRatioF(), 0, 'f', 1)
                                    .arg(mg.x()).arg(mg.y()).arg(mg.width()).arg(mg.height())
                                    .arg(oScr)
                                    .arg(mainWin->isMinimized() ? 1 : 0)
                                    .arg(mainWin->isFullScreen() ? 1 : 0));
                        visible = true;
                        break;
                    }
                }
                if (!visible) {
                    logLine(QStringLiteral("SAMPLE toast=HIDDEN | obs=(%1,%2 %3x%4) oScr=%5 min=%6 fs=%7")
                                .arg(mg.x()).arg(mg.y()).arg(mg.width()).arg(mg.height())
                                .arg(oScr)
                                .arg(mainWin->isMinimized() ? 1 : 0)
                                .arg(mainWin->isFullScreen() ? 1 : 0));
                }
            });
            sampler->start();
            QTimer::singleShot(85000, sampler, &QTimer::deleteLater);

            auto launchFullscreenOn = [simPath, logPath](QScreen* sc, int durationMs) {
                if (sc == nullptr) {
                    return;
                }
                const QRect g = sc->geometry();
                launchExternalSim(simPath, {QStringLiteral("--fullscreen-rect"), QString::number(g.x()),
                                            QString::number(g.y()), QString::number(g.width()),
                                            QString::number(g.height()), QString::number(durationMs)},
                                  logPath);
            };
            auto launchOccludeRect = [simPath, logPath](const QRect& r, int durationMs) {
                launchExternalSim(simPath, {QStringLiteral("--occlude"), QString::number(r.x()),
                                            QString::number(r.y()), QString::number(r.width()),
                                            QString::number(r.height()), QString::number(durationMs)},
                                  logPath);
            };
            auto launchTitledCoverRect = [simPath, logPath](const QRect& r, int durationMs) {
                launchExternalSim(simPath, {QStringLiteral("--titled-cover"), QString::number(r.x()),
                                            QString::number(r.y()), QString::number(r.width()),
                                            QString::number(r.height()), QString::number(durationMs)},
                                  logPath);
            };

            const QRect a2 = s2->availableGeometry();
            mainWin->showNormal();
            placeWindowOnScreen(mainWin, s0, 120, 80, 960, 620);
            mainWin->raise();
            mainWin->activateWindow();

            auto makeReq = [logLine]() {
                ToastRequest req;
                req.tone = ToastTone::Warning;
                req.title = QStringLiteral("Cici Multi-Monitor Test");
                req.message = QStringLiteral("Single persistent toast: follows OBS's display and defers ONLY when OBS's own display has a non-OBS fullscreen window.");
                req.actionText = QStringLiteral("Subscribe");
                req.autoHideMs = 0;
                req.onShown = [logLine](ToastAnchorMode m) {
                    logLine(QStringLiteral("EVENT onShown mode=%1").arg(modeName(m)));
                };
                req.onDismissed = [logLine](ToastAnchorMode m, ToastDismissReason r) {
                    logLine(QStringLiteral("EVENT onDismissed mode=%1 reason=%2").arg(modeName(m), reasonName(r)));
                };
                return req;
            };

            // M1: Cross-display + Mixed-DPI + Negative coords tracking.
            QTimer::singleShot(600, this, [this, logLine, makeReq, idx0]() {
                logLine(QStringLiteral("SCENARIO M1a: Show single toast on s0[%1]").arg(idx0));
                controller_->show(makeReq());
            });
            QTimer::singleShot(2600, this, [mainWin, s2, logLine, idx2]() {
                logLine(QStringLiteral("SCENARIO M1b: Move OBS to s2[%1]").arg(idx2));
                placeWindowOnScreen(mainWin, s2, 200, 120, 960, 620);
                mainWin->raise();
                mainWin->activateWindow();
            });
            QTimer::singleShot(5000, this, [mainWin, s1, logLine, idx1]() {
                logLine(QStringLiteral("SCENARIO M1c: Move OBS to s1[%1]").arg(idx1));
                placeWindowOnScreen(mainWin, s1, 60, 200, 920, 600);
                mainWin->raise();
                mainWin->activateWindow();
            });

            // M2: Straddling display boundary between s2 and s0 (supports both horizontal and vertical monitor layouts).
            QTimer::singleShot(7600, this, [mainWin, s0, s2, logLine, idx2]() {
                const QRect g0 = s0->geometry();
                const QRect g2 = s2->geometry();
                const QPoint d = g2.center() - g0.center();
                const int w = 900;
                const int h = 580;
                logLine(QStringLiteral("SCENARIO M2a: Straddle s2/s0 boundary (center in s2[%1])").arg(idx2));
                if (std::abs(d.x()) >= std::abs(d.y())) {
                    // Horizontal neighbors: straddle shared vertical edge, center inside s2.
                    const int edgeX = (g2.center().x() >= g0.center().x()) ? g2.left() : g0.left();
                    const int x = (g2.center().x() >= g0.center().x()) ? (edgeX - w / 2 + 120) : (edgeX - w / 2 - 120);
                    const int y = (std::max)(g0.top(), g2.top()) + 100;
                    mainWin->setGeometry(x, y, w, h);
                } else {
                    // Vertical neighbors: straddle shared horizontal edge, center inside s2.
                    const int edgeY = (g2.center().y() < g0.center().y()) ? g0.top() : g2.top();
                    const int y = (g2.center().y() < g0.center().y()) ? (edgeY - h / 2 - 100) : (edgeY - h / 2 + 100);
                    const int x = (std::max)(g0.left(), g2.left()) + 200;
                    mainWin->setGeometry(x, y, w, h);
                }
            });
            QTimer::singleShot(10000, this, [mainWin, s0, s2, logLine, idx0]() {
                const QRect g0 = s0->geometry();
                const QRect g2 = s2->geometry();
                const QPoint d = g2.center() - g0.center();
                const int w = 900;
                const int h = 580;
                logLine(QStringLiteral("SCENARIO M2b: Straddle s2/s0 boundary (center in s0[%1])").arg(idx0));
                if (std::abs(d.x()) >= std::abs(d.y())) {
                    const int edgeX = (g2.center().x() >= g0.center().x()) ? g2.left() : g0.left();
                    const int x = (g2.center().x() >= g0.center().x()) ? (edgeX - w / 2 - 120) : (edgeX - w / 2 + 120);
                    const int y = (std::max)(g0.top(), g2.top()) + 100;
                    mainWin->setGeometry(x, y, w, h);
                } else {
                    const int edgeY = (g2.center().y() < g0.center().y()) ? g0.top() : g2.top();
                    const int y = (g2.center().y() < g0.center().y()) ? (edgeY - h / 2 + 100) : (edgeY - h / 2 - 100);
                    const int x = (std::max)(g0.left(), g2.left()) + 200;
                    mainWin->setGeometry(x, y, w, h);
                }
            });

            // M3: Secondary display occlusion -> DesktopFallback on s2.
            QTimer::singleShot(12400, this, [mainWin, s2, logLine, idx2]() {
                logLine(QStringLiteral("SCENARIO M3a: Place OBS on s2[%1]").arg(idx2));
                placeWindowOnScreen(mainWin, s2, 200, 120, 960, 620);
                mainWin->raise();
                mainWin->activateWindow();
            });
            QTimer::singleShot(13400, this, [mainWin, launchOccludeRect, logLine, idx2]() {
                const QRect fg = mainWin->frameGeometry();
                logLine(QStringLiteral("SCENARIO M3b: Occlude OBS on s2[%1] (2600ms)").arg(idx2));
                launchOccludeRect(QRect(fg.right() - 420, fg.bottom() - 260, 440, 280), 2600);
            });

            // M4: Minimize OBS on portrait s1 -> DesktopFallback stays on s1.
            QTimer::singleShot(17400, this, [mainWin, s1, logLine, idx1]() {
                logLine(QStringLiteral("SCENARIO M4a: Place OBS on portrait s1[%1]").arg(idx1));
                placeWindowOnScreen(mainWin, s1, 60, 200, 920, 600);
                mainWin->raise();
                mainWin->activateWindow();
            });
            QTimer::singleShot(18600, this, [mainWin, logLine, idx1]() {
                logLine(QStringLiteral("SCENARIO M4b: Minimize OBS on s1[%1]").arg(idx1));
                mainWin->showMinimized();
            });
            QTimer::singleShot(21200, this, [mainWin, logLine, idx1]() {
                logLine(QStringLiteral("SCENARIO M4c: Restore OBS on s1[%1]").arg(idx1));
                mainWin->showNormal();
                mainWin->raise();
                mainWin->activateWindow();
            });

            // M5: Isolation Rule #1 - Fullscreen on s0 while OBS visible/minimized on s2 -> NO defer.
            QTimer::singleShot(22800, this, [mainWin, s2, logLine, idx2]() {
                logLine(QStringLiteral("SCENARIO M5a: Place OBS visible on s2[%1]").arg(idx2));
                placeWindowOnScreen(mainWin, s2, 200, 120, 960, 620);
                mainWin->raise();
                mainWin->activateWindow();
            });
            QTimer::singleShot(23600, this, [s0, launchFullscreenOn, logLine, idx0, idx2]() {
                logLine(QStringLiteral("SCENARIO M5a: Fullscreen on s0[%1] while OBS visible on s2[%2]").arg(idx0).arg(idx2));
                launchFullscreenOn(s0, 2600);
            });
            QTimer::singleShot(26800, this, [mainWin, logLine, idx2]() {
                logLine(QStringLiteral("SCENARIO M5b: Minimize OBS on s2[%1]").arg(idx2));
                mainWin->showMinimized();
            });
            QTimer::singleShot(27800, this, [s0, launchFullscreenOn, logLine, idx0, idx2]() {
                logLine(QStringLiteral("SCENARIO M5b: Fullscreen on s0[%1] while OBS minimized on s2[%2]").arg(idx0).arg(idx2));
                launchFullscreenOn(s0, 2600);
            });

            // M6: Isolation Rule #2 - Fullscreen on s2 (OBS's own display) -> defer & auto-recover.
            QTimer::singleShot(31200, this, [s2, launchFullscreenOn, logLine, idx2]() {
                logLine(QStringLiteral("SCENARIO M6a: Fullscreen on s2[%1] while OBS minimized on s2").arg(idx2));
                launchFullscreenOn(s2, 2800);
            });
            QTimer::singleShot(35400, this, [mainWin, logLine, idx2]() {
                logLine(QStringLiteral("SCENARIO M6b: Restore OBS visible on s2[%1]").arg(idx2));
                mainWin->showNormal();
                mainWin->raise();
                mainWin->activateWindow();
            });
            QTimer::singleShot(36400, this, [s2, launchFullscreenOn, logLine, idx2]() {
                logLine(QStringLiteral("SCENARIO M6b: Fullscreen on s2[%1] while OBS visible on s2").arg(idx2));
                launchFullscreenOn(s2, 2600);
            });

            // M7: Simultaneous fullscreen on BOTH s0 AND s1 while OBS on s2 -> NO defer.
            QTimer::singleShot(40400, this, [s0, s1, launchFullscreenOn, logLine, idx0, idx1, idx2]() {
                logLine(QStringLiteral("SCENARIO M7: Simultaneous fullscreen on s0[%1] & s1[%2] while OBS on s2[%3]")
                            .arg(idx0).arg(idx1).arg(idx2));
                launchFullscreenOn(s0, 2600);
                launchFullscreenOn(s1, 2600);
            });

            // M8: Secondary display s2 OBS native fullscreen Space (existing + fresh show()).
            QTimer::singleShot(43800, this, [mainWin, logLine, idx2]() {
                logLine(QStringLiteral("SCENARIO M8a: Enter OBS fullscreen on s2[%1]").arg(idx2));
                mainWin->raise();
                mainWin->activateWindow();
                mainWin->showFullScreen();
            });
            QTimer::singleShot(47000, this, [this, logLine, makeReq, idx2]() {
                logLine(QStringLiteral("SCENARIO M8b: Fresh dismiss + show() inside fullscreen OBS on s2[%1]").arg(idx2));
                controller_->dismiss(false);
                QTimer::singleShot(900, this, [this, makeReq]() {
                    controller_->show(makeReq());
                });
            });
            QTimer::singleShot(50200, this, [mainWin, logLine, idx2]() {
                logLine(QStringLiteral("SCENARIO M8c: Exit OBS fullscreen on s2[%1]").arg(idx2));
                mainWin->showNormal();
                mainWin->raise();
                mainWin->activateWindow();
            });

            // M9: Escape fullscreen by moving OBS from fullscreen-occupied s0 to free s2.
            QTimer::singleShot(51800, this, [mainWin, s0, logLine, idx0]() {
                logLine(QStringLiteral("SCENARIO M9a: Move OBS to s0[%1]").arg(idx0));
                placeWindowOnScreen(mainWin, s0, 120, 80, 960, 620);
            });
            QTimer::singleShot(52600, this, [s0, launchFullscreenOn, logLine, idx0]() {
                logLine(QStringLiteral("SCENARIO M9b: Fullscreen on s0[%1] (4000ms)").arg(idx0));
                launchFullscreenOn(s0, 4000);
            });
            QTimer::singleShot(54200, this, [mainWin, s2, logLine, idx0, idx2]() {
                logLine(QStringLiteral("SCENARIO M9c: Move OBS from fullscreen s0[%1] to free s2[%2]").arg(idx0).arg(idx2));
                placeWindowOnScreen(mainWin, s2, 200, 120, 960, 620);
            });

            // M10: hide()/show() on portrait secondary display s1.
            QTimer::singleShot(57400, this, [mainWin, s1, logLine, idx1]() {
                logLine(QStringLiteral("SCENARIO M10a: Place OBS on portrait s1[%1]").arg(idx1));
                placeWindowOnScreen(mainWin, s1, 60, 200, 920, 600);
                mainWin->raise();
                mainWin->activateWindow();
            });
            QTimer::singleShot(58400, this, [mainWin, logLine, idx1]() {
                logLine(QStringLiteral("SCENARIO M10b: mainWin->hide() on portrait s1[%1]").arg(idx1));
                mainWin->hide();
            });
            QTimer::singleShot(60200, this, [mainWin, logLine, idx1]() {
                logLine(QStringLiteral("SCENARIO M10c: mainWin->show() on portrait s1[%1]").arg(idx1));
                mainWin->show();
                mainWin->raise();
                mainWin->activateWindow();
            });

            // M11: Cross-screen occlusion spanning across s2's left display edge.
            QTimer::singleShot(61800, this, [mainWin, s2, logLine, idx2]() {
                logLine(QStringLiteral("SCENARIO M11a: Place OBS near left edge of s2[%1]").arg(idx2));
                placeWindowOnScreen(mainWin, s2, 20, 120, 880, 560);
                mainWin->raise();
                mainWin->activateWindow();
            });
            QTimer::singleShot(62800, this, [mainWin, a2, launchOccludeRect, logLine]() {
                const QRect fg = mainWin->frameGeometry();
                const int toastLeft = fg.right() - 348 - 16 + 1;
                const int toastTop = fg.bottom() - 150 - 32 + 1;
                const int crossLeft = a2.left() - 120;
                const QRect sliver(crossLeft, toastTop, (std::max)(200, (toastLeft + 50) - crossLeft), 190);
                logLine(QStringLiteral("SCENARIO M11b: Cross-screen 14%% sliver (%1,%2 %3x%4)")
                            .arg(sliver.x()).arg(sliver.y()).arg(sliver.width()).arg(sliver.height()));
                launchOccludeRect(sliver, 2000);
            });
            QTimer::singleShot(65400, this, [mainWin, a2, launchOccludeRect, logLine]() {
                const QRect fg = mainWin->frameGeometry();
                const int toastTop = fg.bottom() - 180 - 32 + 1;
                const int crossLeft = a2.left() - 120;
                const QRect heavy(crossLeft, toastTop, (std::max)(400, (fg.right() + 20) - crossLeft), 220);
                logLine(QStringLiteral("SCENARIO M11c: Cross-screen >80%% cover (%1,%2 %3x%4)")
                            .arg(heavy.x()).arg(heavy.y()).arg(heavy.width()).arg(heavy.height()));
                launchOccludeRect(heavy, 2200);
            });

            // M12: Portrait display s1 OBS native fullscreen Space.
            QTimer::singleShot(68400, this, [mainWin, s1, logLine, idx1]() {
                logLine(QStringLiteral("SCENARIO M12a: Enter OBS fullscreen on portrait s1[%1]").arg(idx1));
                placeWindowOnScreen(mainWin, s1, 60, 200, 920, 600);
                mainWin->raise();
                mainWin->activateWindow();
                QTimer::singleShot(500, mainWin, [mainWin]() {
                    mainWin->showFullScreen();
                });
            });
            QTimer::singleShot(71400, this, [this, logLine, makeReq, idx1]() {
                logLine(QStringLiteral("SCENARIO M12b: Fresh dismiss + show() inside fullscreen portrait OBS s1[%1]").arg(idx1));
                controller_->dismiss(false);
                QTimer::singleShot(700, this, [this, makeReq]() {
                    controller_->show(makeReq());
                });
            });
            QTimer::singleShot(73800, this, [mainWin, logLine, idx1]() {
                logLine(QStringLiteral("SCENARIO M12c: Exit OBS fullscreen on portrait s1[%1]").arg(idx1));
                mainWin->showNormal();
                mainWin->raise();
                mainWin->activateWindow();
            });

            // M13: Reverse M9 - move from free s2 into fullscreen s0 -> defer, then back to s2 -> recover.
            QTimer::singleShot(75200, this, [mainWin, s2, s0, launchFullscreenOn, logLine, idx0, idx2]() {
                placeWindowOnScreen(mainWin, s2, 200, 120, 960, 620);
                mainWin->raise();
                mainWin->activateWindow();
                logLine(QStringLiteral("SCENARIO M13a: OBS on free s2[%1], fullscreen on s0[%2] (4600ms)").arg(idx2).arg(idx0));
                launchFullscreenOn(s0, 4600);
            });
            QTimer::singleShot(76600, this, [mainWin, s0, logLine, idx0]() {
                logLine(QStringLiteral("SCENARIO M13b: Move OBS INTO fullscreen s0[%1]").arg(idx0));
                placeWindowOnScreen(mainWin, s0, 120, 80, 960, 620);
            });
            QTimer::singleShot(78200, this, [mainWin, s2, logLine, idx2]() {
                logLine(QStringLiteral("SCENARIO M13c: Move OBS BACK to free s2[%1]").arg(idx2));
                placeWindowOnScreen(mainWin, s2, 200, 120, 960, 620);
            });

            // M14: Maximized titled window covering s2 availableGeometry (with WS_CAPTION/WS_THICKFRAME on Windows) -> DesktopFallback, NOT defer.
            QTimer::singleShot(80400, this, [a2, launchTitledCoverRect, logLine, idx2]() {
                logLine(QStringLiteral("SCENARIO M14: Maximized titled app covering s2[%1] (%2,%3 %4x%5, NOT fullscreen)")
                            .arg(idx2).arg(a2.x()).arg(a2.y()).arg(a2.width()).arg(a2.height()));
                launchTitledCoverRect(a2, 2000);
            });

            QTimer::singleShot(83200, this, [this, mainWin, s0, logLine]() {
                placeWindowOnScreen(mainWin, s0, 120, 80, 960, 620);
                mainWin->raise();
                mainWin->activateWindow();
                controller_->dismiss(true);
                logLine(QStringLiteral("=== MULTI-MONITOR 3-DISPLAY DEMO (M1-M14) COMPLETE ==="));
            });
        }, Qt::QueuedConnection);
    }

    std::unique_ptr<ToastController> controller_;
    bool menuAdded_ = false;
};

ToastObsTestHarness* gHarness = nullptr;

void onFrontendEvent(enum obs_frontend_event event, void*) {
    if (gHarness == nullptr) {
        return;
    }
    if (event == OBS_FRONTEND_EVENT_FINISHED_LOADING) {
        gHarness->onFrontendLoaded();
    } else if (event == OBS_FRONTEND_EVENT_EXIT) {
        gHarness->shutdown();
    }
}

} // namespace

extern "C" {

OBS_DECLARE_MODULE()

bool obs_module_load(void) {
    gHarness = new ToastObsTestHarness();
    obs_frontend_add_event_callback(onFrontendEvent, nullptr);
    blog(LOG_INFO, "[cici-toast-test] standalone OBS test plugin loaded");
    return true;
}

void obs_module_unload(void) {
    obs_frontend_remove_event_callback(onFrontendEvent, nullptr);
    delete gHarness;
    gHarness = nullptr;
    blog(LOG_INFO, "[cici-toast-test] standalone OBS test plugin unloaded");
}

const char* obs_module_name(void) {
    return "Cici Toast Test Plugin (Dev Only)";
}

} // extern "C"
