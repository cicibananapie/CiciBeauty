// SPDX-FileCopyrightText: BANANAPIE LIMITED
// SPDX-License-Identifier: GPL-2.0-or-later
// See LICENSES/GPL-2.0-or-later.txt for the full license text.

#include "toastplatform.h"

#include <algorithm>
#include <cstdint>
#include <vector>

#include <QGuiApplication>
#include <QScreen>
#include <QWidget>

#if CICI_OS_MACOS
#import <Cocoa/Cocoa.h>
#import <CoreGraphics/CoreGraphics.h>
#include <unistd.h>
#elif CICI_OS_WINDOWS
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <Windows.h>
#include <dwmapi.h>
#include <shellapi.h>
#else
#error "Unsupported platform"
#endif

namespace {

constexpr int kObsHorizontalMargin = 16;
constexpr int kObsBottomMargin = 32;
constexpr int kDesktopCornerMargin = 16;
constexpr int64_t kMinVisibleNumerator = 7;
constexpr int64_t kMinVisibleDenominator = 10;

#if CICI_OS_MACOS
// Skip native Cocoa calls under headless QPA platforms (e.g., QT_QPA_PLATFORM=minimal in automated tests).
bool isNativeCocoaPlatform() {
    return QGuiApplication::platformName() == QLatin1String("cocoa");
}

NSWindow* nativeNSWindow(QWidget* widget) {
    if (widget == nullptr || !isNativeCocoaPlatform()) {
        return nullptr;
    }
    const WId id = widget->winId();
    if (id == 0) {
        return nullptr;
    }
    NSView* view = reinterpret_cast<NSView*>(id);
    return view != nil ? [view window] : nil;
}
#elif CICI_OS_WINDOWS
// Skip native Win32 calls under headless QPA platforms (e.g., QT_QPA_PLATFORM=minimal in automated tests).
bool isNativeWindowsPlatform() {
    return QGuiApplication::platformName() == QLatin1String("windows");
}

HWND nativeHwnd(QWidget* widget) {
    if (widget == nullptr || !isNativeWindowsPlatform()) {
        return nullptr;
    }
    return reinterpret_cast<HWND>(widget->winId());
}

bool readWindowPhysicalRect(HWND hwnd, RECT& outRect) {
    if (SUCCEEDED(DwmGetWindowAttribute(hwnd, DWMWA_EXTENDED_FRAME_BOUNDS, &outRect, sizeof(outRect)))) {
        return true;
    }
    return GetWindowRect(hwnd, &outRect) != FALSE;
}

bool isWindowDwmCloaked(HWND hwnd) {
    DWORD cloaked = 0;
    if (SUCCEEDED(DwmGetWindowAttribute(hwnd, DWMWA_CLOAKED, &cloaked, sizeof(cloaked)))) {
        return cloaked != 0;
    }
    return false;
}

bool isWindowFullyTransparent(HWND hwnd) {
    const LONG_PTR exStyle = GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
    if ((exStyle & WS_EX_LAYERED) == 0) {
        return false;
    }
    BYTE alpha = 255;
    DWORD flags = 0;
    if (GetLayeredWindowAttributes(hwnd, nullptr, &alpha, &flags) != FALSE && (flags & LWA_ALPHA) != 0) {
        return alpha < 13;
    }
    return false;
}
#else
#error "Unsupported platform"
#endif

} // namespace

namespace ToastPlatform {

namespace detail {

QPoint clampToastPositionToScreen(const QSize& toastSize, const QRect& hostFrame, const QRect& screenAvailable,
                                  ToastAnchorMode mode) {
    const int width = (std::max)(1, toastSize.width());
    const int height = (std::max)(1, toastSize.height());

    int x = screenAvailable.left();
    int y = screenAvailable.top();

    if (mode == ToastAnchorMode::ObsCorner && hostFrame.isValid()) {
        x = hostFrame.right() - width - kObsHorizontalMargin + 1;
        y = hostFrame.bottom() - height - kObsBottomMargin + 1;
    } else {
        x = screenAvailable.right() - width - kDesktopCornerMargin + 1;
#if CICI_OS_MACOS
        y = screenAvailable.top() + kDesktopCornerMargin;
#elif CICI_OS_WINDOWS
        y = screenAvailable.bottom() - height - kDesktopCornerMargin + 1;
#else
#error "Unsupported platform"
#endif
    }

    const int maxX = (std::max)(screenAvailable.left(), screenAvailable.right() - width + 1);
    const int maxY = (std::max)(screenAvailable.top(), screenAvailable.bottom() - height + 1);
    x = std::clamp(x, screenAvailable.left(), maxX);
    y = std::clamp(y, screenAvailable.top(), maxY);
    return QPoint(x, y);
}

bool isRectOccludedByUpperRects(const QRect& targetRect, const std::vector<QRect>& upperRects) {
    if (!targetRect.isValid() || targetRect.width() <= 0 || targetRect.height() <= 0) {
        return false;
    }

    std::vector<QRect> clipped;
    clipped.reserve(upperRects.size());
    std::vector<int> xs;
    std::vector<int> ys;
    xs.reserve(upperRects.size() * 2);
    ys.reserve(upperRects.size() * 2);

    for (const QRect& upper : upperRects) {
        if (!upper.isValid()) {
            continue;
        }
        const QRect inter = targetRect.intersected(upper);
        if (!inter.isValid() || inter.width() <= 0 || inter.height() <= 0) {
            continue;
        }
        clipped.push_back(inter);
        xs.push_back(inter.left());
        xs.push_back(inter.left() + inter.width());
        ys.push_back(inter.top());
        ys.push_back(inter.top() + inter.height());
    }

    if (clipped.empty()) {
        return false;
    }

    std::sort(xs.begin(), xs.end());
    xs.erase(std::unique(xs.begin(), xs.end()), xs.end());
    std::sort(ys.begin(), ys.end());
    ys.erase(std::unique(ys.begin(), ys.end()), ys.end());

    int64_t coveredArea = 0;
    for (size_t xi = 0; xi + 1 < xs.size(); ++xi) {
        const int x0 = xs[xi];
        const int x1 = xs[xi + 1];
        if (x1 <= x0) {
            continue;
        }
        for (size_t yi = 0; yi + 1 < ys.size(); ++yi) {
            const int y0 = ys[yi];
            const int y1 = ys[yi + 1];
            if (y1 <= y0) {
                continue;
            }
            bool covered = false;
            for (const QRect& r : clipped) {
                if (r.left() <= x0 && (r.left() + r.width()) >= x1 && r.top() <= y0 && (r.top() + r.height()) >= y1) {
                    covered = true;
                    break;
                }
            }
            if (covered) {
                coveredArea += static_cast<int64_t>(x1 - x0) * static_cast<int64_t>(y1 - y0);
            }
        }
    }

    const int64_t totalArea = static_cast<int64_t>(targetRect.width()) * static_cast<int64_t>(targetRect.height());
    const int64_t visibleArea = (std::max)(int64_t{0}, totalArea - coveredArea);
    return visibleArea * kMinVisibleDenominator < totalArea * kMinVisibleNumerator;
}

} // namespace detail

Qt::WindowFlags windowFlagsForMode(ToastAnchorMode mode) {
#if CICI_OS_MACOS
    if (mode == ToastAnchorMode::DesktopFallback) {
        return Qt::Window | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint;
    }
    return Qt::Window | Qt::FramelessWindowHint;
#elif CICI_OS_WINDOWS
    if (mode == ToastAnchorMode::DesktopFallback) {
        return Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint;
    }
    return Qt::Tool | Qt::FramelessWindowHint;
#else
#error "Unsupported platform"
#endif
}

void showWithoutActivating(QWidget* toastWidget, QWidget* hostWindow, ToastAnchorMode mode) {
    if (toastWidget == nullptr) {
        return;
    }

    toastWidget->setAttribute(Qt::WA_ShowWithoutActivating, true);
    toastWidget->show();

#if CICI_OS_MACOS
    NSWindow* toastWin = nativeNSWindow(toastWidget);
    if (toastWin == nil) {
        return;
    }

    [toastWin setHidesOnDeactivate:NO];
    [toastWin setHasShadow:YES];
    // Mirror Qt's fixed size at the NSWindow level so macOS Fullscreen Spaces cannot resize the toast.
    const NSSize fixedSize = NSMakeSize(toastWidget->width(), toastWidget->height());
    [toastWin setContentMinSize:fixedSize];
    [toastWin setContentMaxSize:fixedSize];

    if (mode == ToastAnchorMode::ObsCorner) {
        NSWindow* hostWin = nativeNSWindow(hostWindow);
        if (hostWin != nil) {
            NSWindow* currentParent = [toastWin parentWindow];
            if (currentParent != nil && currentParent != hostWin) {
                [currentParent removeChildWindow:toastWin];
            }
            [toastWin setLevel:[hostWin level]];
            // Mark as FullScreenAuxiliary so the toast can overlay a fullscreen OBS Space without being tiled/stretched.
            [toastWin setCollectionBehavior:(NSWindowCollectionBehaviorFullScreenAuxiliary |
                                             NSWindowCollectionBehaviorTransient)];
            if ([toastWin parentWindow] != hostWin) {
                [hostWin addChildWindow:toastWin ordered:NSWindowAbove];
            }
            [toastWin orderWindow:NSWindowAbove relativeTo:[hostWin windowNumber]];
            return;
        }
    }

    if (NSWindow* currentParent = [toastWin parentWindow]; currentParent != nil) {
        [currentParent removeChildWindow:toastWin];
    }
    [toastWin setLevel:NSFloatingWindowLevel];
    [toastWin setCollectionBehavior:(NSWindowCollectionBehaviorCanJoinAllSpaces |
                                     NSWindowCollectionBehaviorFullScreenAuxiliary |
                                     NSWindowCollectionBehaviorTransient)];
    [toastWin orderFrontRegardless];
#elif CICI_OS_WINDOWS
    (void)hostWindow;
    HWND hwnd = nativeHwnd(toastWidget);
    if (hwnd == nullptr) {
        return;
    }
    ShowWindow(hwnd, SW_SHOWNOACTIVATE);
    if (mode == ToastAnchorMode::DesktopFallback) {
        SetWindowPos(hwnd, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
    }
#else
#error "Unsupported platform"
#endif
}

void detachWindow(QWidget* toastWidget, QWidget* hostWindow) {
#if CICI_OS_MACOS
    (void)hostWindow;
    NSWindow* toastWin = nativeNSWindow(toastWidget);
    if (toastWin == nil) {
        return;
    }
    if (NSWindow* parentWin = [toastWin parentWindow]; parentWin != nil) {
        [parentWin removeChildWindow:toastWin];
    }
#elif CICI_OS_WINDOWS
    (void)toastWidget;
    (void)hostWindow;
#else
#error "Unsupported platform"
#endif
}

QPoint computeToastPosition(const QSize& toastSize, QWidget* hostWindow, ToastAnchorMode mode) {
    QScreen* screen = nullptr;
    QRect hostFrame;

    if (mode == ToastAnchorMode::ObsCorner && hostWindow != nullptr) {
        hostFrame = hostWindow->frameGeometry();
        screen = hostWindow->screen();
        if (screen == nullptr) {
            screen = QGuiApplication::screenAt(hostFrame.center());
        }
    }
    if (screen == nullptr) {
        screen = QGuiApplication::primaryScreen();
    }

    const QRect screenAvailable = screen != nullptr ? screen->availableGeometry() : QRect(0, 0, 1280, 720);
    return detail::clampToastPositionToScreen(toastSize, hostFrame, screenAvailable, mode);
}

bool isWindowRectOccluded(QWidget* hostWindow, const QRect& globalRect) {
    if (hostWindow == nullptr || !globalRect.isValid()) {
        return false;
    }

#if CICI_OS_MACOS
    NSWindow* hostWin = nativeNSWindow(hostWindow);
    if (hostWin == nil) {
        return false;
    }
    if (![hostWin isVisible] || ([hostWin occlusionState] & NSWindowOcclusionStateVisible) == 0) {
        return true;
    }

    const CGWindowID hostNumber = static_cast<CGWindowID>([hostWin windowNumber]);
    const pid_t selfPid = getpid();

    CFArrayRef windowList = CGWindowListCopyWindowInfo(
        kCGWindowListOptionOnScreenAboveWindow | kCGWindowListExcludeDesktopElements, hostNumber);
    if (windowList == nullptr) {
        return false;
    }

    std::vector<QRect> upperRects;
    const CFIndex count = CFArrayGetCount(windowList);
    upperRects.reserve(static_cast<size_t>(count));

    for (CFIndex i = 0; i < count; ++i) {
        NSDictionary* info = (__bridge NSDictionary*)CFArrayGetValueAtIndex(windowList, i);
        if (info == nil) {
            continue;
        }
        NSNumber* pidNum = info[(__bridge NSString*)kCGWindowOwnerPID];
        if (pidNum != nil && static_cast<pid_t>([pidNum intValue]) == selfPid) {
            continue;
        }
        NSNumber* layerNum = info[(__bridge NSString*)kCGWindowLayer];
        if (layerNum != nil) {
            const int layer = [layerNum intValue];
            // Include normal, floating, and modal app windows (0..19); ignore desktop (<0) and system chrome (>=20).
            if (layer < 0 || layer >= 20) {
                continue;
            }
        }
        NSNumber* alphaNum = info[(__bridge NSString*)kCGWindowAlpha];
        if (alphaNum != nil && [alphaNum doubleValue] <= 0.05) {
            continue;
        }
        NSDictionary* boundsDict = info[(__bridge NSString*)kCGWindowBounds];
        CGRect bounds = CGRectZero;
        if (boundsDict == nil || !CGRectMakeWithDictionaryRepresentation((__bridge CFDictionaryRef)boundsDict, &bounds)) {
            continue;
        }
        if (bounds.size.width <= 1.0 || bounds.size.height <= 1.0) {
            continue;
        }
        upperRects.emplace_back(static_cast<int>(bounds.origin.x), static_cast<int>(bounds.origin.y),
                                static_cast<int>(bounds.size.width), static_cast<int>(bounds.size.height));
    }

    CFRelease(windowList);
    return detail::isRectOccludedByUpperRects(globalRect, upperRects);
#elif CICI_OS_WINDOWS
    HWND hostHwnd = nativeHwnd(hostWindow);
    if (hostHwnd == nullptr) {
        return false;
    }
    if (!IsWindowVisible(hostHwnd) || IsIconic(hostHwnd)) {
        return true;
    }

    RECT hostPhysicalRect{};
    if (!GetWindowRect(hostHwnd, &hostPhysicalRect)) {
        return false;
    }

    // Map Qt logical globalRect to physical Win32 pixels anchored to hostHwnd to stay accurate under mixed-DPI setups.
    const QRect hostLogical = hostWindow->frameGeometry();
    const double dpr = hostWindow->devicePixelRatioF() > 0.0 ? hostWindow->devicePixelRatioF() : 1.0;
    const int targetLeft = hostPhysicalRect.left + static_cast<int>((globalRect.left() - hostLogical.left()) * dpr);
    const int targetTop = hostPhysicalRect.top + static_cast<int>((globalRect.top() - hostLogical.top()) * dpr);
    const int targetWidth = (std::max)(1, static_cast<int>(globalRect.width() * dpr));
    const int targetHeight = (std::max)(1, static_cast<int>(globalRect.height() * dpr));
    const QRect physicalTarget(targetLeft, targetTop, targetWidth, targetHeight);

    const DWORD selfPid = GetCurrentProcessId();
    std::vector<QRect> upperRects;

    for (HWND hwnd = GetWindow(hostHwnd, GW_HWNDPREV); hwnd != nullptr; hwnd = GetWindow(hwnd, GW_HWNDPREV)) {
        if (!IsWindowVisible(hwnd) || IsIconic(hwnd)) {
            continue;
        }
        DWORD pid = 0;
        GetWindowThreadProcessId(hwnd, &pid);
        if (pid == selfPid) {
            continue;
        }
        if (isWindowDwmCloaked(hwnd) || isWindowFullyTransparent(hwnd)) {
            continue;
        }
        RECT r{};
        if (!readWindowPhysicalRect(hwnd, r)) {
            continue;
        }
        const int w = r.right - r.left;
        const int h = r.bottom - r.top;
        if (w <= 1 || h <= 1) {
            continue;
        }
        upperRects.emplace_back(r.left, r.top, w, h);
    }

    return detail::isRectOccludedByUpperRects(physicalTarget, upperRects);
#else
#error "Unsupported platform"
#endif
}

bool isForegroundAppFullscreen(QWidget* hostWindow) {
    (void)hostWindow;
#if CICI_OS_MACOS
    if (!isNativeCocoaPlatform()) {
        return false;
    }

    NSRunningApplication* frontApp = [[NSWorkspace sharedWorkspace] frontmostApplication];
    if (frontApp == nil) {
        return false;
    }
    const pid_t frontPid = frontApp.processIdentifier;
    if (frontPid == getpid()) {
        return false;
    }

    CFArrayRef windowList = CGWindowListCopyWindowInfo(
        kCGWindowListOptionOnScreenOnly | kCGWindowListExcludeDesktopElements, kCGNullWindowID);
    if (windowList == nullptr) {
        return false;
    }

    bool fullscreen = false;
    const CFIndex count = CFArrayGetCount(windowList);
    for (CFIndex i = 0; i < count; ++i) {
        NSDictionary* info = (__bridge NSDictionary*)CFArrayGetValueAtIndex(windowList, i);
        if (info == nil) {
            continue;
        }
        NSNumber* pidNum = info[(__bridge NSString*)kCGWindowOwnerPID];
        if (pidNum == nil || static_cast<pid_t>([pidNum intValue]) != frontPid) {
            continue;
        }
        NSNumber* layerNum = info[(__bridge NSString*)kCGWindowLayer];
        if (layerNum != nil) {
            const int layer = [layerNum intValue];
            // Include normal, floating, and modal app windows (0..19); ignore desktop (<0) and system chrome (>=20).
            if (layer < 0 || layer >= 20) {
                continue;
            }
        }
        NSNumber* alphaNum = info[(__bridge NSString*)kCGWindowAlpha];
        if (alphaNum != nil && [alphaNum doubleValue] <= 0.05) {
            continue;
        }
        NSDictionary* boundsDict = info[(__bridge NSString*)kCGWindowBounds];
        CGRect bounds = CGRectZero;
        if (boundsDict == nil || !CGRectMakeWithDictionaryRepresentation((__bridge CFDictionaryRef)boundsDict, &bounds)) {
            continue;
        }
        const QRect winRect(static_cast<int>(bounds.origin.x), static_cast<int>(bounds.origin.y),
                            static_cast<int>(bounds.size.width), static_cast<int>(bounds.size.height));
        QScreen* screen = QGuiApplication::screenAt(winRect.center());
        if (screen == nullptr) {
            screen = QGuiApplication::primaryScreen();
        }
        if (screen == nullptr) {
            continue;
        }
        const QRect screenGeom = screen->geometry();
        if (winRect.width() >= screenGeom.width() - 2 && winRect.height() >= screenGeom.height() - 2 &&
            winRect.left() <= screenGeom.left() + 2 && winRect.top() <= screenGeom.top() + 2) {
            fullscreen = true;
            break;
        }
    }

    CFRelease(windowList);
    return fullscreen;
#elif CICI_OS_WINDOWS
    if (!isNativeWindowsPlatform()) {
        return false;
    }

    const DWORD selfPid = GetCurrentProcessId();
    HWND fg = GetForegroundWindow();
    if (fg == nullptr || fg == GetDesktopWindow() || fg == GetShellWindow()) {
        return false;
    }
    DWORD fgPid = 0;
    GetWindowThreadProcessId(fg, &fgPid);
    if (fgPid == selfPid) {
        return false;
    }

    QUERY_USER_NOTIFICATION_STATE state = QUNS_ACCEPTS_NOTIFICATIONS;
    if (SUCCEEDED(SHQueryUserNotificationState(&state)) &&
        (state == QUNS_BUSY || state == QUNS_RUNNING_D3D_FULL_SCREEN || state == QUNS_PRESENTATION_MODE)) {
        return true;
    }

    // Catch borderless fullscreen games that SHQueryUserNotificationState may not classify as D3D fullscreen.
    HMONITOR monitor = MonitorFromWindow(fg, MONITOR_DEFAULTTONEAREST);
    if (monitor == nullptr) {
        return false;
    }
    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    if (!GetMonitorInfoW(monitor, &mi)) {
        return false;
    }
    RECT fgRect{};
    if (!readWindowPhysicalRect(fg, fgRect)) {
        return false;
    }

    constexpr int kTolerancePx = 2;
    return fgRect.left <= mi.rcMonitor.left + kTolerancePx && fgRect.top <= mi.rcMonitor.top + kTolerancePx &&
           fgRect.right >= mi.rcMonitor.right - kTolerancePx && fgRect.bottom >= mi.rcMonitor.bottom - kTolerancePx;
#else
#error "Unsupported platform"
#endif
}

} // namespace ToastPlatform
