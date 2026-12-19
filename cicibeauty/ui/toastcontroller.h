// SPDX-FileCopyrightText: BANANAPIE LIMITED
// SPDX-License-Identifier: GPL-2.0-or-later
// See LICENSES/GPL-2.0-or-later.txt for the full license text.

#pragma once

#include <cstdint>
#include <functional>
#include <optional>
#include <string>

#include <QObject>
#include <QPointer>
#include <QRect>
#include <QSize>
#include <QString>

#include "floatingtoastwidget.h"
#include "protocol/account.h"
#include "toastplatform.h"

class QTimer;
class QWidget;

struct ToastRequest {
    ToastTone tone = ToastTone::Info;
    QString title;
    QString message;
    QString actionText;
    int autoHideMs = 7000;

    std::function<void(ToastAnchorMode)> onShown;
    std::function<void(ToastAnchorMode)> onAction;
    std::function<void(ToastAnchorMode, ToastDismissReason)> onDismissed;
};

class ToastController final : public QObject {
    Q_OBJECT

public:
    struct Dependencies {
        // Required host callback injected by the OBS plugin (or stubbed in automated tests).
        std::function<QWidget*()> obsMainWindow;

        // Optional overrides for automated tests; leave empty in production to query ToastPlatform.
        std::function<bool(QWidget*, const QRect&)> isWindowRectOccluded;
        std::function<bool(QWidget*)> hasFullscreenWindowOnHostScreen;
    };

    explicit ToastController(Dependencies deps, QObject* parent = nullptr);
    ~ToastController() override;

    bool attach();
    void detach();

    void show(const ToastRequest& request);
    void dismiss(bool animated = false);
    void syncSubscriptionStatus(const SubscriptionStatus& status, std::function<void()> onUpgrade);

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    // White-box test seam for automated unit tests.
    friend struct ToastControllerTestAccess;

    struct Environment {
        bool hostScreenHasFullscreenWindow = false;
        bool obsWindowVisible = false;
        bool obsWindowMinimized = false;
        bool obsToastAreaOccluded = false;
    };

    enum class Decision {
        ShowObsCorner,
        ShowDesktopFallback,
        DeferPending,
    };

    static Decision evaluateDecision(const Environment& env);

    QWidget* obsMainWindow() const;
    bool isWindowRectOccluded(QWidget* hostWindow, const QRect& globalRect) const;
    bool hasFullscreenWindowOnHostScreen(QWidget* hostWindow) const;

    Environment captureEnvironment(const QSize& toastSize) const;
    QSize measureToastSize(const ToastRequest& request) const;
    void presentRequest(const ToastRequest& request, ToastAnchorMode mode, bool notifyShown);
    void destroyActiveToast(ToastDismissReason reason, bool animated, bool notifyDismissed);
    void clearPending(ToastDismissReason reason, bool notifyDismissed);
    void repositionActiveToast();
    void reevaluateState();
    void tryFlushPending();
    void updateDesktopGuardTimer();

private:
    Dependencies deps_;
    QPointer<QWidget> attachedObsWindow_;
    QPointer<FloatingToastWidget> activeToast_;
    std::optional<ToastRequest> activeRequest_;
    std::optional<ToastAnchorMode> activeMode_;
    std::optional<ToastRequest> pendingRequest_;
    QSize pendingToastSize_;
    bool pendingAlreadyShown_ = false;
    std::u8string lastSubscriptionUid_;
    uint8_t shownSubscriptionToastMask_ = 0;
    // Last observed Stage 3 (DailyFree) remaining seconds for detecting
    // same-process overnight quota resets (remaining seconds jumping back up).
    uint32_t lastDailyRemainingSeconds_ = 0;
    std::optional<ToastAnchorMode> pendingLastMode_;
    QTimer* desktopGuardTimer_ = nullptr;
    bool repositioningToast_ = false;
};
