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
#include <cwchar>
#include <iterator>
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

bool shouldExcludeFromCapture() {
#if !defined(OFFICIAL_BUILD)
    // Allow non-official dev builds to include the toast in screen recordings when explicitly opted in.
    if (qEnvironmentVariableIntValue("CICI_TOAST_ALLOW_CAPTURE") == 1) {
        return false;
    }
#endif
    return true;
}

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

HMONITOR resolveHostMonitorWindows(HWND hostHwnd) {
    if (hostHwnd != nullptr) {
        if (IsIconic(hostHwnd) != FALSE) {
            WINDOWPLACEMENT wp{};
            wp.length = sizeof(wp);
            if (GetWindowPlacement(hostHwnd, &wp) != FALSE) {
                if (HMONITOR mon = MonitorFromRect(&wp.rcNormalPosition, MONITOR_DEFAULTTONEAREST); mon != nullptr) {
                    return mon;
                }
            }
        }
        if (HMONITOR mon = MonitorFromWindow(hostHwnd, MONITOR_DEFAULTTONEAREST); mon != nullptr) {
            return mon;
        }
    }
    return MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY);
}

QScreen* resolveMinimizedHostScreenWindows(QWidget* hostWindow) {
    HWND hwnd = nativeHwnd(hostWindow);
    if (hwnd == nullptr) {
        return nullptr;
    }
    HMONITOR mon = resolveHostMonitorWindows(hwnd);
    if (mon == nullptr) {
        return nullptr;
    }
    MONITORINFOEXW mi{};
    mi.cbSize = sizeof(mi);
    if (GetMonitorInfoW(mon, &mi) == FALSE) {
        return nullptr;
    }
    const QString deviceName = QString::fromWCharArray(mi.szDevice);
    for (QScreen* candidate : QGuiApplication::screens()) {
        if (candidate != nullptr && candidate->name() == deviceName) {
            return candidate;
        }
    }
    return nullptr;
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

QScreen* resolveHostScreen(QWidget* hostWindow) {
    QScreen* screen = nullptr;
    if (hostWindow != nullptr) {
        // Prefer live geometry center when not minimized, because Qt's cached QWidget::screen()
        // can lag behind NSWindowDidChangeScreenNotification during cross-display moves.
        if (!hostWindow->isMinimized()) {
            const QRect hostFrame = hostWindow->frameGeometry();
            if (hostFrame.isValid()) {
                screen = QGuiApplication::screenAt(hostFrame.center());
            }
        }
#if CICI_OS_MACOS
#elif CICI_OS_WINDOWS
        else {
            // On Windows, minimized windows move to (-32000, -32000) and QWidget::screen() can lag
            // after cross-display moves; query the restored monitor directly via GetWindowPlacement.
            screen = resolveMinimizedHostScreenWindows(hostWindow);
        }
#else
#error "Unsupported platform"
#endif
        if (screen == nullptr) {
            screen = hostWindow->screen();
        }
    }
    if (screen == nullptr) {
        screen = QGuiApplication::primaryScreen();
    }
    return screen;
}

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

#if CICI_OS_MACOS
    // Pre-configure the native NSWindow BEFORE show() so macOS Fullscreen Spaces already see
    // FullScreenAuxiliary and fixed min/max size on the initial window-mapping pass.
    if (NSWindow* preWin = nativeNSWindow(toastWidget); preWin != nil) {
        [preWin setHidesOnDeactivate:NO];
        [preWin setHasShadow:YES];
        [preWin setSharingType:(shouldExcludeFromCapture() ? NSWindowSharingNone : NSWindowSharingReadOnly)];
        const NSSize fixedSize = NSMakeSize(toastWidget->width(), toastWidget->height());
        [preWin setContentMinSize:fixedSize];
        [preWin setContentMaxSize:fixedSize];
        if (mode == ToastAnchorMode::ObsCorner) {
            [preWin setCollectionBehavior:(NSWindowCollectionBehaviorFullScreenAuxiliary |
                                           NSWindowCollectionBehaviorTransient)];
        } else {
            [preWin setCollectionBehavior:(NSWindowCollectionBehaviorCanJoinAllSpaces |
                                           NSWindowCollectionBehaviorFullScreenAuxiliary |
                                           NSWindowCollectionBehaviorTransient)];
        }
    }

    toastWidget->show();

    NSWindow* toastWin = nativeNSWindow(toastWidget);
    if (toastWin == nil) {
        return;
    }

    [toastWin setHidesOnDeactivate:NO];
    [toastWin setHasShadow:YES];
    // Exclude the floating toast from macOS software screen capture (Display Capture / ScreenCaptureKit)
    // so live streams and recordings never accidentally capture subscription prompts.
    [toastWin setSharingType:(shouldExcludeFromCapture() ? NSWindowSharingNone : NSWindowSharingReadOnly)];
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
    toastWidget->show();
    (void)hostWindow;
    HWND hwnd = nativeHwnd(toastWidget);
    if (hwnd == nullptr) {
        return;
    }
    ShowWindow(hwnd, SW_SHOWNOACTIVATE);
    if (shouldExcludeFromCapture()) {
        // WDA_EXCLUDEFROMCAPTURE (Win10 2004+): hides the toast from DXGI/WGC screen capture without drawing a black box.
        constexpr DWORD kWdaExcludeFromCapture = 0x00000011;
        SetWindowDisplayAffinity(hwnd, kWdaExcludeFromCapture);
    }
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
    QRect hostFrame;
    if (mode == ToastAnchorMode::ObsCorner && hostWindow != nullptr) {
        hostFrame = hostWindow->frameGeometry();
    }

    // Both ObsCorner and DesktopFallback anchor to OBS's own display so multi-monitor setups
    // keep the toast on OBS's monitor instead of jumping onto a fullscreen game on another display.
    QScreen* screen = resolveHostScreen(hostWindow);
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
        const LONG_PTR exStyle = GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
        if ((exStyle & WS_EX_TRANSPARENT) != 0) {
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

bool hasFullscreenWindowOnHostScreen(QWidget* hostWindow) {
#if CICI_OS_MACOS
    if (!isNativeCocoaPlatform()) {
        return false;
    }

    QScreen* hostScreen = resolveHostScreen(hostWindow);
    if (hostScreen == nullptr) {
        return false;
    }
    const QRect targetScreenGeom = hostScreen->geometry();
    if (!targetScreenGeom.isValid()) {
        return false;
    }

    const pid_t selfPid = getpid();
    NSWindow* hostWin = nativeNSWindow(hostWindow);
    const bool hostVisible = hostWindow != nullptr && hostWindow->isVisible() && !hostWindow->isMinimized();
    const CGWindowID hostWindowNumber =
        (hostVisible && hostWin != nil) ? static_cast<CGWindowID>([hostWin windowNumber]) : kCGNullWindowID;
    const bool obsOnActiveSpace = hostVisible && hostWin != nil && [hostWin isVisible] && [hostWin isOnActiveSpace];
    const int shieldingLayer = static_cast<int>(CGShieldingWindowLevel());

    // Query all on-screen windows (front-to-back Z-order, including Window Server Menubar at layer 24).
    CFArrayRef windowList = CGWindowListCopyWindowInfo(kCGWindowListOptionOnScreenOnly, kCGNullWindowID);
    if (windowList == nullptr) {
        return false;
    }

    const CFIndex count = CFArrayGetCount(windowList);
    bool hasMenubarOnHostScreen = false;
    pid_t firstNonSelfNormalPid = -1;
    bool multipleNonSelfNormalPidsOnHostScreen = false;

    for (CFIndex i = 0; i < count; ++i) {
        NSDictionary* info = (__bridge NSDictionary*)CFArrayGetValueAtIndex(windowList, i);
        if (info == nil) {
            continue;
        }
        NSNumber* layerNum = info[(__bridge NSString*)kCGWindowLayer];
        if (layerNum == nil) {
            continue;
        }
        const int layer = [layerNum intValue];
        NSDictionary* boundsDict = info[(__bridge NSString*)kCGWindowBounds];
        CGRect bounds = CGRectZero;
        if (boundsDict == nil || !CGRectMakeWithDictionaryRepresentation((__bridge CFDictionaryRef)boundsDict, &bounds)) {
            continue;
        }
        const QRect winRect(static_cast<int>(bounds.origin.x), static_cast<int>(bounds.origin.y),
                            static_cast<int>(bounds.size.width), static_cast<int>(bounds.size.height));

        if (layer == 24) {
            NSString* ownerName = info[(__bridge NSString*)kCGWindowOwnerName];
            NSString* winName = info[(__bridge NSString*)kCGWindowName];
            if ([ownerName isEqualToString:@"Window Server"] && [winName isEqualToString:@"Menubar"] &&
                targetScreenGeom.intersects(winRect)) {
                hasMenubarOnHostScreen = true;
            }
            continue;
        }

        if (layer != 0 || bounds.size.width <= 50.0 || bounds.size.height <= 50.0) {
            continue;
        }
        NSNumber* alphaNum = info[(__bridge NSString*)kCGWindowAlpha];
        if (alphaNum != nil && [alphaNum doubleValue] <= 0.05) {
            continue;
        }
        NSNumber* pidNum = info[(__bridge NSString*)kCGWindowOwnerPID];
        if (pidNum == nil) {
            continue;
        }
        const pid_t pid = static_cast<pid_t>([pidNum intValue]);
        if (pid != selfPid && targetScreenGeom.intersects(winRect)) {
            if (firstNonSelfNormalPid < 0) {
                firstNonSelfNormalPid = pid;
            } else if (pid != firstNonSelfNormalPid) {
                multipleNonSelfNormalPidsOnHostScreen = true;
            }
        }
    }

    // 2. Scan normal app windows (layer == 0) in front-to-back Z-order.
    //    - Ignoring layer != 0 filters out floating screen-share borders, HUDs, and screenshot overlays.
    //    - Stopping at hostWindowNumber ensures fullscreen windows buried behind OBS do not block OBS.
    constexpr int kTolerancePx = 2;
    constexpr int kMaxNotchInsetPx = 44;
    bool fullscreen = false;
    for (CFIndex i = 0; i < count; ++i) {
        NSDictionary* info = (__bridge NSDictionary*)CFArrayGetValueAtIndex(windowList, i);
        if (info == nil) {
            continue;
        }
        NSNumber* layerNum = info[(__bridge NSString*)kCGWindowLayer];
        if (layerNum == nil) {
            continue;
        }
        const int layer = [layerNum intValue];
        // Only normal app windows (layer == 0) and exclusive-display shielding windows can be true fullscreen;
        // floating overlays (e.g. Zoom sharing borders, HUDs, screenshot tools) sit in intermediate layers.
        if (layer != 0 && layer != shieldingLayer) {
            continue;
        }
        NSNumber* pidNum = info[(__bridge NSString*)kCGWindowOwnerPID];
        if (pidNum != nil && static_cast<pid_t>([pidNum intValue]) == selfPid) {
            NSNumber* winNum = info[(__bridge NSString*)kCGWindowNumber];
            if (hostWindowNumber != kCGNullWindowID && winNum != nil &&
                static_cast<CGWindowID>([winNum unsignedIntValue]) == hostWindowNumber) {
                // OBS itself is in front of everything below it on this Space (including OBS's own fullscreen Space).
                break;
            }
            continue;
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
        const bool coversSidesAndBottom = winRect.left() <= targetScreenGeom.left() + kTolerancePx &&
                                          winRect.right() >= targetScreenGeom.right() - kTolerancePx &&
                                          winRect.bottom() >= targetScreenGeom.bottom() - kTolerancePx;
        if (!coversSidesAndBottom) {
            continue;
        }
        // Borderless fullscreen game covering the full display (including top menu-bar edge).
        const bool coversTopExact = winRect.top() <= targetScreenGeom.top() + kTolerancePx;
        // Notched MacBook native Fullscreen Space (no Menubar, exclusive to a single non-OBS app Space).
        const bool coversNotchedFullscreenSpace = !hasMenubarOnHostScreen && !obsOnActiveSpace &&
                                                  !multipleNonSelfNormalPidsOnHostScreen &&
                                                  winRect.top() <= targetScreenGeom.top() + kMaxNotchInsetPx;
        if (coversTopExact || coversNotchedFullscreenSpace) {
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

    HWND hostHwnd = nativeHwnd(hostWindow);
    HMONITOR targetMonitor = resolveHostMonitorWindows(hostHwnd);
    if (targetMonitor == nullptr) {
        return false;
    }
    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    if (!GetMonitorInfoW(targetMonitor, &mi)) {
        return false;
    }

    const DWORD selfPid = GetCurrentProcessId();
    // 1. Exclusive D3D fullscreen / presentation mode when the foreground app is on OBS's monitor.
    HWND fg = GetForegroundWindow();
    if (fg != nullptr && fg != GetDesktopWindow() && fg != GetShellWindow()) {
        DWORD fgPid = 0;
        GetWindowThreadProcessId(fg, &fgPid);
        if (fgPid != selfPid && MonitorFromWindow(fg, MONITOR_DEFAULTTONEAREST) == targetMonitor) {
            QUERY_USER_NOTIFICATION_STATE state = QUNS_ACCEPTS_NOTIFICATIONS;
            if (SUCCEEDED(SHQueryUserNotificationState(&state)) &&
                (state == QUNS_RUNNING_D3D_FULL_SCREEN || state == QUNS_PRESENTATION_MODE)) {
                return true;
            }
        }
    }

    // 2. Borderless fullscreen (e.g., DX12 games, F11 fullscreen) in front-to-back Z-order on OBS's monitor.
    //    - Stop if we reach a visible OBS window first (OBS is above any backgrounded fullscreen window).
    //    - Reject click-through/tool overlays (Discord/NVIDIA/Zoom sharing borders) and standard titled/resizable
    //      maximized windows (prevents false positives when the Windows taskbar is set to auto-hide).
    struct EnumContext {
        HMONITOR targetMonitor = nullptr;
        RECT monitorRect{};
        DWORD selfPid = 0;
        HWND hostHwnd = nullptr;
        bool hostVisibleOnMonitor = false;
        HWND desktopHwnd = nullptr;
        HWND shellHwnd = nullptr;
        bool found = false;
    };

    EnumContext ctx;
    ctx.targetMonitor = targetMonitor;
    ctx.monitorRect = mi.rcMonitor;
    ctx.selfPid = selfPid;
    ctx.hostHwnd = hostHwnd;
    ctx.hostVisibleOnMonitor = hostHwnd != nullptr && IsWindowVisible(hostHwnd) && !IsIconic(hostHwnd) &&
                               MonitorFromWindow(hostHwnd, MONITOR_DEFAULTTONEAREST) == targetMonitor;
    ctx.desktopHwnd = GetDesktopWindow();
    ctx.shellHwnd = GetShellWindow();

    EnumWindows(
        [](HWND hwnd, LPARAM lParam) -> BOOL {
            auto* c = reinterpret_cast<EnumContext*>(lParam);
            if (c->hostVisibleOnMonitor && hwnd == c->hostHwnd) {
                return FALSE;
            }
            if (hwnd == c->desktopHwnd || hwnd == c->shellHwnd || !IsWindowVisible(hwnd) || IsIconic(hwnd)) {
                return TRUE;
            }
            DWORD pid = 0;
            GetWindowThreadProcessId(hwnd, &pid);
            if (pid == c->selfPid) {
                return TRUE;
            }
            if (isWindowDwmCloaked(hwnd) || isWindowFullyTransparent(hwnd)) {
                return TRUE;
            }
            if (MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST) != c->targetMonitor) {
                return TRUE;
            }
            const LONG_PTR exStyle = GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
            if ((exStyle & (WS_EX_TRANSPARENT | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE)) != 0) {
                return TRUE;
            }
            const LONG_PTR style = GetWindowLongPtrW(hwnd, GWL_STYLE);
            if ((style & WS_CAPTION) == WS_CAPTION || (style & WS_THICKFRAME) != 0) {
                return TRUE;
            }
            wchar_t className[64] = {};
            if (GetClassNameW(hwnd, className, static_cast<int>(std::size(className))) > 0) {
                if (wcscmp(className, L"Progman") == 0 || wcscmp(className, L"WorkerW") == 0) {
                    return TRUE;
                }
            }
            RECT r{};
            if (!readWindowPhysicalRect(hwnd, r)) {
                return TRUE;
            }
            constexpr int kTolerancePx = 2;
            if (r.left <= c->monitorRect.left + kTolerancePx && r.top <= c->monitorRect.top + kTolerancePx &&
                r.right >= c->monitorRect.right - kTolerancePx && r.bottom >= c->monitorRect.bottom - kTolerancePx) {
                c->found = true;
                return FALSE;
            }
            return TRUE;
        },
        reinterpret_cast<LPARAM>(&ctx));

    return ctx.found;
#else
#error "Unsupported platform"
#endif
}

} // namespace ToastPlatform
