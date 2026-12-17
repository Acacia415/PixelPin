#include "ui/toolbar/toolbar_customizer_dialog.hpp"

#include <algorithm>

#include <QAbstractItemView>
#include <QApplication>
#include <QComboBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QSignalBlocker>
#include <QWheelEvent>

#include "ui/foundation/ui_theme_tokens.hpp"

namespace swooframe::ui {

namespace {

class SixDotDragHandle final : public QWidget {
public:
    explicit SixDotDragHandle(QWidget* parent) : QWidget(parent) {
        setObjectName(QStringLiteral("HandleIcon"));
        setFixedSize(20, 20);
        setCursor(Qt::SizeAllCursor);
    }

protected:
    void paintEvent(QPaintEvent* /*event*/) override {
        const auto tokens = resolveWidgetSurfaceTokens(this);
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);
        p.setPen(Qt::NoPen);
        p.setBrush(tokens.iconMuted);
        for (qreal gx : {7.0, 13.0}) {
            for (qreal gy : {5.0, 10.0, 15.0}) {
                p.drawEllipse(QPointF(gx, gy), 1.35, 1.35);
            }
        }
    }
};

class VisibilityCombo final : public QComboBox {
public:
    using QComboBox::QComboBox;

protected:
    void wheelEvent(QWheelEvent* event) override {
        if (view()->isVisible()) QComboBox::wheelEvent(event);
        else event->ignore();
    }
};

}  // namespace

CustomizerActionRow::CustomizerActionRow(
    const QString& action, ToolbarCustomizerDialog* dialogOwner, QWidget* parent)
    : QFrame(parent), action_(action) {
    setObjectName(QStringLiteral("ActionItemWidget_%1").arg(action_));
    setFrameShape(QFrame::NoFrame);
    setAutoFillBackground(false);
    auto* rowLayout = new QHBoxLayout(this);
    rowLayout->setContentsMargins(8, 4, 8, 4);
    rowLayout->setSpacing(8);

    rowLayout->addWidget(new SixDotDragHandle(this));

    iconLabel_ = new QLabel(this);
    iconLabel_->setFixedSize(24, 24);
    iconLabel_->setAlignment(Qt::AlignCenter);
    iconLabel_->setAutoFillBackground(false);
    refreshThemeVisuals();
    rowLayout->addWidget(iconLabel_);

    const CaptureFunctionSpec spec = findCaptureFunctionSpec(action_);
    auto* nameLabel = new QLabel(spec.label, this);
    nameLabel->setAutoFillBackground(false);
    rowLayout->addWidget(nameLabel, 1);

    upButton_ = new QPushButton(QStringLiteral("↑"), this);
    upButton_->setToolTip(QStringLiteral("上移"));
    upButton_->setFixedWidth(28);
    connect(upButton_, &QPushButton::clicked, dialogOwner, [dialogOwner, act = action_]() {
        dialogOwner->moveActionByDelta(act, -1);
    });
    rowLayout->addWidget(upButton_);

    downButton_ = new QPushButton(QStringLiteral("↓"), this);
    downButton_->setToolTip(QStringLiteral("下移"));
    downButton_->setFixedWidth(28);
    connect(downButton_, &QPushButton::clicked, dialogOwner, [dialogOwner, act = action_]() {
        dialogOwner->moveActionByDelta(act, 1);
    });
    rowLayout->addWidget(downButton_);

    combo_ = new VisibilityCombo(this);
    combo_->setObjectName(QStringLiteral("VisibilityCombo"));
    combo_->setSizeAdjustPolicy(QComboBox::AdjustToContents);
    combo_->setMaxVisibleItems(3);
    combo_->addItem(QStringLiteral("显示在主工具栏"), 0);
    combo_->addItem(QStringLiteral("放入更多功能"), 1);
    combo_->addItem(QStringLiteral("从工具栏隐藏"), 2);
    connect(combo_, &QComboBox::currentIndexChanged, dialogOwner, [this, dialogOwner](int) {
        dialogOwner->setActionVisibility(action_, combo_->currentData().toInt());
    });
    rowLayout->addWidget(combo_);
}

void CustomizerActionRow::syncEntry(int visibility, int index, int total) {
    const QSignalBlocker blocker(combo_);
    const int cIdx = combo_->findData(visibility);
    if (cIdx >= 0) combo_->setCurrentIndex(cIdx);
    upButton_->setEnabled(index > 0);
    downButton_->setEnabled(index + 1 < total);
}

void CustomizerActionRow::refreshThemeVisuals() {
    if (!iconLabel_) return;
    const auto* dlg = qobject_cast<const GlassDialog*>(window());
    const auto tokens = resolveWidgetSurfaceTokens(
        this, dlg ? dlg->explicitDark() : std::nullopt,
        dlg ? dlg->glassEffect() : QStringLiteral("liquid"),
        dlg ? dlg->glassAccentColor() : QColor{});
    iconLabel_->setPixmap(renderCaptureActionPixmap(action_, 20, true, tokens.iconPrimary));
}

void CustomizerActionRow::mousePressEvent(QMouseEvent* event) {
    if (event->button() == Qt::LeftButton) {
        pressGlobal_ = event->globalPosition().toPoint();
        hasPress_ = true;
        dragging_ = false;
        event->accept();
        return;
    }
    QFrame::mousePressEvent(event);
}

void CustomizerActionRow::mouseMoveEvent(QMouseEvent* event) {
    if (hasPress_ && event->buttons().testFlag(Qt::LeftButton)) {
        const QPoint gp = event->globalPosition().toPoint();
        if (!dragging_ && (gp - pressGlobal_).manhattanLength() >= std::max(4, QApplication::startDragDistance())) {
            dragging_ = true;
            emit dragStarted(this, gp);
        }
        if (dragging_) {
            emit dragMoved(this, gp);
        }
        event->accept();
        return;
    }
    QFrame::mouseMoveEvent(event);
}

void CustomizerActionRow::mouseReleaseEvent(QMouseEvent* event) {
    if (event->button() == Qt::LeftButton && hasPress_) {
        const bool wasDragging = dragging_;
        hasPress_ = false;
        dragging_ = false;
        if (wasDragging) emit dragFinished(this);
        event->accept();
        return;
    }
    QFrame::mouseReleaseEvent(event);
}

}  // namespace swooframe::ui
