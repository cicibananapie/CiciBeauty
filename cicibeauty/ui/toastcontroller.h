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

struct ToastEnvironment {
    bool settingsWindowVisible = false;
    bool obsWindowVisible = false;
    bool obsWindowMinimized = false;
    bool obsToastAreaOccluded = false;
    bool streamingActive = false;
    bool recordingActive = false;
    bool foregroundFullscreen = false;
};

enum class ToastDecision {
    Suppress,
    ShowObsCorner,
    ShowDesktopFallback,
    DeferPending,
};

bool isSettingsDockEffectivelyVisible(bool dockVisible, bool dockMinimized, bool dockFloating, bool obsVisible,
                                      bool obsMinimized);
ToastDecision evaluateToastDecision(const ToastEnvironment& env, bool allowDesktopFallback, bool deferWhenSuppressed);

class ToastController final : public QObject {
    Q_OBJECT

public:
    struct Dependencies {
        std::function<QWidget*()> obsMainWindow;
        std::function<bool()> isSettingsWindowVisible;
        std::function<bool()> isStreamingActive;
        std::function<bool()> isRecordingActive;
        std::function<bool(QWidget*, const QRect&)> isWindowRectOccluded;
        std::function<bool(QWidget*)> isForegroundAppFullscreen;
        bool registerObsFrontendCallback = true;
    };

    explicit ToastController(QObject* parent = nullptr);
    explicit ToastController(Dependencies deps, QObject* parent = nullptr);
    ~ToastController() override;

    bool attach();
    void detach();

    void setSettingsDock(QDockWidget* dock);
    void show(const ToastRequest& request);
    void dismiss(bool animated = false);

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    friend struct ToastControllerTestAccess;

    QWidget* obsMainWindow() const;
    bool isSettingsWindowVisible() const;
    bool isStreamingActive() const;
    bool isRecordingActive() const;
    bool isWindowRectOccluded(QWidget* hostWindow, const QRect& globalRect) const;
    bool isForegroundAppFullscreen(QWidget* hostWindow) const;

    ToastEnvironment captureEnvironment(const QSize& toastSize) const;
    QSize measureToastSize(const ToastRequest& request) const;
    void presentRequest(const ToastRequest& request, ToastAnchorMode mode, int autoHideMsOverride, bool notifyShown);
    void destroyActiveToast(ToastDismissReason reason, bool animated, bool notifyDismissed);
    void repositionActiveToast();
    void reevaluateState();
    void tryFlushPending();
    void updateDesktopGuardTimer();
    void onSettingsDockVisibilityChanged(bool visible);
    void onObsFrontendStreamingOrRecordingChanged();

private:
    Dependencies deps_;
    bool attached_ = false;
    bool frontendCallbackRegistered_ = false;
    QPointer<QWidget> attachedObsWindow_;
    QPointer<QDockWidget> settingsDock_;
    bool settingsDockVisible_ = false;
    QPointer<FloatingToastWidget> activeToast_;
    std::optional<ToastRequest> activeRequest_;
    std::optional<ToastAnchorMode> activeMode_;
    std::optional<ToastRequest> pendingRequest_;
    QTimer* desktopGuardTimer_ = nullptr;
};
