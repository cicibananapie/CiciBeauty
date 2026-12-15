// SPDX-FileCopyrightText: BANANAPIE LIMITED
// SPDX-License-Identifier: GPL-2.0-or-later
// See LICENSES/GPL-2.0-or-later.txt for the full license text.

#include "floatingtoastwidget.h"

#include <algorithm>

#include <QColor>
#include <QEasingCurve>
#include <QEvent>
#include <QHBoxLayout>
#include <QLabel>
#include <QPainter>
#include <QPainterPath>
#include <QPen>
#include <QPropertyAnimation>
#include <QPushButton>
#include <QTimer>
#include <QVBoxLayout>

namespace {

constexpr int kToastWidth = 348;
constexpr int kCornerRadius = 10;
constexpr int kAccentBarWidth = 4;
constexpr int kFadeInDurationMs = 160;
constexpr int kFadeOutDurationMs = 180;

QColor accentColorForTone(ToastTone tone) {
    switch (tone) {
    case ToastTone::Info:
        return QColor(0x5B, 0x9B, 0xF8);
    case ToastTone::Warning:
        return QColor(0xF5, 0x9E, 0x0B);
    case ToastTone::Urgent:
        return QColor(0xEF, 0x44, 0x44);
    }
    return QColor(0x5B, 0x9B, 0xF8);
}

QString actionButtonStyleForTone(ToastTone tone) {
    QString bg;
    QString hover;
    QString text;
    switch (tone) {
    case ToastTone::Info:
        bg = QStringLiteral("#3B82F6");
        hover = QStringLiteral("#2563EB");
        text = QStringLiteral("#FFFFFF");
        break;
    case ToastTone::Warning:
        bg = QStringLiteral("#D97706");
        hover = QStringLiteral("#B45309");
        text = QStringLiteral("#FFFFFF");
        break;
    case ToastTone::Urgent:
        bg = QStringLiteral("#DC2626");
        hover = QStringLiteral("#B91C1C");
        text = QStringLiteral("#FFFFFF");
        break;
    }

    return QStringLiteral(
               "QPushButton#toastActionButton {"
               "  background-color: %1;"
               "  color: %3;"
               "  border: none;"
               "  border-radius: 6px;"
               "  padding: 5px 12px;"
               "  font-size: 12px;"
               "  font-weight: 600;"
               "}"
               "QPushButton#toastActionButton:hover {"
               "  background-color: %2;"
               "}")
        .arg(bg, hover, text);
}

} // namespace

FloatingToastWidget::FloatingToastWidget(QWidget* parent, Qt::WindowFlags flags)
    : QWidget(parent, flags) {
    setObjectName(QStringLiteral("ciciFloatingToastWidget"));
    setAttribute(Qt::WA_ShowWithoutActivating, true);
    setAttribute(Qt::WA_TranslucentBackground, true);
    setFocusPolicy(Qt::NoFocus);
    setFixedWidth(kToastWidth);

    titleLabel_ = new QLabel(this);
    titleLabel_->setObjectName(QStringLiteral("toastTitleLabel"));
    titleLabel_->setTextFormat(Qt::PlainText);
    titleLabel_->setWordWrap(true);
    titleLabel_->setStyleSheet(QStringLiteral(
        "QLabel#toastTitleLabel { color: #F9FAFB; font-size: 13px; font-weight: 600; background: transparent; }"));
    titleLabel_->hide();

    closeButton_ = new QPushButton(QStringLiteral("\u00D7"), this);
    closeButton_->setObjectName(QStringLiteral("toastCloseButton"));
    closeButton_->setFocusPolicy(Qt::NoFocus);
    closeButton_->setCursor(Qt::PointingHandCursor);
    closeButton_->setFixedSize(22, 22);
    closeButton_->setStyleSheet(QStringLiteral(
        "QPushButton#toastCloseButton {"
        "  color: #9CA3AF;"
        "  background: transparent;"
        "  border: none;"
        "  border-radius: 4px;"
        "  font-size: 16px;"
        "  padding: 0px;"
        "}"
        "QPushButton#toastCloseButton:hover {"
        "  color: #F9FAFB;"
        "  background-color: rgba(255, 255, 255, 26);"
        "}"));
    connect(closeButton_, &QPushButton::clicked, this, [this]() {
        dismiss(ToastDismissReason::UserClose, true);
    });

    messageLabel_ = new QLabel(this);
    messageLabel_->setObjectName(QStringLiteral("toastMessageLabel"));
    messageLabel_->setTextFormat(Qt::PlainText);
    messageLabel_->setWordWrap(true);
    messageLabel_->setStyleSheet(QStringLiteral(
        "QLabel#toastMessageLabel { color: #D1D5DB; font-size: 12px; background: transparent; }"));

    actionButton_ = new QPushButton(this);
    actionButton_->setObjectName(QStringLiteral("toastActionButton"));
    actionButton_->setFocusPolicy(Qt::NoFocus);
    actionButton_->setCursor(Qt::PointingHandCursor);
    actionButton_->hide();
    connect(actionButton_, &QPushButton::clicked, this, [this]() {
        if (dismissing_) {
            return;
        }
        emit actionClicked();
        dismiss(ToastDismissReason::ActionClicked, false);
    });

    auto* headerLayout = new QHBoxLayout();
    headerLayout->setContentsMargins(0, 0, 0, 0);
    headerLayout->setSpacing(8);
    headerLayout->addWidget(titleLabel_, 1);
    headerLayout->addWidget(closeButton_, 0, Qt::AlignTop | Qt::AlignRight);

    auto* footerLayout = new QHBoxLayout();
    footerLayout->setContentsMargins(0, 4, 0, 0);
    footerLayout->addStretch(1);
    footerLayout->addWidget(actionButton_);

    auto* rootLayout = new QVBoxLayout(this);
    rootLayout->setContentsMargins(16, 12, 12, 12);
    rootLayout->setSpacing(6);
    rootLayout->addLayout(headerLayout);
    rootLayout->addWidget(messageLabel_);
    rootLayout->addLayout(footerLayout);

    autoHideTimer_ = new QTimer(this);
    autoHideTimer_->setTimerType(Qt::PreciseTimer);
    autoHideTimer_->setSingleShot(true);
    connect(autoHideTimer_, &QTimer::timeout, this, [this]() {
        dismiss(ToastDismissReason::Timeout, true);
    });

    opacityAnimation_ = new QPropertyAnimation(this, "windowOpacity", this);
    opacityAnimation_->setEasingCurve(QEasingCurve::OutCubic);
    connect(opacityAnimation_, &QPropertyAnimation::finished, this, [this]() {
        if (dismissing_) {
            finishDismiss();
        }
    });

    updateToneStyle();
}

FloatingToastWidget::~FloatingToastWidget() = default;

void FloatingToastWidget::setContent(ToastTone tone, const QString& title, const QString& message,
                                     const QString& actionText, int autoHideMs) {
    tone_ = tone;
    autoHideMs_ = (std::max)(0, autoHideMs);

    titleLabel_->setText(title);
    titleLabel_->setVisible(!title.isEmpty());

    messageLabel_->setText(message);

    actionButton_->setText(actionText);
    actionButton_->setVisible(!actionText.isEmpty());

    updateToneStyle();
    // Lock both min and max size after layout so macOS Fullscreen Spaces cannot stretch the window vertically.
    setMinimumHeight(0);
    setMaximumHeight(QWIDGETSIZE_MAX);
    if (layout() != nullptr) {
        layout()->activate();
    }
    const int targetHeight = (std::max)(minimumSizeHint().height(), sizeHint().height());
    setFixedSize(kToastWidth, (std::max)(1, targetHeight));
    update();
}

void FloatingToastWidget::startPresentation() {
    dismissing_ = false;
    closedEmitted_ = false;
    hovered_ = false;
    pausedRemainingMs_ = 0;

    opacityAnimation_->stop();
    setWindowOpacity(0.0);
    opacityAnimation_->setDuration(kFadeInDurationMs);
    opacityAnimation_->setStartValue(0.0);
    opacityAnimation_->setEndValue(1.0);
    opacityAnimation_->start();

    startAutoHideTimer(autoHideMs_);
}

void FloatingToastWidget::dismiss(ToastDismissReason reason, bool animated) {
    if (dismissing_) {
        return;
    }
    dismissing_ = true;
    dismissReason_ = reason;
    autoHideTimer_->stop();
    pausedRemainingMs_ = 0;
    opacityAnimation_->stop();

    if (!animated) {
        finishDismiss();
        return;
    }

    opacityAnimation_->setDuration(kFadeOutDurationMs);
    opacityAnimation_->setStartValue(windowOpacity());
    opacityAnimation_->setEndValue(0.0);
    opacityAnimation_->start();
}

int FloatingToastWidget::remainingAutoHideMs() const {
    if (dismissing_) {
        return 0;
    }
    if (autoHideTimer_->isActive()) {
        return (std::max)(0, autoHideTimer_->remainingTime());
    }
    if (hovered_ && pausedRemainingMs_ > 0) {
        return pausedRemainingMs_;
    }
    return 0;
}

void FloatingToastWidget::paintEvent(QPaintEvent* event) {
    (void)event;
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing, true);

    const QRectF bounds = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
    QPainterPath cardPath;
    cardPath.addRoundedRect(bounds, kCornerRadius, kCornerRadius);

    painter.fillPath(cardPath, QColor(0x23, 0x26, 0x2E, 242));

    painter.save();
    painter.setClipPath(cardPath);
    painter.fillRect(QRectF(bounds.left(), bounds.top(), kAccentBarWidth, bounds.height()), accentColorForTone(tone_));
    painter.restore();

    painter.setPen(QPen(QColor(0x3A, 0x3F, 0x4B), 1.0));
    painter.drawPath(cardPath);
}

bool FloatingToastWidget::event(QEvent* event) {
    if (event != nullptr && !dismissing_) {
        if (event->type() == QEvent::Enter) {
            hovered_ = true;
            pauseAutoHideTimer();
        } else if (event->type() == QEvent::Leave) {
            hovered_ = false;
            resumeAutoHideTimer();
        }
    }
    return QWidget::event(event);
}

void FloatingToastWidget::updateToneStyle() {
    actionButton_->setStyleSheet(actionButtonStyleForTone(tone_));
}

void FloatingToastWidget::startAutoHideTimer(int durationMs) {
    autoHideTimer_->stop();
    pausedRemainingMs_ = 0;
    if (durationMs > 0) {
        autoHideTimer_->start(durationMs);
    }
}

void FloatingToastWidget::pauseAutoHideTimer() {
    if (!autoHideTimer_->isActive()) {
        return;
    }
    pausedRemainingMs_ = (std::max)(1, autoHideTimer_->remainingTime());
    autoHideTimer_->stop();
}

void FloatingToastWidget::resumeAutoHideTimer() {
    if (dismissing_ || pausedRemainingMs_ <= 0) {
        return;
    }
    const int remaining = pausedRemainingMs_;
    pausedRemainingMs_ = 0;
    autoHideTimer_->start(remaining);
}

void FloatingToastWidget::finishDismiss() {
    if (closedEmitted_) {
        return;
    }
    closedEmitted_ = true;
    hide();
    emit closed(dismissReason_);
}
