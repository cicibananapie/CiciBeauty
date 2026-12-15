// SPDX-FileCopyrightText: BANANAPIE LIMITED
// SPDX-License-Identifier: GPL-2.0-or-later
// See LICENSES/GPL-2.0-or-later.txt for the full license text.

#pragma once

#include <vector>

#include <QPoint>
#include <QRect>
#include <QSize>
#include <Qt>

class QWidget;

enum class ToastAnchorMode {
    ObsCorner,
    DesktopFallback,
};

namespace ToastPlatform {

Qt::WindowFlags windowFlagsForMode(ToastAnchorMode mode);
void showWithoutActivating(QWidget* toastWidget, QWidget* hostWindow, ToastAnchorMode mode);
void detachWindow(QWidget* toastWidget, QWidget* hostWindow);
QPoint computeToastPosition(const QSize& toastSize, QWidget* hostWindow, ToastAnchorMode mode);
bool isWindowRectOccluded(QWidget* hostWindow, const QRect& globalRect);
bool hasFullscreenWindowOnHostScreen(QWidget* hostWindow);

namespace detail {
// Pure geometry helpers used by runtime code and exposed here for automated unit tests.
QPoint clampToastPositionToScreen(const QSize& toastSize, const QRect& hostFrame, const QRect& screenAvailable,
                                  ToastAnchorMode mode);
bool isRectOccludedByUpperRects(const QRect& targetRect, const std::vector<QRect>& upperRects);
} // namespace detail

} // namespace ToastPlatform
