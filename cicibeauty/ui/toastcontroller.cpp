// SPDX-FileCopyrightText: BANANAPIE LIMITED
// SPDX-License-Identifier: GPL-2.0-or-later
// See LICENSES/GPL-2.0-or-later.txt for the full license text.

#include "toastcontroller.h"

#include <algorithm>

#include <QDockWidget>
#include <QEvent>
#include <QTimer>
#include <QWidget>

namespace {

constexpr int kDesktopGuardIntervalMs = 500;

} // namespace

ToastController::Decision ToastController::evaluateDecision(const Environment& env, bool allowDesktopFallback,
                                                            bool deferWhenSuppressed) {
    if (env.settingsWindowVisible) {
        return Decision::Suppress;
    }

    const bool obsCornerAvailable = env.obsWindowVisible && !env.obsWindowMinimized && !env.obsToastAreaOccluded;
    if (obsCornerAvailable) {
        return Decision::ShowObsCorner;
    }

    if (env.streamingActive || env.recordingActive || env.foregroundFullscreen) {
        return deferWhenSuppressed ? Decision::DeferPending : Decision::Suppress;
    }

    return allowDesktopFallback ? Decision::ShowDesktopFallback : Decision::Suppress;
}

ToastController::ToastController(Dependencies deps, QObject* parent)
    : QObject(parent)
    , deps_(std::move(deps)) {
    desktopGuardTimer_ = new QTimer(this);
    desktopGuardTimer_->setInterval(kDesktopGuardIntervalMs);
    connect(desktopGuardTimer_, &QTimer::timeout, this, [this]() {
        reevaluateState();
    });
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
    pendingRequest_.reset();
    destroyActiveToast(ToastDismissReason::Programmatic, false, false);

    if (attachedObsWindow_ != nullptr) {
        attachedObsWindow_->removeEventFilter(this);
        attachedObsWindow_.clear();
    }

    if (settingsDock_ != nullptr) {
        settingsDock_->removeEventFilter(this);
        disconnect(settingsDock_, nullptr, this, nullptr);
        settingsDock_.clear();
    }
    settingsDockVisible_ = false;
}

void ToastController::setSettingsDock(QDockWidget* dock) {
    if (settingsDock_ == dock) {
        return;
    }

    if (settingsDock_ != nullptr) {
        settingsDock_->removeEventFilter(this);
        disconnect(settingsDock_, nullptr, this, nullptr);
    }

    settingsDock_ = dock;
    settingsDockVisible_ = dock != nullptr && dock->isVisible();

    if (settingsDock_ != nullptr) {
        settingsDock_->installEventFilter(this);
        connect(settingsDock_, &QDockWidget::visibilityChanged, this, [this](bool visible) {
            onSettingsDockVisibilityChanged(visible);
        });
        connect(settingsDock_, &QDockWidget::topLevelChanged, this, [this](bool) {
            onSettingsDockVisibilityChanged(settingsDock_ != nullptr && settingsDock_->isVisible());
        });
    }
}

void ToastController::show(const ToastRequest& request) {
    const QSize toastSize = measureToastSize(request);
    const Environment env = captureEnvironment(toastSize);
    const Decision decision = evaluateDecision(env, request.allowDesktopFallback, request.deferWhenSuppressed);

    switch (decision) {
    case Decision::ShowObsCorner:
        pendingRequest_.reset();
        presentRequest(request, ToastAnchorMode::ObsCorner, true);
        break;
    case Decision::ShowDesktopFallback:
        pendingRequest_.reset();
        presentRequest(request, ToastAnchorMode::DesktopFallback, true);
        break;
    case Decision::DeferPending:
        destroyActiveToast(ToastDismissReason::Replaced, false, true);
        pendingRequest_ = request;
        updateDesktopGuardTimer();
        break;
    case Decision::Suppress:
        if (env.settingsWindowVisible) {
            dismiss(false);
        }
        break;
    }
}

void ToastController::dismiss(bool animated) {
    pendingRequest_.reset();
    destroyActiveToast(ToastDismissReason::Programmatic, animated, true);
    updateDesktopGuardTimer();
}

void ToastController::onStreamingOrRecordingStateChanged() {
    reevaluateState();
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
            reevaluateState();
            break;
        case QEvent::WindowDeactivate:
            // Delay 50ms so the newly activated app finishes rising above OBS in the OS Z-order before we probe occlusion.
            QTimer::singleShot(50, this, [this]() {
                reevaluateState();
            });
            break;
        default:
            break;
        }
    } else if (watched == settingsDock_.data()) {
        if (event->type() == QEvent::Show || event->type() == QEvent::Hide ||
            event->type() == QEvent::WindowStateChange) {
            onSettingsDockVisibilityChanged(settingsDock_ != nullptr && settingsDock_->isVisible());
        }
    }

    return QObject::eventFilter(watched, event);
}

QWidget* ToastController::obsMainWindow() const {
    return deps_.obsMainWindow ? deps_.obsMainWindow() : nullptr;
}

bool ToastController::isSettingsWindowVisible() const {
    if (deps_.isSettingsWindowVisible) {
        return deps_.isSettingsWindowVisible();
    }
    if (settingsDock_ == nullptr || !settingsDockVisible_ || !settingsDock_->isVisible() ||
        settingsDock_->isMinimized()) {
        return false;
    }
    QWidget* dockHostWindow = settingsDock_->window();
    if (dockHostWindow == nullptr || !dockHostWindow->isVisible() || dockHostWindow->isMinimized()) {
        return false;
    }
    const QRect dockGlobalRect(settingsDock_->mapToGlobal(QPoint(0, 0)), settingsDock_->size());
    return !isWindowRectOccluded(dockHostWindow, dockGlobalRect);
}

bool ToastController::isStreamingActive() const {
    return deps_.isStreamingActive ? deps_.isStreamingActive() : false;
}

bool ToastController::isRecordingActive() const {
    return deps_.isRecordingActive ? deps_.isRecordingActive() : false;
}

bool ToastController::isWindowRectOccluded(QWidget* hostWindow, const QRect& globalRect) const {
    if (deps_.isWindowRectOccluded) {
        return deps_.isWindowRectOccluded(hostWindow, globalRect);
    }
    return ToastPlatform::isWindowRectOccluded(hostWindow, globalRect);
}

bool ToastController::isForegroundAppFullscreen(QWidget* hostWindow) const {
    if (deps_.isForegroundAppFullscreen) {
        return deps_.isForegroundAppFullscreen(hostWindow);
    }
    return ToastPlatform::isForegroundAppFullscreen(hostWindow);
}

ToastController::Environment ToastController::captureEnvironment(const QSize& toastSize) const {
    Environment env;
    env.settingsWindowVisible = isSettingsWindowVisible();
    if (env.settingsWindowVisible) {
        return env;
    }
    QWidget* obsWin = obsMainWindow();
    env.obsWindowVisible = obsWin != nullptr && obsWin->isVisible();
    env.obsWindowMinimized = obsWin != nullptr && obsWin->isMinimized();
    env.streamingActive = isStreamingActive();
    env.recordingActive = isRecordingActive();

    if (env.obsWindowVisible && !env.obsWindowMinimized) {
        const QPoint obsCornerPos = ToastPlatform::computeToastPosition(toastSize, obsWin, ToastAnchorMode::ObsCorner);
        env.obsToastAreaOccluded = isWindowRectOccluded(obsWin, QRect(obsCornerPos, toastSize));
    }

    if (!env.obsWindowVisible || env.obsWindowMinimized || env.obsToastAreaOccluded) {
        env.foregroundFullscreen = isForegroundAppFullscreen(obsWin);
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
    // macOS Fullscreen Spaces can ignore pre-show move() and force-center new windows; restore pos if overridden.
    if (toast->pos() != pos) {
        toast->move(pos);
    }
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

void ToastController::repositionActiveToast() {
    if (activeToast_ == nullptr || !activeMode_.has_value()) {
        return;
    }
    const QPoint pos = ToastPlatform::computeToastPosition(activeToast_->size(), obsMainWindow(), *activeMode_);
    activeToast_->move(pos);
}

void ToastController::reevaluateState() {
    if (activeToast_ != nullptr && activeRequest_.has_value() && activeMode_.has_value()) {
        const ToastRequest currentRequest = *activeRequest_;
        const ToastAnchorMode currentMode = *activeMode_;
        const Environment env = captureEnvironment(activeToast_->size());
        const Decision decision =
            evaluateDecision(env, currentRequest.allowDesktopFallback, currentRequest.deferWhenSuppressed);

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
        } else if (decision == Decision::DeferPending) {
            ToastRequest deferred = currentRequest;
            if (deferred.autoHideMs > 0) {
                deferred.autoHideMs = (std::max)(1, activeToast_->remainingAutoHideMs());
            }
            destroyActiveToast(ToastDismissReason::Programmatic, false, false);
            pendingRequest_ = std::move(deferred);
            updateDesktopGuardTimer();
        } else {
            destroyActiveToast(ToastDismissReason::Programmatic, false, true);
            updateDesktopGuardTimer();
        }
        return;
    }

    tryFlushPending();
}

void ToastController::tryFlushPending() {
    if (!pendingRequest_.has_value() || activeToast_ != nullptr) {
        return;
    }

    const ToastRequest candidate = *pendingRequest_;
    show(candidate);
}

void ToastController::updateDesktopGuardTimer() {
    const bool needGuard = activeToast_ != nullptr && activeMode_ == ToastAnchorMode::DesktopFallback;
    if (needGuard) {
        if (!desktopGuardTimer_->isActive()) {
            desktopGuardTimer_->start();
        }
    } else if (desktopGuardTimer_->isActive()) {
        desktopGuardTimer_->stop();
    }
}

void ToastController::onSettingsDockVisibilityChanged(bool visible) {
    settingsDockVisible_ = visible;
    if (!visible) {
        return;
    }
    if (isSettingsWindowVisible()) {
        dismiss(false);
        return;
    }
    // Qt emits Show/visibilityChanged synchronously inside dock->show() before macOS maps a floating NSWindow to WindowServer;
    // re-check after 50ms once native isVisible/occlusionState settles.
    QTimer::singleShot(50, this, [this]() {
        if (isSettingsWindowVisible()) {
            dismiss(false);
        }
    });
}
