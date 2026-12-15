// SPDX-FileCopyrightText: BANANAPIE LIMITED
// SPDX-License-Identifier: GPL-2.0-or-later
// See LICENSES/GPL-2.0-or-later.txt for the full license text.

#pragma once

#include <QString>
#include <QWidget>

class QLabel;
class QPropertyAnimation;
class QPushButton;
class QTimer;

enum class ToastTone {
    Info,
    Warning,
    Urgent,
};

enum class ToastDismissReason {
    UserClose,
    Timeout,
    ActionClicked,
    Replaced,
    Programmatic,
};

class FloatingToastWidget final : public QWidget {
    Q_OBJECT

public:
    explicit FloatingToastWidget(QWidget* parent = nullptr, Qt::WindowFlags flags = Qt::WindowFlags());
    ~FloatingToastWidget() override;

    void setContent(ToastTone tone, const QString& title, const QString& message, const QString& actionText,
                    int autoHideMs);
    void startPresentation(int autoHideMsOverride = -1);
    void dismiss(ToastDismissReason reason, bool animated = true);
    int remainingAutoHideMs() const;

signals:
    void actionClicked();
    void closed(ToastDismissReason reason);

protected:
    void paintEvent(QPaintEvent* event) override;
    bool event(QEvent* event) override;

private:
    void updateToneStyle();
    void startAutoHideTimer(int durationMs);
    void pauseAutoHideTimer();
    void resumeAutoHideTimer();
    void finishDismiss();

private:
    QLabel* titleLabel_ = nullptr;
    QLabel* messageLabel_ = nullptr;
    QPushButton* actionButton_ = nullptr;
    QPushButton* closeButton_ = nullptr;
    QTimer* autoHideTimer_ = nullptr;
    QPropertyAnimation* opacityAnimation_ = nullptr;
    ToastTone tone_ = ToastTone::Info;
    int autoHideMs_ = 0;
    int pausedRemainingMs_ = 0;
    bool hovered_ = false;
    bool dismissing_ = false;
    bool closedEmitted_ = false;
    ToastDismissReason dismissReason_ = ToastDismissReason::Programmatic;
};
