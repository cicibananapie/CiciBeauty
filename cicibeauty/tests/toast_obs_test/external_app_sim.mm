// SPDX-FileCopyrightText: BANANAPIE LIMITED
// SPDX-License-Identifier: GPL-2.0-or-later
// See LICENSES/GPL-2.0-or-later.txt for the full license text.

// Cross-platform external-PID helper app to simulate another application covering OBS,
// a normal titled maximized window, or a borderless fullscreen game on a specific monitor.

#include <cstdlib>
#include <string>

#include <QApplication>
#include <QLabel>
#include <QRect>
#include <QScreen>
#include <QString>
#include <QTimer>
#include <QVBoxLayout>
#include <QWidget>
#include <QWindow>

#if CICI_OS_MACOS
#import <Cocoa/Cocoa.h>
#elif CICI_OS_WINDOWS
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <Windows.h>
#else
#error "Unsupported platform"
#endif

namespace {

void assignTargetScreen(QWidget& win, const QRect& targetGeom) {
    if (QScreen* target = QGuiApplication::screenAt(targetGeom.center()); target != nullptr) {
        win.createWinId();
        if (QWindow* wh = win.windowHandle(); wh != nullptr) {
            wh->setScreen(target);
        }
    }
}

void raiseAndActivateWindow(QWidget& win, bool borderlessFullscreen) {
#if CICI_OS_MACOS
    (void)borderlessFullscreen;
    NSView* view = reinterpret_cast<NSView*>(win.winId());
    if (NSWindow* nsWin = view ? [view window] : nil) {
        [nsWin setLevel:NSNormalWindowLevel];
        [nsWin orderFrontRegardless];
    }
    [NSApp activateIgnoringOtherApps:YES];
#elif CICI_OS_WINDOWS
    HWND hwnd = reinterpret_cast<HWND>(win.winId());
    if (hwnd != nullptr) {
        if (borderlessFullscreen) {
            LONG_PTR style = GetWindowLongPtrW(hwnd, GWL_STYLE);
            style &= ~(WS_CAPTION | WS_THICKFRAME | WS_MINIMIZEBOX | WS_MAXIMIZEBOX | WS_SYSMENU);
            style |= WS_POPUP | WS_VISIBLE;
            SetWindowLongPtrW(hwnd, GWL_STYLE, style);
            HMONITOR mon = MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST);
            MONITORINFO mi{};
            mi.cbSize = sizeof(mi);
            if (mon != nullptr && GetMonitorInfoW(mon, &mi) != FALSE) {
                // Snap directly to physical monitor bounds so mixed-DPI scaling cannot leave a 1-2px gap.
                SetWindowPos(hwnd, HWND_TOP, mi.rcMonitor.left, mi.rcMonitor.top,
                             mi.rcMonitor.right - mi.rcMonitor.left, mi.rcMonitor.bottom - mi.rcMonitor.top,
                             SWP_FRAMECHANGED | SWP_SHOWWINDOW);
            } else {
                SetWindowPos(hwnd, HWND_TOP, 0, 0, 0, 0,
                             SWP_NOMOVE | SWP_NOSIZE | SWP_FRAMECHANGED | SWP_SHOWWINDOW);
            }
        } else {
            SetWindowPos(hwnd, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW);
        }
        ShowWindow(hwnd, SW_SHOWNORMAL);
        SetForegroundWindow(hwnd);
    }
#else
#error "Unsupported platform"
#endif
}

} // namespace

int main(int argc, char* argv[]) {
    QApplication app(argc, argv);

    if (argc < 3) {
        return 1;
    }

    const std::string mode = argv[1];
    const bool isTitledCover = (mode == "--titled-cover");
    const Qt::WindowFlags flags = isTitledCover ? Qt::Window : (Qt::Window | Qt::FramelessWindowHint);

    QWidget win(nullptr, flags);
    auto* layout = new QVBoxLayout(&win);
    auto* label = new QLabel(&win);
    label->setAlignment(Qt::AlignCenter);
    label->setWordWrap(true);
    layout->addWidget(label);

    int durationMs = 3000;
    if ((mode == "--occlude" || isTitledCover) && argc >= 7) {
        const QRect geom(std::atoi(argv[2]), std::atoi(argv[3]), std::atoi(argv[4]), std::atoi(argv[5]));
        durationMs = std::atoi(argv[6]);

        win.setWindowTitle(QStringLiteral("Simulated External App"));
        win.setStyleSheet(QStringLiteral(
            "QWidget { background-color: #1E293B; border: 2px solid #38BDF8; }"
            "QLabel { color: #F8FAFC; font-size: 18px; font-weight: 600; }"));
        label->setText(QStringLiteral("%1\n(%2, %3  %4x%5)")
                           .arg(isTitledCover ? QStringLiteral("Simulated Maximized Titled App (NOT Fullscreen)")
                                              : QStringLiteral("Simulated External App (Zoom/Chrome)"))
                           .arg(geom.x()).arg(geom.y()).arg(geom.width()).arg(geom.height()));
        assignTargetScreen(win, geom);
        if (!isTitledCover) {
            win.setFixedSize(geom.size());
        }
        win.setGeometry(geom);
        win.show();
        win.setGeometry(geom);
        raiseAndActivateWindow(win, false);
    } else if ((mode == "--fullscreen" && argc >= 3) || (mode == "--fullscreen-rect" && argc >= 7)) {
        QRect geom;
        if (mode == "--fullscreen-rect") {
            geom = QRect(std::atoi(argv[2]), std::atoi(argv[3]), std::atoi(argv[4]), std::atoi(argv[5]));
            durationMs = std::atoi(argv[6]);
        } else {
            durationMs = std::atoi(argv[2]);
            QScreen* screen = QGuiApplication::primaryScreen();
            geom = screen != nullptr ? screen->geometry() : QRect(0, 0, 1440, 900);
        }

        win.setStyleSheet(QStringLiteral(
            "QWidget { background-color: #18181B; border: 3px solid #EF4444; }"
            "QLabel { color: #FAFAFA; font-size: 28px; font-weight: 700; }"));
        label->setText(QStringLiteral("Simulated Fullscreen Game (External App)\n(%1, %2  %3x%4)\n\nClosing automatically...")
                           .arg(geom.x()).arg(geom.y()).arg(geom.width()).arg(geom.height()));
        assignTargetScreen(win, geom);
        win.setFixedSize(geom.size());
        win.setGeometry(geom);
        win.show();
        win.setGeometry(geom);
        raiseAndActivateWindow(win, true);
    } else {
        return 1;
    }

    QTimer::singleShot(durationMs, &app, &QCoreApplication::quit);
    return app.exec();
}
