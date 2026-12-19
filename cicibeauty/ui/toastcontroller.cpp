// SPDX-FileCopyrightText: BANANAPIE LIMITED
// SPDX-License-Identifier: GPL-2.0-or-later
// See LICENSES/GPL-2.0-or-later.txt for the full license text.

#include "toastcontroller.h"

#include <algorithm>

#include <QEvent>
#include <QGuiApplication>
#include <QScreen>
#include <QTimer>
#include <QWidget>

namespace {

constexpr int kDesktopGuardIntervalMs = 500;

} // namespace

ToastController::Decision ToastController::evaluateDecision(const Environment& env) {
    if (env.hostScreenHasFullscreenWindow) {
        return Decision::DeferPending;
    }

    const bool obsCornerAvailable = env.obsWindowVisible && !env.obsWindowMinimized && !env.obsToastAreaOccluded;
    return obsCornerAvailable ? Decision::ShowObsCorner : Decision::ShowDesktopFallback;
}

ToastController::ToastController(Dependencies deps, QObject* parent)
    : QObject(parent)
    , deps_(std::move(deps)) {
    desktopGuardTimer_ = new QTimer(this);
    desktopGuardTimer_->setInterval(kDesktopGuardIntervalMs);
    connect(desktopGuardTimer_, &QTimer::timeout, this, [this]() {
        reevaluateState();
    });
    if (qGuiApp != nullptr) {
        connect(qGuiApp, &QGuiApplication::screenRemoved, this, [this](QScreen*) {
            reevaluateState();
        });
    }
}

ToastController::~ToastController() {
    detach();
}

bool ToastController::attach() {
    if (attachedObsWindow_ != nullptr) {
        return true;
    }

    QWidget* obsWin = obsMainWindow();
    if (obsWin == nullptr) {
        return false;
    }

    attachedObsWindow_ = obsWin;
    attachedObsWindow_->installEventFilter(this);
    return true;
}

void ToastController::detach() {
    desktopGuardTimer_->stop();
    clearPending(ToastDismissReason::Programmatic, false);
    destroyActiveToast(ToastDismissReason::Programmatic, false, false);

    if (attachedObsWindow_ != nullptr) {
        attachedObsWindow_->removeEventFilter(this);
        attachedObsWindow_.clear();
    }
}

void ToastController::show(const ToastRequest& request) {
    const QSize toastSize = measureToastSize(request);
    const Environment env = captureEnvironment(toastSize);
    const Decision decision = evaluateDecision(env);

    switch (decision) {
    case Decision::ShowObsCorner:
        clearPending(ToastDismissReason::Replaced, true);
        presentRequest(request, ToastAnchorMode::ObsCorner, true);
        break;
    case Decision::ShowDesktopFallback:
        clearPending(ToastDismissReason::Replaced, true);
        presentRequest(request, ToastAnchorMode::DesktopFallback, true);
        break;
    case Decision::DeferPending:
        clearPending(ToastDismissReason::Replaced, true);
        destroyActiveToast(ToastDismissReason::Replaced, false, true);
        pendingRequest_ = request;
        pendingToastSize_ = toastSize;
        pendingAlreadyShown_ = false;
        pendingLastMode_.reset();
        updateDesktopGuardTimer();
        break;
    }
}

void ToastController::dismiss(bool animated) {
    clearPending(ToastDismissReason::Programmatic, true);
    destroyActiveToast(ToastDismissReason::Programmatic, animated, true);
    updateDesktopGuardTimer();
}

void ToastController::syncSubscriptionStatus(const SubscriptionStatus& status,
                                             std::function<void()> onUpgrade) {
    if (status.uid != lastSubscriptionUid_) {
        lastSubscriptionUid_ = status.uid;
        shownSubscriptionToastMask_ = 0;
        lastDailyRemainingSeconds_ = 0;
        dismiss(false);
    }
    if (status.uid.empty()) {
        return;
    }

    if (isPaidVip(status.type)) {
        shownSubscriptionToastMask_ = 0;
        lastDailyRemainingSeconds_ = 0;
        dismiss(true);
        return;
    }

    enum ToastBit : uint8_t {
        BitStage1Ending = 1 << 0,
        BitStage2 = 1 << 1,
        BitStage3Start = 1 << 2,
        BitStage3TwoMin = 1 << 3,
        BitStage3Exhausted = 1 << 4,
    };

    uint8_t bit = 0;
    ToastRequest req;
    req.actionText = tr("Upgrade Now");
    req.autoHideMs = 8000;

    if (status.type == SubscriptionType::FreeTrial && status.daysBeforeExpire == 1) {
        bit = BitStage1Ending;
        req.tone = ToastTone::Info;
        req.title = tr("Free Trial Ending Soon");
        req.message = tr("Tomorrow your trial will include a Cici Beauty watermark. Upgrade to keep watermark-free effects.");
    } else if (status.type == SubscriptionType::WatermarkTrial) {
        bit = BitStage2;
        req.tone = ToastTone::Warning;
        req.title = tr("Watermark Trial Active");
        req.message = status.daysBeforeExpire <= 1
            ? tr("1 day left in your watermark trial. Upgrade to remove the watermark.")
            : tr("%1 days left in your watermark trial. Upgrade to remove the watermark.")
                  .arg(status.daysBeforeExpire);
    } else if (status.type == SubscriptionType::DailyFree) {
        constexpr uint8_t kStage3Bits =
            BitStage3Start | BitStage3TwoMin | BitStage3Exhausted;
        // Within the same day, dailyRemainingSeconds only decreases. A jump back up
        // (or returning from DailyFreeExhausted) means the daily quota rolled over to
        // a new day in the same OBS session, so clear all Stage 3 dedup bits.
        const bool rolledOverFromExhausted =
            (shownSubscriptionToastMask_ & BitStage3Exhausted) != 0;
        const bool quotaIncreased =
            lastDailyRemainingSeconds_ > 0 &&
            status.dailyRemainingSeconds > lastDailyRemainingSeconds_;
        if (rolledOverFromExhausted || quotaIncreased) {
            shownSubscriptionToastMask_ &= static_cast<uint8_t>(~kStage3Bits);
        }
        lastDailyRemainingSeconds_ = status.dailyRemainingSeconds;
        if (status.dailyRemainingSeconds > 0 && status.dailyRemainingSeconds <= 120) {
            bit = BitStage3TwoMin;
            req.tone = ToastTone::Warning;
            req.autoHideMs = 10000;
            req.title = tr("2 Minutes Left Today");
            req.message = tr("Your daily free beauty time will end soon. Upgrade to Cici VIP for uninterrupted effects.");
        } else {
            bit = BitStage3Start;
            const uint32_t remMin = status.dailyRemainingSeconds > 0
                ? (status.dailyRemainingSeconds + 59) / 60
                : 10;
            req.tone = ToastTone::Info;
            req.title = tr("Daily Free Mode");
            req.message = tr("You have %1 min of watermarked beauty effects today. Upgrade anytime for unlimited use.")
                              .arg(remMin);
        }
    } else if (status.type == SubscriptionType::DailyFreeExhausted) {
        lastDailyRemainingSeconds_ = 0;
        bit = BitStage3Exhausted;
        req.tone = ToastTone::Urgent;
        req.autoHideMs = 10000;
        req.title = tr("Daily Free Time Used Up");
        req.message = tr("Beauty effects are paused for today. Upgrade to Cici VIP to resume immediately.");
    }

    if (bit == 0 || (shownSubscriptionToastMask_ & bit) != 0) {
        return;
    }

    if (onUpgrade) {
        req.onAction = [onUpgrade = std::move(onUpgrade)](ToastAnchorMode) {
            onUpgrade();
        };
    }
    show(req);
    shownSubscriptionToastMask_ |= bit;
}

bool ToastController::eventFilter(QObject* watched, QEvent* event) {
    if (event == nullptr) {
        return QObject::eventFilter(watched, event);
    }

    if (watched == attachedObsWindow_.data()) {
        switch (event->type()) {
        case QEvent::Move:
        case QEvent::Resize:
            if (activeToast_ != nullptr && activeMode_ == ToastAnchorMode::ObsCorner) {
                repositionActiveToast();
            }
            break;
        case QEvent::WindowStateChange:
        case QEvent::Hide:
        case QEvent::Show:
        case QEvent::WindowActivate:
        case QEvent::WindowDeactivate:
            reevaluateState();
            break;
        default:
            break;
        }
    } else if (watched == activeToast_.data() && event->type() == QEvent::Move) {
        // Intercept OS-forced moves (e.g., macOS Fullscreen Space centering or cross-Space child clamping)
        // immediately without any delay timer; repositioningToast_ prevents re-entrancy from our own move().
        if (!repositioningToast_) {
            repositionActiveToast();
        }
    }

    return QObject::eventFilter(watched, event);
}

QWidget* ToastController::obsMainWindow() const {
    return deps_.obsMainWindow ? deps_.obsMainWindow() : nullptr;
}

bool ToastController::isWindowRectOccluded(QWidget* hostWindow, const QRect& globalRect) const {
    if (deps_.isWindowRectOccluded) {
        return deps_.isWindowRectOccluded(hostWindow, globalRect);
    }
    return ToastPlatform::isWindowRectOccluded(hostWindow, globalRect);
}

bool ToastController::hasFullscreenWindowOnHostScreen(QWidget* hostWindow) const {
    if (deps_.hasFullscreenWindowOnHostScreen) {
        return deps_.hasFullscreenWindowOnHostScreen(hostWindow);
    }
    return ToastPlatform::hasFullscreenWindowOnHostScreen(hostWindow);
}

ToastController::Environment ToastController::captureEnvironment(const QSize& toastSize) const {
    Environment env;
    QWidget* obsWin = obsMainWindow();
    env.hostScreenHasFullscreenWindow = hasFullscreenWindowOnHostScreen(obsWin);
    if (env.hostScreenHasFullscreenWindow) {
        return env;
    }

    env.obsWindowVisible = obsWin != nullptr && obsWin->isVisible();
    env.obsWindowMinimized = obsWin != nullptr && obsWin->isMinimized();
    if (env.obsWindowVisible && !env.obsWindowMinimized) {
        const QPoint obsCornerPos = ToastPlatform::computeToastPosition(toastSize, obsWin, ToastAnchorMode::ObsCorner);
        env.obsToastAreaOccluded = isWindowRectOccluded(obsWin, QRect(obsCornerPos, toastSize));
    }

    return env;
}

QSize ToastController::measureToastSize(const ToastRequest& request) const {
    FloatingToastWidget probe(nullptr, Qt::FramelessWindowHint);
    probe.setContent(request.tone, request.title, request.message, request.actionText, request.autoHideMs);
    const QSize size = probe.sizeHint();
    return size.isValid() ? size : probe.size();
}

void ToastController::presentRequest(const ToastRequest& request, ToastAnchorMode mode, bool notifyShown) {
    if (activeToast_ != nullptr) {
        destroyActiveToast(ToastDismissReason::Replaced, false, notifyShown);
    }

    QWidget* obsWin = obsMainWindow();
    QWidget* parentWidget = (mode == ToastAnchorMode::ObsCorner) ? obsWin : nullptr;
    auto* toast = new FloatingToastWidget(parentWidget, ToastPlatform::windowFlagsForMode(mode));
    toast->setContent(request.tone, request.title, request.message, request.actionText, request.autoHideMs);

    // Start hidden at opacity 0 and move before show() to avoid a first-frame flash at (0,0) and pick the right monitor DPI on Windows.
    toast->setWindowOpacity(0.0);
    const QPoint pos = ToastPlatform::computeToastPosition(toast->size(), obsWin, mode);
    toast->move(pos);

    activeToast_ = toast;
    activeRequest_ = request;
    activeMode_ = mode;

    connect(toast, &FloatingToastWidget::actionClicked, this, [this, toast]() {
        if (activeToast_ != toast || !activeRequest_.has_value() || !activeMode_.has_value()) {
            return;
        }
        auto callback = activeRequest_->onAction;
        const ToastAnchorMode modeSnapshot = *activeMode_;
        if (callback) {
            callback(modeSnapshot);
        }
    });

    connect(toast, &FloatingToastWidget::closed, this, [this, toast](ToastDismissReason reason) {
        ToastPlatform::detachWindow(toast, obsMainWindow());
        if (activeToast_ == toast) {
            auto dismissedCallback = activeRequest_.has_value() ? activeRequest_->onDismissed : nullptr;
            const auto modeSnapshot = activeMode_;
            activeToast_.clear();
            activeRequest_.reset();
            activeMode_.reset();
            updateDesktopGuardTimer();
            if (dismissedCallback && modeSnapshot.has_value()) {
                dismissedCallback(*modeSnapshot, reason);
            }
        }
        toast->deleteLater();
    });

    ToastPlatform::showWithoutActivating(toast, obsWin, mode);
    if (toast->pos() != pos) {
        repositioningToast_ = true;
        toast->move(pos);
        repositioningToast_ = false;
    }
    toast->installEventFilter(this);
    toast->startPresentation();
    updateDesktopGuardTimer();

    if (notifyShown && activeRequest_.has_value() && activeRequest_->onShown) {
        auto shownCallback = activeRequest_->onShown;
        shownCallback(mode);
    }
}

void ToastController::destroyActiveToast(ToastDismissReason reason, bool animated, bool notifyDismissed) {
    if (activeToast_ == nullptr) {
        activeRequest_.reset();
        activeMode_.reset();
        return;
    }

    FloatingToastWidget* toast = activeToast_.data();
    toast->removeEventFilter(this);
    auto dismissedCallback = (notifyDismissed && activeRequest_.has_value()) ? activeRequest_->onDismissed : nullptr;
    const auto modeSnapshot = activeMode_;

    activeToast_.clear();
    activeRequest_.reset();
    activeMode_.reset();

    disconnect(toast, nullptr, this, nullptr);
    if (!animated) {
        ToastPlatform::detachWindow(toast, obsMainWindow());
        toast->dismiss(reason, false);
        toast->deleteLater();
        if (dismissedCallback && modeSnapshot.has_value()) {
            dismissedCallback(*modeSnapshot, reason);
        }
        return;
    }

    connect(toast, &FloatingToastWidget::closed, this,
            [this, toast, dismissedCallback, modeSnapshot](ToastDismissReason r) {
                ToastPlatform::detachWindow(toast, obsMainWindow());
                if (dismissedCallback && modeSnapshot.has_value()) {
                    dismissedCallback(*modeSnapshot, r);
                }
            });
    connect(toast, &FloatingToastWidget::closed, toast, &QObject::deleteLater);
    toast->dismiss(reason, true);
}

void ToastController::clearPending(ToastDismissReason reason, bool notifyDismissed) {
    auto dismissedCallback = (notifyDismissed && pendingAlreadyShown_ && pendingRequest_.has_value())
                                 ? pendingRequest_->onDismissed
                                 : nullptr;
    const auto modeSnapshot = pendingLastMode_;

    pendingRequest_.reset();
    pendingToastSize_ = QSize();
    pendingAlreadyShown_ = false;
    pendingLastMode_.reset();

    if (dismissedCallback && modeSnapshot.has_value()) {
        dismissedCallback(*modeSnapshot, reason);
    }
}

void ToastController::repositionActiveToast() {
    if (activeToast_ == nullptr || !activeMode_.has_value() || repositioningToast_) {
        return;
    }
    const QPoint pos = ToastPlatform::computeToastPosition(activeToast_->size(), obsMainWindow(), *activeMode_);
    if (activeToast_->pos() != pos) {
        repositioningToast_ = true;
        activeToast_->move(pos);
        repositioningToast_ = false;
    }
}

void ToastController::reevaluateState() {
    if (activeToast_ != nullptr && activeRequest_.has_value() && activeMode_.has_value()) {
        const ToastRequest currentRequest = *activeRequest_;
        const ToastAnchorMode currentMode = *activeMode_;
        const Environment env = captureEnvironment(activeToast_->size());
        const Decision decision = evaluateDecision(env);

        if (decision == Decision::ShowObsCorner || decision == Decision::ShowDesktopFallback) {
            const ToastAnchorMode targetMode =
                (decision == Decision::ShowObsCorner) ? ToastAnchorMode::ObsCorner : ToastAnchorMode::DesktopFallback;
            if (currentMode == targetMode) {
                repositionActiveToast();
            } else {
                ToastRequest updated = currentRequest;
                if (updated.autoHideMs > 0) {
                    updated.autoHideMs = (std::max)(1, activeToast_->remainingAutoHideMs());
                }
                destroyActiveToast(ToastDismissReason::Replaced, false, false);
                presentRequest(updated, targetMode, false);
            }
        } else {
            const QSize currentSize = activeToast_->size();
            ToastRequest deferred = currentRequest;
            if (deferred.autoHideMs > 0) {
                deferred.autoHideMs = (std::max)(1, activeToast_->remainingAutoHideMs());
            }
            destroyActiveToast(ToastDismissReason::Programmatic, false, false);
            pendingRequest_ = std::move(deferred);
            pendingToastSize_ = currentSize;
            pendingAlreadyShown_ = true;
            pendingLastMode_ = currentMode;
            updateDesktopGuardTimer();
        }
    }
    else {
        tryFlushPending();
    }
}

void ToastController::tryFlushPending() {
    if (!pendingRequest_.has_value() || activeToast_ != nullptr) {
        return;
    }

    const QSize toastSize = pendingToastSize_.isValid() ? pendingToastSize_ : measureToastSize(*pendingRequest_);
    const Environment env = captureEnvironment(toastSize);
    const Decision decision = evaluateDecision(env);

    if (decision == Decision::DeferPending) {
        return;
    }

    const ToastRequest candidate = std::move(*pendingRequest_);
    const bool notifyShown = !pendingAlreadyShown_;
    pendingRequest_.reset();
    pendingToastSize_ = QSize();
    pendingAlreadyShown_ = false;
    pendingLastMode_.reset();

    const ToastAnchorMode mode =
        (decision == Decision::ShowObsCorner) ? ToastAnchorMode::ObsCorner : ToastAnchorMode::DesktopFallback;
    presentRequest(candidate, mode, notifyShown);
}

void ToastController::updateDesktopGuardTimer() {
    // Poll external Z-order / fullscreen state whenever a toast is active or pending, and stop
    // completely when idle (zero background polling when no notification is alive).
    const bool needGuard = activeToast_ != nullptr || pendingRequest_.has_value();
    if (needGuard) {
        if (!desktopGuardTimer_->isActive()) {
            desktopGuardTimer_->start();
        }
    } else if (desktopGuardTimer_->isActive()) {
        desktopGuardTimer_->stop();
    }
}
