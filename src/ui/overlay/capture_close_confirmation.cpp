#include "ui/overlay/capture_session.hpp"

#include <algorithm>

#include <QCheckBox>
#include <QDialog>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QPushButton>
#include <QVBoxLayout>

#include "swooframe/contracts/i_settings_store.hpp"
#include "ui/overlay/overlay_screen_widget.hpp"

namespace swooframe::ui {
namespace {

class CaptureCloseDialog final : public QDialog {
public:
    explicit CaptureCloseDialog(QWidget* parent)
        : QDialog(parent, Qt::Dialog | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint) {
        setObjectName(QStringLiteral("closeConfirmDialog"));
        setWindowTitle(QStringLiteral("关闭确认"));
        setAttribute(Qt::WA_DeleteOnClose);
        setFixedWidth(320);
        setStyleSheet(QStringLiteral(
            "#closeConfirmDialog {background:white; border:1px solid #d5d5d5; border-radius:8px;}"
            "#closeConfirmDialog QWidget {color:#272727; background:transparent; font-size:13px;}"
            "#closeConfirmDialog QPushButton {background:white; color:#333; border:1px solid #e2e2e2;"
            "border-radius:5px; padding:4px 14px; min-height:20px;}"
            "#closeConfirmDialog QPushButton:hover {background:#f0f5ff; border-color:#3288ff;}"
            "#closeConfirmDialog QPushButton#applySelection {background:#3288ff; color:white; "
            "border-color:#3288ff; padding:4px 20px;}"
            "#closeConfirmDialog QPushButton#applySelection:hover {background:#2678eb; border-color:#2678eb;}"
            "#closeConfirmDialog QPushButton#closeEditor {border:0; padding:0; min-height:24px;}"));
        auto* layout = new QVBoxLayout(this);
        layout->setContentsMargins(16, 12, 16, 14);
        layout->setSpacing(12);

        auto* header = new QHBoxLayout;
        header->addSpacing(24);
        header->addWidget(new QLabel(QStringLiteral("关闭确认"), this), 1, Qt::AlignCenter);
        auto* close = new QPushButton(QStringLiteral("×"), this);
        close->setObjectName(QStringLiteral("closeEditor"));
        close->setFixedWidth(24);
        close->setAutoDefault(false);
        connect(close, &QPushButton::clicked, this, &QDialog::reject);
        header->addWidget(close);
        layout->addLayout(header);
        auto* message = new QLabel(QStringLiteral("确认退出截图吗？"), this);
        message->setWordWrap(true);
        layout->addWidget(message);

        auto* footer = new QHBoxLayout;
        dontAsk = new QCheckBox(QStringLiteral("不再提示"), this);
        dontAsk->setObjectName(QStringLiteral("noCaptureCloseConfirmation"));
        footer->addWidget(dontAsk);
        footer->addStretch();
        auto* no = new QPushButton(QStringLiteral("否"), this);
        no->setObjectName(QStringLiteral("cancelCaptureClose"));
        no->setAutoDefault(false);
        yes = new QPushButton(QStringLiteral("是"), this);
        yes->setObjectName(QStringLiteral("applySelection"));
        yes->setDefault(true);
        footer->addWidget(no);
        footer->addWidget(yes);
        connect(no, &QPushButton::clicked, this, &QDialog::reject);
        connect(yes, &QPushButton::clicked, this, &QDialog::accept);
        layout->addLayout(footer);
    }

    QCheckBox* dontAsk = nullptr;
    QPushButton* yes = nullptr;

protected:
    void keyPressEvent(QKeyEvent* event) override {
        if (event->isAutoRepeat() && (event->key() == Qt::Key_Escape || event->key() == Qt::Key_Enter ||
                                      event->key() == Qt::Key_Return)) {
            event->accept();
            return;
        }
        QDialog::keyPressEvent(event);
    }
};

}  // namespace

void CaptureSession::requestCloseByKey() {
    if (!active_ || isModalOpen() || (closeConfirmCooldown_.isValid() && closeConfirmCooldown_.elapsed() < 200)) return;
    if (!settings_.capture_confirm_close_by_key) {
        cancel();
        return;
    }
    if (selection_) canvasBridge_.commitInlineTextEditor(*selection_);
    if (dragging_) setSelection(originalSelection_);
    dragging_ = shiftTapArmed_ = shiftDown_ = altDown_ = spaceDown_ = spacePanned_ = false;

    auto* owner = selection_ ? informationOwner(*selection_) : nullptr;
    for (auto& overlay : windows_) {
        overlay->infoOptionsPanel()->hide();
        if (!owner && overlay->displayGeometry().physical.contains(cursor_)) owner = overlay.get();
    }
    if (!owner && !windows_.empty()) owner = windows_.front().get();
    const QPointer<OverlayScreenWidget> host(owner);
    auto* dialog = new CaptureCloseDialog(owner);
    closeConfirmDialog_ = dialog;
    refreshAllOverlays();
    dialog->adjustSize();
    if (host) {
        const auto area = host->geometry();
        auto center = area.center();
        if (selection_) {
            if (const auto clipped = selection_->intersection(host->displayGeometry().physical)) {
                const auto local = host->displayGeometry().localRect(*clipped);
                center = area.topLeft() + QPoint(qRound(local.x + local.width / 2), qRound(local.y + local.height / 2));
            }
        }
        const auto fit = [](int wanted, int low, int high) { return std::clamp(wanted, low, std::max(low, high)); };
        dialog->move(fit(center.x() - dialog->width() / 2, area.left() + 8, area.right() - dialog->width() - 7),
                     fit(center.y() - dialog->height() / 2, area.top() + 8, area.bottom() - dialog->height() - 7));
    }
    const auto grabber = qobject_cast<OverlayScreenWidget*>(QWidget::keyboardGrabber());
    if (grabber) grabber->releaseKeyboard();
    connect(dialog, &QDialog::finished, this, [this, dialog, host, grabber = QPointer<OverlayScreenWidget>(grabber)](int result) {
        if (closeConfirmDialog_ != dialog) return;
        closeConfirmDialog_.clear();
        closeConfirmCooldown_.start();
        if (!active_) return;
        if (result == QDialog::Accepted) {
            if (dialog->dontAsk->isChecked()) {
                settings_.capture_confirm_close_by_key = false;
                if (settingsStore_) {
                    auto current = settingsStore_->current();
                    current.capture_confirm_close_by_key = false;
                    emit confirmCloseChanged(settingsStore_->save(current).ok);
                }
            }
            cancel();
        } else {
            refreshAllOverlays();
            if (host) { host->activateWindow(); host->setFocus(); }
            if (grabber) grabber->grabKeyboard();
        }
    });
    dialog->open();
    dialog->yes->setFocus();
}

}  // namespace swooframe::ui
