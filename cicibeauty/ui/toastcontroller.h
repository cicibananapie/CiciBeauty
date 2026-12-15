// SPDX-FileCopyrightText: BANANAPIE LIMITED
// SPDX-License-Identifier: GPL-2.0-or-later
// See LICENSES/GPL-2.0-or-later.txt for the full license text.

#pragma once

#include <functional>
#include <optional>

#include <QObject>
#include <QPointer>
#include <QRect>
#include <QString>

#include "floatingtoastwidget.h"
#include "toastplatform.h"

class QDockWidget;
class QTimer;
class QWidget;

struct ToastRequest {
    ToastTone tone = ToastTone::Info;
    QString title;
    QString message;
    QString actionText;
    int autoHideMs = 7000;
    bool allowDesktopFallback = false;
    bool deferWhenSuppressed = true;

    std::function<void(ToastAnchorMode)> onShown;
    std::function<void(ToastAnchorMode)> onAction;
    std::function<void(ToastAnchorMode, ToastDismissReason)> onDismissed;
};

class ToastController final : public QObject {
    Q_OBJECT

public:
    struct Dependencies {
        // Required host callbacks injected by the OBS plugin (or stubbed in automated tests).
        std::function<QWidget*()> obsMainWindow;
        std::function<bool()> isStreamingActive;
        std::function<bool()> isRecordingActive;

        // Optional overrides for automated tests; leave empty in production to query settingsDock_ and ToastPlatform.
        std::function<bool()> isSettingsWindowVisible;
        std::function<bool(QWidget*, const QRect&)> isWindowRectOccluded;
        std::function<bool(QWidget*)> isForegroundAppFullscreen;
    };

    explicit ToastController(Dependencies deps, QObject* parent = nullptr);
    ~ToastController() override;

    bool attach();
    void detach();

    void setSettingsDock(QDockWidget* dock);
    void show(const ToastRequest& request);
    void dismiss(bool animated = false);
    void onStreamingOrRecordingStateChanged();

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    // White-box test seam for automated unit tests.
    friend struct ToastControllerTestAccess;

    struct Environment {
        bool settingsWindowVisible = false;
        bool obsWindowVisible = false;
        bool obsWindowMinimized = false;
        bool obsToastAreaOccluded = false;
        bool streamingActive = false;
        bool recordingActive = false;
        bool foregroundFullscreen = false;
    };

    enum class Decision {
        Suppress,
        ShowObsCorner,
        ShowDesktopFallback,
        DeferPending,
    };

    static Decision evaluateDecision(const Environment& env, bool allowDesktopFallback, bool deferWhenSuppressed);

    QWidget* obsMainWindow() const;
    bool isSettingsWindowVisible() const;
    bool isStreamingActive() const;
    bool isRecordingActive() const;
    bool isWindowRectOccluded(QWidget* hostWindow, const QRect& globalRect) const;
    bool isForegroundAppFullscreen(QWidget* hostWindow) const;

    Environment captureEnvironment(const QSize& toastSize) const;
    QSize measureToastSize(const ToastRequest& request) const;
    void presentRequest(const ToastRequest& request, ToastAnchorMode mode, bool notifyShown);
    void destroyActiveToast(ToastDismissReason reason, bool animated, bool notifyDismissed);
    void repositionActiveToast();
    void reevaluateState();
    void tryFlushPending();
    void updateDesktopGuardTimer();
    void onSettingsDockVisibilityChanged(bool visible);

private:
    Dependencies deps_;
    QPointer<QWidget> attachedObsWindow_;
    QPointer<QDockWidget> settingsDock_;
    bool settingsDockVisible_ = false;
    QPointer<FloatingToastWidget> activeToast_;
    std::optional<ToastRequest> activeRequest_;
    std::optional<ToastAnchorMode> activeMode_;
    std::optional<ToastRequest> pendingRequest_;
    QTimer* desktopGuardTimer_ = nullptr;
};
