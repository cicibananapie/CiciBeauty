// SPDX-FileCopyrightText: BANANAPIE LIMITED
// SPDX-License-Identifier: GPL-2.0-or-later
// See LICENSES/GPL-2.0-or-later.txt for the full license text.

#include <cstdlib>
#include <iostream>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

#include <QApplication>
#include <QElapsedTimer>
#include <QEvent>
#include <QLabel>
#include <QMainWindow>
#include <QPushButton>
#include <QThread>
#include <QTimer>

#include "cicibase.h"
#include "log.h"
#include "ui/floatingtoastwidget.h"
#include "ui/toastcontroller.h"
#include "ui/toastplatform.h"

struct ToastControllerTestAccess {
    using Environment = ToastController::Environment;
    using Decision = ToastController::Decision;

    static Decision evaluateDecision(const Environment& env) {
        return ToastController::evaluateDecision(env);
    }

    static FloatingToastWidget* activeToast(const ToastController& controller) {
        return controller.activeToast_.data();
    }

    static std::optional<ToastAnchorMode> activeMode(const ToastController& controller) {
        return controller.activeMode_;
    }

    static bool hasPending(const ToastController& controller) {
        return controller.pendingRequest_.has_value();
    }

    static QString pendingMessage(const ToastController& controller) {
        return controller.pendingRequest_.has_value() ? controller.pendingRequest_->message : QString();
    }

    static bool desktopGuardActive(const ToastController& controller) {
        return controller.desktopGuardTimer_ != nullptr && controller.desktopGuardTimer_->isActive();
    }

    static void reevaluate(ToastController& controller) {
        controller.reevaluateState();
    }
};

namespace {

int gFailures = 0;

void check(bool condition, const char* expr, int line) {
    if (!condition) {
        std::cerr << "FAIL line " << line << ": " << expr << std::endl;
        ++gFailures;
    }
}

#define CHECK(expr) check((expr), #expr, __LINE__)

void waitMs(int ms) {
    QElapsedTimer timer;
    timer.start();
    while (timer.elapsed() < ms) {
        QApplication::processEvents(QEventLoop::AllEvents, 10);
        QThread::msleep(5);
    }
    QApplication::processEvents();
}

template <typename Predicate>
bool waitUntil(Predicate&& predicate, int timeoutMs) {
    QElapsedTimer timer;
    timer.start();
    while (!predicate() && timer.elapsed() < timeoutMs) {
        QApplication::processEvents(QEventLoop::AllEvents, 10);
        QThread::msleep(5);
    }
    QApplication::processEvents();
    return predicate();
}

QPushButton* findButtonByObjectName(QWidget& root, const QString& objectName) {
    for (auto* button : root.findChildren<QPushButton*>()) {
        if (button->objectName() == objectName) {
            return button;
        }
    }
    return nullptr;
}

QLabel* findLabelByObjectName(QWidget& root, const QString& objectName) {
    for (auto* label : root.findChildren<QLabel*>()) {
        if (label->objectName() == objectName) {
            return label;
        }
    }
    return nullptr;
}

void testMultiMonitorPositionAndClamping() {
    const QSize toastSize(340, 96);

    // 1. Primary screen ObsCorner: anchored near bottom-right of host window, strictly inside screen.
    {
        const QRect screen(0, 0, 1920, 1040);
        const QRect host(100, 80, 1280, 720);
        const QPoint pos = ToastPlatform::detail::clampToastPositionToScreen(toastSize, host, screen,
                                                                     ToastAnchorMode::ObsCorner);
        const QRect placed(pos, toastSize);
        CHECK(screen.contains(placed));
        CHECK(placed.right() < host.right());
        CHECK(placed.bottom() < host.bottom());
        CHECK(placed.right() >= host.right() - 32);
        CHECK(placed.bottom() >= host.bottom() - 48);
    }

    // 2. Secondary monitor to the left / above primary (negative coordinates).
    {
        const QRect leftScreen(-1920, -200, 1920, 1080);
        const QRect host(-1700, -120, 1200, 760);
        const QPoint pos = ToastPlatform::detail::clampToastPositionToScreen(toastSize, host, leftScreen,
                                                                     ToastAnchorMode::ObsCorner);
        const QRect placed(pos, toastSize);
        CHECK(leftScreen.contains(placed));
        CHECK(placed.left() < 0 && placed.right() < 0);
        CHECK(placed.right() < host.right());
        CHECK(placed.bottom() < host.bottom());
    }

    // 3. Host dragged partially off the right/bottom edges -> toast clamped cleanly inside available screen.
    {
        const QRect screen(0, 0, 1920, 1040);
        const QRect offscreenHost(1500, 800, 900, 600);
        const QPoint pos = ToastPlatform::detail::clampToastPositionToScreen(toastSize, offscreenHost, screen,
                                                                     ToastAnchorMode::ObsCorner);
        const QRect placed(pos, toastSize);
        CHECK(screen.contains(placed));
        CHECK(placed.right() <= screen.right());
        CHECK(placed.bottom() <= screen.bottom());
    }

    // 4. DesktopFallback anchors to platform-native corner within screenAvailable.
    {
        const QRect screen(0, 25, 1920, 1015);
        const QPoint pos = ToastPlatform::detail::clampToastPositionToScreen(toastSize, QRect(), screen,
                                                                     ToastAnchorMode::DesktopFallback);
        const QRect placed(pos, toastSize);
        CHECK(screen.contains(placed));
        CHECK(placed.right() >= screen.right() - 32);
#if CICI_OS_MACOS
        CHECK(placed.top() <= screen.top() + 32);
#elif CICI_OS_WINDOWS
        CHECK(placed.bottom() >= screen.bottom() - 32);
#else
#error "Unsupported platform"
#endif
    }
}

void testMultiRectOcclusionGeometry() {
    const QRect target(100, 100, 200, 100); // area = 20,000

    // Empty target or no upper rects -> not occluded.
    CHECK(!ToastPlatform::detail::isRectOccludedByUpperRects(QRect(), {QRect(0, 0, 500, 500)}));
    CHECK(!ToastPlatform::detail::isRectOccludedByUpperRects(target, {}));

    // Disjoint upper rect -> not occluded.
    CHECK(!ToastPlatform::detail::isRectOccludedByUpperRects(target, {QRect(400, 400, 300, 300)}));

    // Single upper rect covering 20% (80% visible >= 70%) -> not occluded.
    CHECK(!ToastPlatform::detail::isRectOccludedByUpperRects(target, {QRect(100, 100, 40, 100)}));

    // Single upper rect covering 35% (65% visible < 70%) -> occluded.
    CHECK(ToastPlatform::detail::isRectOccludedByUpperRects(target, {QRect(100, 100, 70, 100)}));

    // Full cover -> occluded.
    CHECK(ToastPlatform::detail::isRectOccludedByUpperRects(target, {QRect(0, 0, 800, 600)}));

    // Two disjoint upper rects covering 20% + 20% = 40% (60% visible < 70%) -> occluded.
    CHECK(ToastPlatform::detail::isRectOccludedByUpperRects(
        target, {QRect(100, 100, 40, 100), QRect(260, 100, 40, 100)}));

    // Two overlapping upper rects covering the SAME 20% strip (union = 20%, 80% visible >= 70%) -> NOT occluded.
    CHECK(!ToastPlatform::detail::isRectOccludedByUpperRects(
        target, {QRect(100, 100, 40, 100), QRect(90, 90, 50, 120)}));

    // Negative multi-monitor coordinates.
    const QRect negTarget(-500, -300, 200, 100);
    CHECK(!ToastPlatform::detail::isRectOccludedByUpperRects(negTarget, {QRect(-500, -300, 40, 100)}));
    CHECK(ToastPlatform::detail::isRectOccludedByUpperRects(negTarget, {QRect(-500, -300, 80, 100)}));
}

void testEvaluateToastDecisionTree() {
    using Env = ToastControllerTestAccess::Environment;
    using Decision = ToastControllerTestAccess::Decision;

    // 1. Non-OBS fullscreen window on OBS's display always defers to pending.
    {
        Env env;
        env.hostScreenHasFullscreenWindow = true;
        env.obsWindowVisible = true;
        CHECK(ToastControllerTestAccess::evaluateDecision(env) == Decision::DeferPending);
    }
    {
        Env env;
        env.hostScreenHasFullscreenWindow = true;
        env.obsWindowVisible = true;
        env.obsWindowMinimized = true;
        CHECK(ToastControllerTestAccess::evaluateDecision(env) == Decision::DeferPending);
    }

    // 2. No fullscreen blocker + OBS visible, not minimized, and toast area not occluded -> ObsCorner.
    {
        Env env;
        env.obsWindowVisible = true;
        CHECK(ToastControllerTestAccess::evaluateDecision(env) == Decision::ShowObsCorner);
    }

    // 3. No fullscreen blocker + OBS minimized/occluded/hidden -> DesktopFallback on OBS's display.
    {
        Env env;
        env.obsWindowVisible = true;
        env.obsWindowMinimized = true;
        CHECK(ToastControllerTestAccess::evaluateDecision(env) == Decision::ShowDesktopFallback);
    }
    {
        Env env;
        env.obsWindowVisible = true;
        env.obsToastAreaOccluded = true;
        CHECK(ToastControllerTestAccess::evaluateDecision(env) == Decision::ShowDesktopFallback);
    }
    {
        Env env;
        env.obsWindowVisible = false;
        CHECK(ToastControllerTestAccess::evaluateDecision(env) == Decision::ShowDesktopFallback);
    }
}

void testFloatingToastWidgetContentAndAttributes() {
    FloatingToastWidget widget(nullptr, ToastPlatform::windowFlagsForMode(ToastAnchorMode::DesktopFallback));
    CHECK(widget.testAttribute(Qt::WA_ShowWithoutActivating));
    CHECK(widget.focusPolicy() == Qt::NoFocus);

    widget.setContent(ToastTone::Warning, QStringLiteral("Trial Ending"),
                      QStringLiteral("2 minutes left today"), QStringLiteral("Subscribe"), 0);
    widget.show();
    QApplication::processEvents();

    auto* titleLabel = findLabelByObjectName(widget, QStringLiteral("toastTitleLabel"));
    auto* messageLabel = findLabelByObjectName(widget, QStringLiteral("toastMessageLabel"));
    auto* actionButton = findButtonByObjectName(widget, QStringLiteral("toastActionButton"));
    auto* closeButton = findButtonByObjectName(widget, QStringLiteral("toastCloseButton"));

    CHECK(titleLabel != nullptr && !titleLabel->isHidden() && titleLabel->text() == QStringLiteral("Trial Ending"));
    CHECK(messageLabel != nullptr && !messageLabel->isHidden() &&
          messageLabel->text() == QStringLiteral("2 minutes left today"));
    CHECK(actionButton != nullptr && !actionButton->isHidden() &&
          actionButton->text() == QStringLiteral("Subscribe"));
    CHECK(closeButton != nullptr && !closeButton->isHidden());

    // Optional title and actionText hide cleanly when empty.
    widget.setContent(ToastTone::Info, QString(), QStringLiteral("Watermark enabled"), QString(), 0);
    QApplication::processEvents();
    CHECK(titleLabel != nullptr && titleLabel->isHidden());
    CHECK(actionButton != nullptr && actionButton->isHidden());
    CHECK(closeButton != nullptr && !closeButton->isHidden());
}

void testFloatingToastWidgetActionAndCloseButtons() {
    // Primary action button triggers actionClicked and closes with ActionClicked.
    {
        FloatingToastWidget widget;
        widget.setContent(ToastTone::Urgent, QStringLiteral("Limit Reached"),
                          QStringLiteral("Daily free limit reached"), QStringLiteral("Subscribe"), 0);
        int actionCount = 0;
        std::vector<ToastDismissReason> closedReasons;
        QObject::connect(&widget, &FloatingToastWidget::actionClicked, [&]() { ++actionCount; });
        QObject::connect(&widget, &FloatingToastWidget::closed,
                         [&](ToastDismissReason reason) { closedReasons.push_back(reason); });

        widget.show();
        widget.startPresentation();
        QApplication::processEvents();

        auto* actionButton = findButtonByObjectName(widget, QStringLiteral("toastActionButton"));
        CHECK(actionButton != nullptr);
        if (actionButton != nullptr) {
            actionButton->click();
        }
        CHECK(waitUntil([&]() { return !closedReasons.empty(); }, 1000));
        CHECK(actionCount == 1);
        CHECK(closedReasons.size() == 1 && closedReasons[0] == ToastDismissReason::ActionClicked);
        CHECK(widget.isHidden());
    }

    // Close button closes with UserClose and does not fire actionClicked.
    {
        FloatingToastWidget widget;
        widget.setContent(ToastTone::Info, QString(), QStringLiteral("Info message"), QStringLiteral("Upgrade"), 0);
        int actionCount = 0;
        std::vector<ToastDismissReason> closedReasons;
        QObject::connect(&widget, &FloatingToastWidget::actionClicked, [&]() { ++actionCount; });
        QObject::connect(&widget, &FloatingToastWidget::closed,
                         [&](ToastDismissReason reason) { closedReasons.push_back(reason); });

        widget.show();
        widget.startPresentation();
        QApplication::processEvents();

        auto* closeButton = findButtonByObjectName(widget, QStringLiteral("toastCloseButton"));
        CHECK(closeButton != nullptr);
        if (closeButton != nullptr) {
            closeButton->click();
        }
        CHECK(waitUntil([&]() { return !closedReasons.empty(); }, 1000));
        CHECK(actionCount == 0);
        CHECK(closedReasons.size() == 1 && closedReasons[0] == ToastDismissReason::UserClose);
        CHECK(widget.isHidden());
    }
}

void testFloatingToastWidgetAutoHideAndHoverPause() {
    FloatingToastWidget widget;
    widget.setContent(ToastTone::Info, QString(), QStringLiteral("Auto hide test"), QString(), 120);

    std::vector<ToastDismissReason> closedReasons;
    QObject::connect(&widget, &FloatingToastWidget::closed,
                     [&](ToastDismissReason reason) { closedReasons.push_back(reason); });

    widget.show();
    widget.startPresentation();
    waitMs(35);
    CHECK(closedReasons.empty());
    CHECK(widget.remainingAutoHideMs() > 0);

    // Hover pauses countdown beyond the original 120ms timeout.
    QEvent enterEvent(QEvent::Enter);
    QApplication::sendEvent(&widget, &enterEvent);
    const int pausedRemaining = widget.remainingAutoHideMs();
    CHECK(pausedRemaining > 0);
    waitMs(160);
    CHECK(closedReasons.empty());
    CHECK(!widget.isHidden());
    CHECK(widget.remainingAutoHideMs() == pausedRemaining);

    // Leave resumes countdown and closes with Timeout.
    QEvent leaveEvent(QEvent::Leave);
    QApplication::sendEvent(&widget, &leaveEvent);
    CHECK(waitUntil([&]() { return !closedReasons.empty(); }, 1000));
    CHECK(closedReasons.size() == 1 && closedReasons[0] == ToastDismissReason::Timeout);
    CHECK(widget.isHidden());
}

void testFloatingToastWidgetPersistentAndIdempotentDismiss() {
    FloatingToastWidget widget;
    widget.setContent(ToastTone::Urgent, QString(), QStringLiteral("Persistent toast"), QString(), 0);

    std::vector<ToastDismissReason> closedReasons;
    QObject::connect(&widget, &FloatingToastWidget::closed,
                     [&](ToastDismissReason reason) { closedReasons.push_back(reason); });

    widget.show();
    widget.startPresentation();
    waitMs(120);
    CHECK(closedReasons.empty());
    CHECK(!widget.isHidden());
    CHECK(widget.remainingAutoHideMs() == 0);

    widget.dismiss(ToastDismissReason::Programmatic, false);
    widget.dismiss(ToastDismissReason::Programmatic, false);
    QApplication::processEvents();
    CHECK(closedReasons.size() == 1 && closedReasons[0] == ToastDismissReason::Programmatic);
    CHECK(widget.isHidden());
}

struct ControllerTestHarness {
    QMainWindow obsWindow;
    bool occluded = false;
    bool hostScreenFullscreen = false;
    std::unique_ptr<ToastController> controller;

    ControllerTestHarness() {
        obsWindow.resize(960, 640);
        obsWindow.show();
        QApplication::processEvents();

        ToastController::Dependencies deps;
        deps.obsMainWindow = [this]() -> QWidget* { return &obsWindow; };
        deps.isWindowRectOccluded = [this](QWidget*, const QRect&) { return occluded; };
        deps.hasFullscreenWindowOnHostScreen = [this](QWidget*) { return hostScreenFullscreen; };

        controller = std::make_unique<ToastController>(std::move(deps));
        controller->attach();
    }

    ~ControllerTestHarness() {
        if (controller != nullptr) {
            controller->detach();
            controller.reset();
        }
    }
};

void testControllerObsCornerShowActionAndReplacement() {
    ControllerTestHarness h;

    std::vector<ToastAnchorMode> shownA;
    std::vector<std::pair<ToastAnchorMode, ToastDismissReason>> dismissedA;
    int actionA = 0;

    ToastRequest reqA;
    reqA.tone = ToastTone::Info;
    reqA.message = QStringLiteral("Stage 2 watermark active");
    reqA.actionText = QStringLiteral("Subscribe");
    reqA.autoHideMs = 0;
    reqA.onShown = [&](ToastAnchorMode mode) { shownA.push_back(mode); };
    reqA.onAction = [&](ToastAnchorMode) { ++actionA; };
    reqA.onDismissed = [&](ToastAnchorMode mode, ToastDismissReason reason) {
        dismissedA.emplace_back(mode, reason);
    };

    h.controller->show(reqA);
    QApplication::processEvents();

    CHECK(ToastControllerTestAccess::activeToast(*h.controller) != nullptr);
    CHECK(ToastControllerTestAccess::activeMode(*h.controller) == ToastAnchorMode::ObsCorner);
    CHECK(ToastControllerTestAccess::desktopGuardActive(*h.controller));
    CHECK(shownA.size() == 1 && shownA[0] == ToastAnchorMode::ObsCorner);

    // Replacing active toast notifies Replaced on A and shows B.
    std::vector<ToastAnchorMode> shownB;
    std::vector<ToastAnchorMode> actionB;
    std::vector<std::pair<ToastAnchorMode, ToastDismissReason>> dismissedB;

    ToastRequest reqB;
    reqB.tone = ToastTone::Urgent;
    reqB.message = QStringLiteral("Daily limit reached");
    reqB.actionText = QStringLiteral("Upgrade");
    reqB.autoHideMs = 0;
    reqB.onShown = [&](ToastAnchorMode mode) { shownB.push_back(mode); };
    reqB.onAction = [&](ToastAnchorMode mode) { actionB.push_back(mode); };
    reqB.onDismissed = [&](ToastAnchorMode mode, ToastDismissReason reason) {
        dismissedB.emplace_back(mode, reason);
    };

    h.controller->show(reqB);
    QApplication::processEvents();

    CHECK(dismissedA.size() == 1 && dismissedA[0].first == ToastAnchorMode::ObsCorner &&
          dismissedA[0].second == ToastDismissReason::Replaced);
    CHECK(actionA == 0);
    CHECK(shownB.size() == 1 && shownB[0] == ToastAnchorMode::ObsCorner);

    // Clicking action on B invokes onAction + onDismissed(ActionClicked) and clears active toast.
    auto* activeWidget = ToastControllerTestAccess::activeToast(*h.controller);
    CHECK(activeWidget != nullptr);
    if (activeWidget != nullptr) {
        auto* btn = findButtonByObjectName(*activeWidget, QStringLiteral("toastActionButton"));
        CHECK(btn != nullptr);
        if (btn != nullptr) {
            btn->click();
        }
    }
    CHECK(waitUntil([&]() { return !dismissedB.empty(); }, 1000));
    CHECK(actionB.size() == 1 && actionB[0] == ToastAnchorMode::ObsCorner);
    CHECK(dismissedB.size() == 1 && dismissedB[0].second == ToastDismissReason::ActionClicked);
    CHECK(ToastControllerTestAccess::activeToast(*h.controller) == nullptr);
    CHECK(!ToastControllerTestAccess::desktopGuardActive(*h.controller));
}

void testControllerDesktopFallbackWhenObsOccluded() {
    ControllerTestHarness h;
    h.occluded = true;

    std::vector<ToastAnchorMode> shownModes;
    ToastRequest req;
    req.tone = ToastTone::Warning;
    req.message = QStringLiteral("2 minutes left");
    req.actionText = QStringLiteral("Subscribe");
    req.autoHideMs = 0;
    req.onShown = [&](ToastAnchorMode mode) { shownModes.push_back(mode); };
    h.controller->show(req);
    QApplication::processEvents();

    CHECK(shownModes.size() == 1 && shownModes[0] == ToastAnchorMode::DesktopFallback);
    CHECK(ToastControllerTestAccess::activeMode(*h.controller) == ToastAnchorMode::DesktopFallback);
    CHECK(ToastControllerTestAccess::desktopGuardActive(*h.controller));

    h.controller->dismiss(false);
    QApplication::processEvents();
    CHECK(ToastControllerTestAccess::activeToast(*h.controller) == nullptr);
    CHECK(!ToastControllerTestAccess::desktopGuardActive(*h.controller));
}

void testControllerPendingDeferOverwriteAndFlushOnFullscreenExit() {
    ControllerTestHarness h;
    h.occluded = true;
    h.hostScreenFullscreen = true;

    int warnShown = 0;
    ToastRequest warnReq;
    warnReq.tone = ToastTone::Warning;
    warnReq.message = QStringLiteral("2 minutes left");
    warnReq.autoHideMs = 0;
    warnReq.onShown = [&](ToastAnchorMode) { ++warnShown; };

    h.controller->show(warnReq);
    CHECK(warnShown == 0);
    CHECK(ToastControllerTestAccess::activeToast(*h.controller) == nullptr);
    CHECK(ToastControllerTestAccess::hasPending(*h.controller));
    CHECK(ToastControllerTestAccess::desktopGuardActive(*h.controller));
    CHECK(ToastControllerTestAccess::pendingMessage(*h.controller) == QStringLiteral("2 minutes left"));

    // Newer deferred request overwrites the single pending slot.
    std::vector<ToastAnchorMode> limitShown;
    ToastRequest limitReq;
    limitReq.tone = ToastTone::Urgent;
    limitReq.message = QStringLiteral("Daily limit reached");
    limitReq.autoHideMs = 0;
    limitReq.onShown = [&](ToastAnchorMode mode) { limitShown.push_back(mode); };

    h.controller->show(limitReq);
    CHECK(limitShown.empty());
    CHECK(ToastControllerTestAccess::pendingMessage(*h.controller) == QStringLiteral("Daily limit reached"));

    // Exiting fullscreen on OBS's display flushes ONLY the latest pending toast via the guard timer.
    h.hostScreenFullscreen = false;
    CHECK(waitUntil([&]() {
        return ToastControllerTestAccess::activeMode(*h.controller) == ToastAnchorMode::DesktopFallback;
    }, 900));

    CHECK(warnShown == 0);
    CHECK(limitShown.size() == 1 && limitShown[0] == ToastAnchorMode::DesktopFallback);
    CHECK(!ToastControllerTestAccess::hasPending(*h.controller));
    h.controller->dismiss(false);
    QApplication::processEvents();
    CHECK(!ToastControllerTestAccess::desktopGuardActive(*h.controller));
}

void testControllerDynamicModeSwitchingAndFullscreenGuard() {
    ControllerTestHarness h;

    int shownCount = 0;
    int dismissedCount = 0;
    ToastRequest req;
    req.tone = ToastTone::Warning;
    req.message = QStringLiteral("Dynamic mode test");
    req.autoHideMs = 5000;
    req.onShown = [&](ToastAnchorMode) { ++shownCount; };
    req.onDismissed = [&](ToastAnchorMode, ToastDismissReason) { ++dismissedCount; };

    // Start in ObsCorner.
    h.controller->show(req);
    QApplication::processEvents();
    CHECK(ToastControllerTestAccess::activeMode(*h.controller) == ToastAnchorMode::ObsCorner);
    CHECK(shownCount == 1);
    CHECK(dismissedCount == 0);

    // OBS gets covered when user switches to another app (WindowDeactivate) -> switches synchronously to DesktopFallback.
    h.occluded = true;
    QEvent deactivateEvent(QEvent::WindowDeactivate);
    QApplication::sendEvent(&h.obsWindow, &deactivateEvent);
    QApplication::processEvents();
    CHECK(ToastControllerTestAccess::activeMode(*h.controller) == ToastAnchorMode::DesktopFallback);
    CHECK(ToastControllerTestAccess::desktopGuardActive(*h.controller));
    CHECK(shownCount == 1);
    CHECK(dismissedCount == 0);
    auto* desktopWidget = ToastControllerTestAccess::activeToast(*h.controller);
    CHECK(desktopWidget != nullptr && desktopWidget->remainingAutoHideMs() > 0 &&
          desktopWidget->remainingAutoHideMs() <= 5000);

    // OS-forced move on activeToast_ (e.g. macOS Fullscreen Space centering) snaps back immediately via QEvent::Move.
    if (desktopWidget != nullptr) {
        const QPoint expectedPos = desktopWidget->pos();
        desktopWidget->move(expectedPos + QPoint(-180, 120));
        QApplication::processEvents();
        CHECK(desktopWidget->pos() == expectedPos);
    }

    // OBS becomes visible/un-occluded again -> switches back to ObsCorner without re-firing onShown.
    h.occluded = false;
    ToastControllerTestAccess::reevaluate(*h.controller);
    QApplication::processEvents();
    CHECK(ToastControllerTestAccess::activeMode(*h.controller) == ToastAnchorMode::ObsCorner);
    CHECK(ToastControllerTestAccess::desktopGuardActive(*h.controller));
    CHECK(shownCount == 1);
    CHECK(dismissedCount == 0);

    // External window covers already-inactive OBS (no WindowDeactivate event) -> guard timer catches it.
    h.occluded = true;
    CHECK(waitUntil([&]() {
        return ToastControllerTestAccess::activeMode(*h.controller) == ToastAnchorMode::DesktopFallback;
    }, 900));
    CHECK(shownCount == 1);
    CHECK(dismissedCount == 0);

    // Non-OBS fullscreen window appears on OBS's display -> hides into pending and keeps guard timer running.
    h.hostScreenFullscreen = true;
    ToastControllerTestAccess::reevaluate(*h.controller);
    QApplication::processEvents();
    CHECK(ToastControllerTestAccess::activeToast(*h.controller) == nullptr);
    CHECK(ToastControllerTestAccess::desktopGuardActive(*h.controller));
    CHECK(ToastControllerTestAccess::hasPending(*h.controller));
    CHECK(dismissedCount == 0);

    // Fullscreen exits while OBS remains occluded (no OBS event) -> timer flushes to DesktopFallback.
    h.hostScreenFullscreen = false;
    CHECK(waitUntil([&]() {
        return ToastControllerTestAccess::activeMode(*h.controller) == ToastAnchorMode::DesktopFallback;
    }, 900));
    CHECK(!ToastControllerTestAccess::hasPending(*h.controller));
    CHECK(ToastControllerTestAccess::desktopGuardActive(*h.controller));
    // Resuming an already-shown toast after fullscreen deferral must not re-fire onShown.
    CHECK(shownCount == 1);
    CHECK(dismissedCount == 0);

    // User switches back to OBS -> returns to ObsCorner cleanly.
    h.occluded = false;
    QEvent activateEvent(QEvent::WindowActivate);
    QApplication::sendEvent(&h.obsWindow, &activateEvent);
    QApplication::processEvents();
    CHECK(ToastControllerTestAccess::activeMode(*h.controller) == ToastAnchorMode::ObsCorner);
    CHECK(ToastControllerTestAccess::desktopGuardActive(*h.controller));

    h.controller->dismiss(false);
    QApplication::processEvents();
    CHECK(!ToastControllerTestAccess::desktopGuardActive(*h.controller));
}

void testControllerDismissClearsActiveAndPending() {
    ControllerTestHarness h;

    // 1. Dismissing an active toast notifies Programmatic and stops guard timer.
    int dismissedCount = 0;
    ToastRequest req;
    req.message = QStringLiteral("Dismiss active test");
    req.autoHideMs = 0;
    req.onDismissed = [&](ToastAnchorMode, ToastDismissReason reason) {
        if (reason == ToastDismissReason::Programmatic) {
            ++dismissedCount;
        }
    };
    h.controller->show(req);
    QApplication::processEvents();
    CHECK(ToastControllerTestAccess::activeMode(*h.controller) == ToastAnchorMode::ObsCorner);

    h.controller->dismiss(false);
    QApplication::processEvents();
    CHECK(ToastControllerTestAccess::activeToast(*h.controller) == nullptr);
    CHECK(dismissedCount == 1);
    CHECK(!ToastControllerTestAccess::desktopGuardActive(*h.controller));

    // 2. Dismissing while a deferred toast is pending clears pending and stops guard timer.
    h.hostScreenFullscreen = true;
    h.controller->show(req);
    QApplication::processEvents();
    CHECK(ToastControllerTestAccess::hasPending(*h.controller));
    CHECK(ToastControllerTestAccess::desktopGuardActive(*h.controller));

    h.controller->dismiss(false);
    QApplication::processEvents();
    CHECK(!ToastControllerTestAccess::hasPending(*h.controller));
    CHECK(ToastControllerTestAccess::activeToast(*h.controller) == nullptr);
    CHECK(!ToastControllerTestAccess::desktopGuardActive(*h.controller));
    // Never-shown deferred toast must not emit onDismissed when cleared.
    CHECK(dismissedCount == 1);

    // 3. Already-shown toast deferred by fullscreen emits onDismissed(Programmatic) if dismissed while deferred.
    h.hostScreenFullscreen = false;
    h.controller->show(req);
    QApplication::processEvents();
    CHECK(ToastControllerTestAccess::activeMode(*h.controller) == ToastAnchorMode::ObsCorner);
    h.hostScreenFullscreen = true;
    ToastControllerTestAccess::reevaluate(*h.controller);
    QApplication::processEvents();
    CHECK(ToastControllerTestAccess::hasPending(*h.controller));
    CHECK(dismissedCount == 1);

    h.controller->dismiss(false);
    QApplication::processEvents();
    CHECK(!ToastControllerTestAccess::hasPending(*h.controller));
    CHECK(dismissedCount == 2);

    // 4. Already-shown toast deferred by fullscreen emits onDismissed(Replaced) if overwritten by show(newReq).
    h.hostScreenFullscreen = false;
    std::vector<ToastDismissReason> replacedReasons;
    ToastRequest reqReplace;
    reqReplace.tone = ToastTone::Warning;
    reqReplace.message = QStringLiteral("Deferred replace symmetry");
    reqReplace.autoHideMs = 0;
    reqReplace.onDismissed = [&](ToastAnchorMode mode, ToastDismissReason reason) {
        CHECK(mode == ToastAnchorMode::ObsCorner);
        replacedReasons.push_back(reason);
    };
    h.controller->show(reqReplace);
    QApplication::processEvents();
    h.hostScreenFullscreen = true;
    ToastControllerTestAccess::reevaluate(*h.controller);
    QApplication::processEvents();
    CHECK(replacedReasons.empty());

    ToastRequest reqNew;
    reqNew.tone = ToastTone::Info;
    reqNew.message = QStringLiteral("Replacement while deferred");
    reqNew.autoHideMs = 0;
    h.controller->show(reqNew);
    QApplication::processEvents();
    CHECK(replacedReasons.size() == 1);
    CHECK(replacedReasons[0] == ToastDismissReason::Replaced);
    h.controller->dismiss(false);
}

void testControllerSyncSubscriptionStatus() {
    ControllerTestHarness h;

    auto activeTitle = [&]() -> QString {
        auto* toast = ToastControllerTestAccess::activeToast(*h.controller);
        if (toast == nullptr) {
            return {};
        }
        auto* label = findLabelByObjectName(*toast, QStringLiteral("toastTitleLabel"));
        return label != nullptr ? label->text() : QString();
    };

    auto makeStatus = [](const char8_t* uid,
                         SubscriptionType type,
                         uint32_t daysBeforeExpire = 0,
                         uint32_t dailyRemainingSeconds = 0) {
        SubscriptionStatus status;
        status.uid = uid;
        status.type = type;
        status.daysBeforeExpire = daysBeforeExpire;
        status.dailyRemainingSeconds = dailyRemainingSeconds;
        return status;
    };

    int upgradeClicks = 0;
    auto onUpgrade = [&]() { ++upgradeClicks; };

    // 1. Empty UID never shows a toast.
    h.controller->syncSubscriptionStatus(
        makeStatus(u8"", SubscriptionType::DailyFree, 0, 600), onUpgrade);
    QApplication::processEvents();
    CHECK(ToastControllerTestAccess::activeToast(*h.controller) == nullptr);

    // 2. FreeTrial > 1 day shows no toast; days == 1 shows Stage 1 ending toast once.
    h.controller->syncSubscriptionStatus(
        makeStatus(u8"user-a", SubscriptionType::FreeTrial, 3, 0), onUpgrade);
    QApplication::processEvents();
    CHECK(ToastControllerTestAccess::activeToast(*h.controller) == nullptr);

    h.controller->syncSubscriptionStatus(
        makeStatus(u8"user-a", SubscriptionType::FreeTrial, 1, 0), onUpgrade);
    QApplication::processEvents();
    CHECK(activeTitle() == QStringLiteral("Free Trial Ending Soon"));

    h.controller->dismiss(false);
    QApplication::processEvents();
    CHECK(ToastControllerTestAccess::activeToast(*h.controller) == nullptr);

    // Repeating FreeTrial day 1 must be deduplicated.
    h.controller->syncSubscriptionStatus(
        makeStatus(u8"user-a", SubscriptionType::FreeTrial, 1, 0), onUpgrade);
    QApplication::processEvents();
    CHECK(ToastControllerTestAccess::activeToast(*h.controller) == nullptr);

    // 3. WatermarkTrial shows once and deduplicates.
    h.controller->syncSubscriptionStatus(
        makeStatus(u8"user-a", SubscriptionType::WatermarkTrial, 3, 0), onUpgrade);
    QApplication::processEvents();
    CHECK(activeTitle() == QStringLiteral("Watermark Trial Active"));
    h.controller->dismiss(false);
    QApplication::processEvents();

    h.controller->syncSubscriptionStatus(
        makeStatus(u8"user-a", SubscriptionType::WatermarkTrial, 2, 0), onUpgrade);
    QApplication::processEvents();
    CHECK(ToastControllerTestAccess::activeToast(*h.controller) == nullptr);

    // 4. DailyFree (> 120s) shows "Daily Free Mode" and wires onUpgrade action.
    h.controller->syncSubscriptionStatus(
        makeStatus(u8"user-a", SubscriptionType::DailyFree, 0, 600), onUpgrade);
    QApplication::processEvents();
    CHECK(activeTitle() == QStringLiteral("Daily Free Mode"));
    if (auto* toast = ToastControllerTestAccess::activeToast(*h.controller); toast != nullptr) {
        auto* actionBtn = findButtonByObjectName(*toast, QStringLiteral("toastActionButton"));
        CHECK(actionBtn != nullptr && actionBtn->text() == QStringLiteral("Upgrade Now"));
        if (actionBtn != nullptr) {
            actionBtn->click();
        }
    }
    CHECK(waitUntil([&]() { return ToastControllerTestAccess::activeToast(*h.controller) == nullptr; }, 1000));
    CHECK(upgradeClicks == 1);

    // 5. DailyFree (<= 120s) shows "2 Minutes Left Today" once and deduplicates.
    h.controller->syncSubscriptionStatus(
        makeStatus(u8"user-a", SubscriptionType::DailyFree, 0, 120), onUpgrade);
    QApplication::processEvents();
    CHECK(activeTitle() == QStringLiteral("2 Minutes Left Today"));
    h.controller->dismiss(false);
    QApplication::processEvents();

    h.controller->syncSubscriptionStatus(
        makeStatus(u8"user-a", SubscriptionType::DailyFree, 0, 60), onUpgrade);
    QApplication::processEvents();
    CHECK(ToastControllerTestAccess::activeToast(*h.controller) == nullptr);

    // 6. DailyFreeExhausted shows urgent toast once.
    h.controller->syncSubscriptionStatus(
        makeStatus(u8"user-a", SubscriptionType::DailyFreeExhausted, 0, 0), onUpgrade);
    QApplication::processEvents();
    CHECK(activeTitle() == QStringLiteral("Daily Free Time Used Up"));

    // 6b. Overnight rollover from DailyFreeExhausted resets Stage 3 dedup bits.
    h.controller->dismiss(false);
    QApplication::processEvents();
    h.controller->syncSubscriptionStatus(
        makeStatus(u8"user-a", SubscriptionType::DailyFree, 0, 600), onUpgrade);
    QApplication::processEvents();
    CHECK(activeTitle() == QStringLiteral("Daily Free Mode"));

    // 6c. Same-day partial usage (5 min left -> 300s) stays deduplicated,
    //     while overnight quota jump back to 600s resets Stage 3 dedup bits.
    h.controller->dismiss(false);
    QApplication::processEvents();
    h.controller->syncSubscriptionStatus(
        makeStatus(u8"user-a", SubscriptionType::DailyFree, 0, 300), onUpgrade);
    QApplication::processEvents();
    CHECK(ToastControllerTestAccess::activeToast(*h.controller) == nullptr);

    h.controller->syncSubscriptionStatus(
        makeStatus(u8"user-a", SubscriptionType::DailyFree, 0, 600), onUpgrade);
    QApplication::processEvents();
    CHECK(activeTitle() == QStringLiteral("Daily Free Mode"));

    // 6d. <= 2 min warning fires once, 1-min tick stays deduplicated,
    //     and overnight jump back to 600s resets Stage 3 dedup bits.
    h.controller->dismiss(false);
    QApplication::processEvents();
    h.controller->syncSubscriptionStatus(
        makeStatus(u8"user-a", SubscriptionType::DailyFree, 0, 120), onUpgrade);
    QApplication::processEvents();
    CHECK(activeTitle() == QStringLiteral("2 Minutes Left Today"));

    h.controller->dismiss(false);
    QApplication::processEvents();
    h.controller->syncSubscriptionStatus(
        makeStatus(u8"user-a", SubscriptionType::DailyFree, 0, 60), onUpgrade);
    QApplication::processEvents();
    CHECK(ToastControllerTestAccess::activeToast(*h.controller) == nullptr);

    h.controller->syncSubscriptionStatus(
        makeStatus(u8"user-a", SubscriptionType::DailyFree, 0, 600), onUpgrade);
    QApplication::processEvents();
    CHECK(activeTitle() == QStringLiteral("Daily Free Mode"));

    h.controller->dismiss(false);
    QApplication::processEvents();
    h.controller->syncSubscriptionStatus(
        makeStatus(u8"user-a", SubscriptionType::DailyFreeExhausted, 0, 0), onUpgrade);
    QApplication::processEvents();
    CHECK(activeTitle() == QStringLiteral("Daily Free Time Used Up"));

    // 7. Upgrading to paid VIP dismisses active toast and resets dedup mask.
    h.controller->syncSubscriptionStatus(
        makeStatus(u8"user-a", SubscriptionType::Monthly, 30, 0), onUpgrade);
    CHECK(waitUntil([&]() { return ToastControllerTestAccess::activeToast(*h.controller) == nullptr; }, 1000));

    // After VIP reset, entering DailyFree again shows "Daily Free Mode".
    h.controller->syncSubscriptionStatus(
        makeStatus(u8"user-a", SubscriptionType::DailyFree, 0, 600), onUpgrade);
    QApplication::processEvents();
    CHECK(activeTitle() == QStringLiteral("Daily Free Mode"));

    // 8. Switching UID dismisses current toast and resets dedup mask for the new user.
    h.controller->syncSubscriptionStatus(
        makeStatus(u8"user-b", SubscriptionType::FreeTrial, 1, 0), onUpgrade);
    QApplication::processEvents();
    CHECK(activeTitle() == QStringLiteral("Free Trial Ending Soon"));

    // Logging out (empty UID) dismisses active toast.
    h.controller->syncSubscriptionStatus(
        makeStatus(u8"", SubscriptionType::None, 0, 0), onUpgrade);
    QApplication::processEvents();
    CHECK(ToastControllerTestAccess::activeToast(*h.controller) == nullptr);
}

} // namespace

int main(int argc, char* argv[]) {
    qInstallMessageHandler([](QtMsgType, const QMessageLogContext&, const QString& msg) {
        std::cerr << "[Qt] " << msg.toStdString() << std::endl;
    });
    qputenv("QT_QPA_PLATFORM", "minimal");
    QApplication app(argc, argv);

    LogImpl::instance().setLogFileName(u8"toast_ui_tests.log");
    LogImpl::instance().init();
    initCiciBase();

    testMultiMonitorPositionAndClamping();
    testMultiRectOcclusionGeometry();
    testEvaluateToastDecisionTree();
    testFloatingToastWidgetContentAndAttributes();
    testFloatingToastWidgetActionAndCloseButtons();
    testFloatingToastWidgetAutoHideAndHoverPause();
    testFloatingToastWidgetPersistentAndIdempotentDismiss();
    testControllerObsCornerShowActionAndReplacement();
    testControllerDesktopFallbackWhenObsOccluded();
    testControllerPendingDeferOverwriteAndFlushOnFullscreenExit();
    testControllerDynamicModeSwitchingAndFullscreenGuard();
    testControllerDismissClearsActiveAndPending();
    testControllerSyncSubscriptionStatus();

    if (gFailures != 0) {
        std::cerr << "toast_ui_tests FAILED (" << gFailures << " failures)" << std::endl;
        return EXIT_FAILURE;
    }
    std::cout << "toast_ui_tests PASSED" << std::endl;
    return EXIT_SUCCESS;
}
