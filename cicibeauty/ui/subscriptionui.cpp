// SPDX-FileCopyrightText: BANANAPIE LIMITED
// SPDX-License-Identifier: GPL-2.0-or-later
// See LICENSES/GPL-2.0-or-later.txt for the full license text.

#include "subscriptionui.h"

#include <algorithm>

#include <QGuiApplication>
#include <QLabel>
#include <QPushButton>
#include <QScreen>
#include <QStackedLayout>
#include <QTimer>
#include <QVBoxLayout>
#include <QWindow>

#include "log.h"
#include "../modelapp.h"
#include "../qstringconv.h"
#include "../statistics/subscriptionanalytics.h"
#include "subscriptionuiformatter.h"

namespace {

constexpr int kPaymentPollingIntervalMs = 10 * 1000;
constexpr int kPaymentPendingTimeoutMs = 10 * 60 * 1000;
constexpr int kPaymentCheckingTimeoutMs = 2 * 60 * 1000;

const char* subscriptionTypeLogName(SubscriptionType type) {
    switch (type) {
    case SubscriptionType::None:
        return "None";
    case SubscriptionType::Temporary:
        return "Temporary";
    case SubscriptionType::FreeTrial:
        return "FreeTrial";
    case SubscriptionType::WatermarkTrial:
        return "WatermarkTrial";
    case SubscriptionType::DailyFree:
        return "DailyFree";
    case SubscriptionType::DailyFreeExhausted:
        return "DailyFreeExhausted";
    case SubscriptionType::Monthly:
        return "Monthly";
    case SubscriptionType::OneMonth:
        return "OneMonth";
    case SubscriptionType::Yearly:
        return "Yearly";
    case SubscriptionType::OneYear:
        return "OneYear";
    }

    return "Unknown";
}

QLabel* createPageTitle(const QString& text, QWidget* parent) {
    auto* label = new QLabel(text, parent);
    label->setAlignment(Qt::AlignCenter);
    label->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    label->setStyleSheet(QStringLiteral(
        "font-size: 22px; font-weight: 600; color: #F7F3EA;"
        "border: none; background-color: transparent;"));
    return label;
}

QLabel* createPageDescription(const QString& text, QWidget* parent) {
    auto* label = new QLabel(text, parent);
    label->setAlignment(Qt::AlignCenter);
    label->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    label->setWordWrap(true);
    label->setStyleSheet(QStringLiteral(
        "font-size: 13px; color: #BFC4CF;"
        "border: none; background-color: transparent;"));
    return label;
}

QPushButton* createPageButton(const QString& text, QWidget* parent) {
    auto* button = new QPushButton(text, parent);
    button->setMinimumWidth(164);
    button->setFixedHeight(42);
    button->setCursor(Qt::PointingHandCursor);
    button->setStyleSheet(QStringLiteral(
        "QPushButton {"
        "  background: qlineargradient(x1: 0, y1: 0, x2: 1, y2: 0,"
        "                              stop: 0 #F7D98C, stop: 1 #E5AE47);"
        "  color: #1F1605;"
        "  border: none;"
        "  border-radius: 8px;"
        "  padding: 0 26px;"
        "  font-size: 14px;"
        "  font-weight: 700;"
        "}"
        "QPushButton:hover {"
        "  background: qlineargradient(x1: 0, y1: 0, x2: 1, y2: 0,"
        "                              stop: 0 #FFE49E, stop: 1 #F0BC58);"
        "}"
        "QPushButton:pressed {"
        "  background-color: #D49B35;"
        "}"));
    return button;
}

} // namespace

SubscriptionTipWidget::SubscriptionTipWidget(GlobalModel* app, QWidget* parent)
    : QWidget(parent), app_(app) {
    setObjectName(QStringLiteral("subscriptionTipWidget"));
    setFixedHeight(52);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    setStyleSheet(QStringLiteral(
        "QWidget#subscriptionTipWidget {"
        "  background-color: #332D1F;"
        "  border: 1px solid #6B5830;"
        "  border-radius: 4px;"
        "}"));

    messageLabel_ = new QLabel(this);
    messageLabel_->setStyleSheet(QStringLiteral(
        "color: #F3D38A; border: none; background-color: transparent;"));

    actionButton_ = new QPushButton(tr("\u2726 Unlock Cici VIP"), this);
    actionButton_->setCursor(Qt::PointingHandCursor);
    actionButton_->setStyleSheet(QStringLiteral(
        "QPushButton {"
        "  background: qlineargradient(x1: 0, y1: 0, x2: 1, y2: 0,"
        "                              stop: 0 #F7D98C, stop: 1 #E5AE47);"
        "  color: #1F1605;"
        "  border: none;"
        "  border-radius: 6px;"
        "  padding: 6px 14px;"
        "  font-size: 12px;"
        "  font-weight: 700;"
        "}"
        "QPushButton:hover {"
        "  background: qlineargradient(x1: 0, y1: 0, x2: 1, y2: 0,"
        "                              stop: 0 #FFE49E, stop: 1 #F0BC58);"
        "}"
        "QPushButton:pressed {"
        "  background-color: #D49B35;"
        "}"));

    closeButton_ = new QPushButton(QStringLiteral("\u00d7"), this);
    closeButton_->setObjectName(QStringLiteral("subscriptionTipCloseButton"));
    closeButton_->setToolTip(tr("Close"));
    closeButton_->setFocusPolicy(Qt::NoFocus);
    closeButton_->setCursor(Qt::PointingHandCursor);
    closeButton_->setFixedSize(28, 28);
    closeButton_->setStyleSheet(QStringLiteral(
        "QPushButton#subscriptionTipCloseButton {"
        "  color: #B8BEC9;"
        "  background-color: transparent;"
        "  border: none;"
        "  border-radius: 4px;"
        "  font-size: 18px;"
        "  padding: 0px;"
        "  min-width: 0px;"
        "  min-height: 0px;"
        "}"
        "QPushButton#subscriptionTipCloseButton:hover {"
        "  color: #FFFFFF;"
        "  background-color: rgba(255, 255, 255, 26);"
        "}"));

    auto* layout = new QHBoxLayout(this);
    layout->setContentsMargins(16, 0, 8, 0);
    layout->setSpacing(8);
    layout->addWidget(messageLabel_);
    layout->addStretch();
    layout->addWidget(actionButton_);
    layout->addWidget(closeButton_);

    auto* controller = app_->subscriptionController();
    QObject::connect(controller,
                     &SubscriptionController::subscriptionInfoUpdated,
                     this,
                     &SubscriptionTipWidget::updateSubscriptionState);
    QObject::connect(controller,
                     &SubscriptionController::aboutToExpire,
                     this,
                     &SubscriptionTipWidget::updateSubscriptionState);
    QObject::connect(controller,
                     &SubscriptionController::expired,
                     this,
                     &SubscriptionTipWidget::updateSubscriptionState);
    QObject::connect(actionButton_, &QPushButton::clicked,
                     this, [this]() {
                         app_->startSubscriptionPurchase(
                             window(), SubscriptionUiSource::ExpirationTip);
                     });
    QObject::connect(closeButton_, &QPushButton::clicked,
                     this, [this]() {
                         reportSubscriptionUiAction(app_, SubscriptionUiAction::TipCloseClick,
                             SubscriptionUiSource::ExpirationTip);
                         hide();
                     });

    updateSubscriptionState();
}

void SubscriptionTipWidget::updateSubscriptionState() {
    auto* controller = app_->subscriptionController();
    if (controller->uid().empty()) {
        hide();
        return;
    }

    const SubscriptionType type = controller->subscriptionType();
    const uint32_t days = controller->howManyDaysBeforeExpire();

    switch (type) {
    case SubscriptionType::None:
    case SubscriptionType::Temporary:
    case SubscriptionType::Monthly:
    case SubscriptionType::Yearly:
        hide();
        return;
    case SubscriptionType::FreeTrial:
        if (days != 1) {
            hide();
            return;
        }
        messageLabel_->setText(
            tr("Tomorrow your trial will include a watermark. Upgrade to keep watermark-free effects."));
        actionButton_->setText(tr("\u2726 Remove Watermark"));
        closeButton_->show();
        show();
        return;
    case SubscriptionType::WatermarkTrial:
        if (days <= 1) {
            messageLabel_->setText(
                tr("Watermark trial expires tomorrow. Upgrade to remove the watermark."));
        } else {
            messageLabel_->setText(
                tr("Watermark trial · %1 days left. Upgrade to remove the watermark.").arg(days));
        }
        actionButton_->setText(tr("\u2726 Remove Watermark"));
        closeButton_->show();
        show();
        return;
    case SubscriptionType::DailyFree: {
        const uint32_t remainingSec = controller->dailyRemainingSeconds();
        const uint32_t remainingMin = remainingSec > 0 ? (remainingSec + 59) / 60 : 1;
        messageLabel_->setText(
            tr("Daily free · %1 min left (with watermark).").arg(remainingMin));
        actionButton_->setText(tr("\u2726 Unlock Unlimited"));
        closeButton_->show();
        show();
        return;
    }
    case SubscriptionType::DailyFreeExhausted:
        messageLabel_->setText(
            tr("Daily free time used up. Upgrade for unlimited watermark-free use."));
        actionButton_->setText(tr("\u2726 Unlock Unlimited"));
        closeButton_->hide();
        show();
        return;
    case SubscriptionType::OneMonth:
    case SubscriptionType::OneYear: {
        if (days == 0 || days > 7) {
            hide();
            return;
        }
        const QString typeName = SubscriptionUi::membershipTypeName(type);
        if (days == 1) {
            messageLabel_->setText(
                tr("Your %1 membership expires tomorrow.").arg(typeName));
        } else {
            messageLabel_->setText(
                tr("Your %1 membership expires in %2 days.")
                    .arg(typeName)
                    .arg(days));
        }
        actionButton_->setText(tr("\u2726 Renew VIP"));
        closeButton_->show();
        show();
        return;
    }
    }
}

PurchasePromptPage::PurchasePromptPage(QWidget* parent)
    : QWidget(parent) {
    auto* badgeLabel = new QLabel(QStringLiteral("Cici VIP"), this);
    badgeLabel->setAlignment(Qt::AlignCenter);
    badgeLabel->setFixedSize(144, 30);
    badgeLabel->setStyleSheet(QStringLiteral(
        "QLabel {"
        "  color: #E8D49B;"
        "  background-color: #3A382F;"
        "  border: 1px solid #85744D;"
        "  border-radius: 15px;"
        "  font-size: 13px;"
        "  font-weight: 600;"
        "}"));

    titleLabel_ = createPageTitle({}, this);
    descriptionLabel_ = createPageDescription({}, this);
    purchaseButton_ = createPageButton({}, this);

    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(20, 28, 20, 28);
    layout->setSpacing(0);
    layout->addStretch();
    layout->addWidget(badgeLabel, 0, Qt::AlignHCenter);
    layout->addSpacing(14);
    layout->addWidget(titleLabel_);
    layout->addSpacing(10);
    layout->addWidget(descriptionLabel_);
    layout->addSpacing(20);
    layout->addWidget(purchaseButton_, 0, Qt::AlignHCenter);
    layout->addStretch();

    QObject::connect(purchaseButton_, &QPushButton::clicked,
                     this, &PurchasePromptPage::purchaseRequested);
    setSubscriptionType(SubscriptionType::None);
}

void PurchasePromptPage::setSubscriptionType(SubscriptionType type) {
    if (type == SubscriptionType::DailyFreeExhausted) {
        titleLabel_->setText(tr("Daily Free Time Used Up"));
        descriptionLabel_->setText(
            tr("Upgrade to Cici VIP for unlimited watermark-free beauty tools, AI effects, effect assets, and saved presets."));
        purchaseButton_->setText(tr("\u2726 Unlock Unlimited"));
        return;
    }

    titleLabel_->setText(tr("Upgrade to Cici VIP"));
    descriptionLabel_->setText(
        tr("Subscribe to use advanced beauty tools, AI effects, effect assets, and saved presets."));
    purchaseButton_->setText(tr("\u2726 Unlock Cici VIP"));
}

PaymentPendingPage::PaymentPendingPage(QWidget* parent)
    : QWidget(parent) {
    titleLabel_ = createPageTitle(tr("Complete Your Purchase"), this);
    descriptionLabel_ = createPageDescription(
        tr("Complete the purchase in your browser, then return here to confirm."),
        this);
    completedButton_ = createPageButton(tr("I've Completed Payment"), this);

    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(20, 30, 20, 30);
    layout->setSpacing(16);
    layout->addStretch();
    layout->addWidget(titleLabel_);
    layout->addWidget(descriptionLabel_);
    layout->addSpacing(12);
    layout->addWidget(completedButton_, 0, Qt::AlignHCenter);
    layout->addStretch();

    QObject::connect(completedButton_, &QPushButton::clicked,
                     this, &PaymentPendingPage::paymentCompleted);
}

CheckingPage::CheckingPage(QWidget* parent)
    : QWidget(parent) {
    auto* titleLabel = createPageTitle(tr("Confirming Membership Status"), this);
    auto* descriptionLabel = createPageDescription(tr("Please wait..."), this);

    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(20, 30, 20, 30);
    layout->setSpacing(16);
    layout->addStretch();
    layout->addWidget(titleLabel);
    layout->addWidget(descriptionLabel);
    layout->addStretch();
}

CheckFailedPage::CheckFailedPage(QWidget* parent)
    : QWidget(parent) {
    auto* titleLabel = createPageTitle(
        tr("Unable to Confirm Membership Status"), this);
    auto* descriptionLabel = createPageDescription(
        tr("Check your network connection or try again later."), this);
    auto* retryButton = createPageButton(tr("Check Again"), this);
    auto* backButton = new QPushButton(tr("Back"), this);
    backButton->setFixedSize(260, 36);
    backButton->setCursor(Qt::PointingHandCursor);
    backButton->setStyleSheet(QStringLiteral(
        "QPushButton {"
        "  background-color: transparent;"
        "  color: #B8BEC9;"
        "  border: none;"
        "  font-size: 13px;"
        "}"
        "QPushButton:hover {"
        "  color: #FFFFFF;"
        "}"));

    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(20, 24, 20, 24);
    layout->setSpacing(12);
    layout->addStretch();
    layout->addWidget(titleLabel);
    layout->addWidget(descriptionLabel);
    layout->addSpacing(8);
    layout->addWidget(retryButton, 0, Qt::AlignHCenter);
    layout->addWidget(backButton, 0, Qt::AlignHCenter);
    layout->addStretch();

    QObject::connect(retryButton, &QPushButton::clicked,
                     this, &CheckFailedPage::retryRequested);
    QObject::connect(backButton, &QPushButton::clicked,
                     this, &CheckFailedPage::backRequested);
}

SubscriptionWidget::SubscriptionWidget(GlobalModel* app, QWidget* parent)
    : QWidget(parent), app_(app) {
    setWindowTitle(tr("Cici Beauty"));
    setWindowFlags(Qt::Dialog
                   | Qt::WindowTitleHint
                   | Qt::WindowSystemMenuHint
                   | Qt::WindowCloseButtonHint
                   | Qt::MSWindowsFixedSizeDialogHint);
    setWindowModality(Qt::ApplicationModal);
    setFixedSize(420, 276);
    setObjectName(QStringLiteral("subscriptionWidget"));
    setAttribute(Qt::WA_StyledBackground, true);
    setStyleSheet(QStringLiteral(
        "QWidget#subscriptionWidget {"
        "  background-color: #252A36;"
        "  border: 1px solid #71664F;"
        "  border-radius: 10px;"
        "}"));

    stackLayout_ = new QStackedLayout(this);
    stackLayout_->setContentsMargins(0, 0, 0, 0);

    purchasePromptPage_ = new PurchasePromptPage(this);
    paymentPendingPage_ = new PaymentPendingPage(this);
    checkingPage_ = new CheckingPage(this);
    checkFailedPage_ = new CheckFailedPage(this);
    paymentPollingTimer_ = new QTimer(this);
    paymentTimeoutTimer_ = new QTimer(this);
    paymentPollingTimer_->setInterval(kPaymentPollingIntervalMs);
    paymentTimeoutTimer_->setSingleShot(true);

    stackLayout_->addWidget(purchasePromptPage_);
    stackLayout_->addWidget(paymentPendingPage_);
    stackLayout_->addWidget(checkingPage_);
    stackLayout_->addWidget(checkFailedPage_);
    stackLayout_->setCurrentWidget(purchasePromptPage_);
    LogInfo << "SubscriptionWidget: page=PurchasePrompt reason=initialized"
            << logEnd;

    QObject::connect(purchasePromptPage_, &PurchasePromptPage::purchaseRequested,
                     this, &SubscriptionWidget::beginPurchase);
    QObject::connect(paymentPendingPage_, &PaymentPendingPage::paymentCompleted,
                     this, &SubscriptionWidget::confirmPaymentCompleted);
    QObject::connect(checkFailedPage_, &CheckFailedPage::retryRequested,
                     this, &SubscriptionWidget::retryChecking);
    QObject::connect(checkFailedPage_, &CheckFailedPage::backRequested,
                     this, &SubscriptionWidget::backToPaymentPending);
    QObject::connect(paymentPollingTimer_, &QTimer::timeout,
                     app_->subscriptionController(), &SubscriptionController::refresh);
    QObject::connect(paymentTimeoutTimer_, &QTimer::timeout,
                     this, &SubscriptionWidget::onPaymentTimeout);
    QObject::connect(app_->subscriptionController(),
                     &SubscriptionController::subscriptionInfoUpdated,
                     this, &SubscriptionWidget::updateSubscriptionState);
    updateSubscriptionState();
}

void SubscriptionWidget::startPurchase(QWidget* parent, SubscriptionUiSource source) {
    currentSource_ = source;
    beginPurchase();
    showAsModal(parent);
}

void SubscriptionWidget::showPurchasePrompt(QWidget* parent, SubscriptionUiSource source) {
    currentSource_ = source;
    stopPaymentPolling("purchase_prompt_requested");
    purchasePromptPage_->setSubscriptionType(
        app_->subscriptionController()->subscriptionType());
    showPage(purchasePromptPage_, "PurchasePrompt", "purchase_prompt_requested");
    showAsModal(parent);
}

void SubscriptionWidget::showAsModal(QWidget* parent) {
    QWidget* host = parent != nullptr ? parent->window() : nullptr;
    QScreen* targetScreen = nullptr;
    if (host != nullptr) {
        targetScreen = host->screen();
        if (targetScreen == nullptr && host->windowHandle() != nullptr) {
            targetScreen = host->windowHandle()->screen();
        }
    }
    if (targetScreen == nullptr) {
        targetScreen = QGuiApplication::primaryScreen();
    }

    winId();
    if (auto* window = windowHandle(); window != nullptr) {
        if (targetScreen != nullptr) {
            window->setScreen(targetScreen);
        }
        if (host != nullptr && host->windowHandle() != nullptr) {
            window->setTransientParent(host->windowHandle());
        }
    }

    const QSize popupSize = size().isEmpty() ? sizeHint() : size();
    QRect anchorRect;
    if (host != nullptr && host->isVisible() && !host->isMinimized()) {
        anchorRect = host->frameGeometry();
    } else if (targetScreen != nullptr) {
        anchorRect = targetScreen->availableGeometry();
    }

    QPoint targetPos(anchorRect.x() + (anchorRect.width() - popupSize.width()) / 2,
                     anchorRect.y() + (anchorRect.height() - popupSize.height()) / 2);
    if (targetScreen != nullptr) {
        const QRect bounds = targetScreen->availableGeometry();
        const int maxX = (std::max)(bounds.left(), bounds.right() - popupSize.width() + 1);
        const int maxY = (std::max)(bounds.top(), bounds.bottom() - popupSize.height() + 1);
        targetPos.setX(std::clamp(targetPos.x(), bounds.left(), maxX));
        targetPos.setY(std::clamp(targetPos.y(), bounds.top(), maxY));
    }

    move(targetPos);
    show();
    if (pos() != targetPos) {
        move(targetPos);
    }
    raise();
    activateWindow();
}

void SubscriptionWidget::beginPurchase() {
    reportSubscriptionUiAction(app_, SubscriptionUiAction::PurchaseClick,
                               currentSource_,
                               SubscriptionPurchaseIntent::Subscribe);
    app_->subscriptionController()->openPurchasePage();
    showPage(paymentPendingPage_, "PaymentPending", "purchase_requested");
    startPaymentPolling(kPaymentPendingTimeoutMs, "purchase_requested");
    emit purchaseRequested();
}

void SubscriptionWidget::confirmPaymentCompleted() {
    reportSubscriptionUiAction(app_, SubscriptionUiAction::PaymentCompletedClick,
                               currentSource_);
    showPage(checkingPage_, "Checking", "user_reported_payment_completed");
    startPaymentPolling(kPaymentCheckingTimeoutMs,
                        "user_reported_payment_completed");
    app_->subscriptionController()->refresh();
    emit paymentCompleted();
}

void SubscriptionWidget::retryChecking() {
    reportSubscriptionUiAction(app_, SubscriptionUiAction::CheckRetryClick,
                               currentSource_);
    showPage(checkingPage_, "Checking", "retry_requested");
    startPaymentPolling(kPaymentCheckingTimeoutMs, "retry_requested");
    app_->subscriptionController()->refresh();
}

void SubscriptionWidget::backToPaymentPending() {
    reportSubscriptionUiAction(app_, SubscriptionUiAction::CheckBackClick,
                               currentSource_);
    showPage(paymentPendingPage_, "PaymentPending", "back_requested");
    startPaymentPolling(kPaymentPendingTimeoutMs, "back_requested");
}

void SubscriptionWidget::showPage(QWidget* page,
                                  const char* pageName,
                                  const char* reason) {
    const char* previousPageName = currentPageLogName();
    if (stackLayout_->currentWidget() == page) {
        return;
    }

    stackLayout_->setCurrentWidget(page);
    LogInfo << "SubscriptionWidget: page transition from=" << previousPageName
            << " to=" << pageName << " reason=" << reason << logEnd;
}

const char* SubscriptionWidget::currentPageLogName() const {
    const QWidget* currentPage = stackLayout_->currentWidget();
    if (currentPage == purchasePromptPage_) {
        return "PurchasePrompt";
    }
    if (currentPage == paymentPendingPage_) {
        return "PaymentPending";
    }
    if (currentPage == checkingPage_) {
        return "Checking";
    }
    if (currentPage == checkFailedPage_) {
        return "CheckFailed";
    }

    return "None";
}

void SubscriptionWidget::startPaymentPolling(int timeoutMs, const char* reason) {
    paymentPollingTimer_->start();
    paymentTimeoutTimer_->start(timeoutMs);
    LogInfo << "SubscriptionWidget: payment polling started reason=" << reason
            << " intervalMs=" << paymentPollingTimer_->interval()
            << " timeoutMs=" << timeoutMs << logEnd;
}

void SubscriptionWidget::stopPaymentPolling(const char* reason) {
    const bool pollingWasActive = paymentPollingTimer_->isActive();
    const bool timeoutWasActive = paymentTimeoutTimer_->isActive();
    paymentPollingTimer_->stop();
    paymentTimeoutTimer_->stop();
    if (!pollingWasActive && !timeoutWasActive) {
        return;
    }

    LogInfo << "SubscriptionWidget: payment polling stopped reason=" << reason
            << " pollingWasActive=" << pollingWasActive
            << " timeoutWasActive=" << timeoutWasActive << logEnd;
}

void SubscriptionWidget::onPaymentTimeout() {
    if (stackLayout_->currentWidget() == checkingPage_) {
        stopPaymentPolling("checking_timeout");
        showPage(checkFailedPage_, "CheckFailed", "checking_timeout");
        return;
    }

    stopPaymentPolling("payment_pending_timeout");
}

void SubscriptionWidget::updateSubscriptionState() {
    const auto* controller = app_->subscriptionController();
    const SubscriptionType type = controller->subscriptionType();
    const bool paid = isPaidVip(type);
    LogInfo << "SubscriptionWidget: subscription state updated type="
            << subscriptionTypeLogName(type)
            << " paid=" << paid << logEnd;
    if (controller->uid().empty()) {
        stopPaymentPolling("logged_out");
        showPage(purchasePromptPage_, "PurchasePrompt", "logged_out");
        if (isVisible()) {
            hide();
        }
        return;
    }

    if (paid) {
        stopPaymentPolling("subscription_confirmed");
        showPage(purchasePromptPage_, "PurchasePrompt", "subscription_confirmed");
        if (isVisible()) {
            hide();
        }
        return;
    }

    purchasePromptPage_->setSubscriptionType(type);
}
