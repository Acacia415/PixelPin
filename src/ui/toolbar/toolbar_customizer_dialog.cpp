#include "ui/toolbar/toolbar_customizer_dialog.hpp"

#include <algorithm>
#include <map>

#include <QAbstractItemView>
#include <QApplication>
#include <QComboBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QScreen>
#include <QScrollArea>
#include <QScrollBar>
#include <QSignalBlocker>
#include <QVBoxLayout>
#include <QWheelEvent>

namespace pixelpin::ui {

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
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(QStringLiteral("#8c939d")));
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
    auto* rowLayout = new QHBoxLayout(this);
    rowLayout->setContentsMargins(8, 4, 8, 4);
    rowLayout->setSpacing(8);

    rowLayout->addWidget(new SixDotDragHandle(this));

    auto* iconLabel = new QLabel(this);
    iconLabel->setFixedSize(24, 24);
    iconLabel->setAlignment(Qt::AlignCenter);
    iconLabel->setPixmap(renderCaptureActionPixmap(action_, 20, false));
    rowLayout->addWidget(iconLabel);

    const CaptureFunctionSpec spec = findCaptureFunctionSpec(action_);
    auto* nameLabel = new QLabel(spec.label, this);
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

ToolbarCustomizerDialog::ToolbarCustomizerDialog(
    const QString& initialValue, QWidget* parent, const QString& effect, const QColor& accentColor, bool confirmChanges)
    : GlassDialog(parent, effect, accentColor),
      entries_(parseCaptureFunctionButtons(initialValue)) {
    setThemedCaption(true);
    setObjectName(QStringLiteral("EditButtonsDialog"));
    setWindowTitle(QStringLiteral("自定义截图工具栏"));
    setWindowFlag(Qt::WindowStaysOnTopHint, true);
    setMinimumWidth(490);

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(16, 16, 16, 14);
    root->setSpacing(10);

    auto* card = new GlassCard(this, effect);
    card->setObjectName(QStringLiteral("ActionItemsContainer"));
    auto* cardLayout = new QVBoxLayout(card);
    cardLayout->setContentsMargins(8, 8, 8, 8);
    cardLayout->setSpacing(4);

    scrollArea_ = new QScrollArea(card);
    scrollArea_->setFrameShape(QFrame::NoFrame);
    scrollArea_->setWidgetResizable(true);
    scrollArea_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    // White-screen guard: force non-opaque viewport over translucent GlassDialog
    scrollArea_->setStyleSheet(QStringLiteral("QScrollArea, QScrollArea > QWidget, QScrollArea > QWidget > QWidget { background: transparent; }"));
    scrollArea_->viewport()->setAutoFillBackground(false);

    rowsHost_ = new QWidget(scrollArea_);
    rowsHost_->setAutoFillBackground(false);
    rowsLayout_ = new QVBoxLayout(rowsHost_);
    rowsLayout_->setContentsMargins(0, 0, 0, 0);
    rowsLayout_->setSpacing(4);
    scrollArea_->setWidget(rowsHost_);
    cardLayout->addWidget(scrollArea_);
    root->addWidget(card);

    auto* tips = new QLabel(QStringLiteral("拖动调整顺序。选择主工具栏、更多功能或隐藏。"), this);
    tips->setStyleSheet(QStringLiteral("color: #6b7280; font-size: 12px;"));
    root->addWidget(tips);

    auto* footer = new QHBoxLayout();
    footer->setContentsMargins(0, 4, 0, 0);
    footer->setSpacing(8);
    footer->addStretch(1);
    restoreButton_ = new QPushButton(QStringLiteral("恢复默认"), this);
    connect(restoreButton_, &QPushButton::clicked, this, &ToolbarCustomizerDialog::restoreDefaults);
    footer->addWidget(restoreButton_);
    if (confirmChanges) {
        auto* cancel = new QPushButton(QStringLiteral("取消"), this);
        cancel->setObjectName(QStringLiteral("cancelCaptureToolbarChanges"));
        connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
        footer->addWidget(cancel);
    }

    doneButton_ = new QPushButton(QStringLiteral("完成"), this);
    connect(doneButton_, &QPushButton::clicked, this, &QDialog::accept);
    footer->addWidget(doneButton_);
    root->addLayout(footer);

    for (const auto& [act, _] : entries_) {
        auto* row = new CustomizerActionRow(act, this, rowsHost_);
        connect(row, &CustomizerActionRow::dragStarted, this, &ToolbarCustomizerDialog::onRowDragStarted);
        connect(row, &CustomizerActionRow::dragMoved, this, &ToolbarCustomizerDialog::onRowDragMoved);
        connect(row, &CustomizerActionRow::dragFinished, this, &ToolbarCustomizerDialog::onRowDragFinished);
        rowWidgets_.push_back(row);
        rowsLayout_->addWidget(row);
    }
    syncRowOrderAndVisuals();
}

QString ToolbarCustomizerDialog::serializedValue() const {
    return formatCaptureFunctionButtons(entries_);
}

void ToolbarCustomizerDialog::setSerializedValue(const QString& raw) {
    const auto parsed = parseCaptureFunctionButtons(raw);
    if (parsed != entries_) {
        entries_ = parsed;
        syncRowOrderAndVisuals();
    }
}

void ToolbarCustomizerDialog::focusActionRow(const QString& action) {
    for (auto* row : rowWidgets_) {
        if (row->actionKey() == action) {
            scrollArea_->ensureWidgetVisible(row);
            row->visibilityCombo()->setFocus();
            break;
        }
    }
}

bool ToolbarCustomizerDialog::dragMoveAction(const QString& action, int targetIndex) {
    int idx = -1;
    for (std::size_t i = 0; i < entries_.size(); ++i) {
        if (entries_[i].first == action) { idx = static_cast<int>(i); break; }
    }
    if (idx < 0) return false;
    const int clamped = std::clamp(targetIndex, 0, static_cast<int>(entries_.size()) - 1);
    if (clamped == idx) return false;
    const auto item = entries_[static_cast<std::size_t>(idx)];
    entries_.erase(entries_.begin() + idx);
    entries_.insert(entries_.begin() + clamped, item);
    syncRowOrderAndVisuals();
    scrollArea_->ensureWidgetVisible(rowWidgets_[static_cast<std::size_t>(clamped)]);
    emit buttonsConfigChanged(serializedValue());
    return true;
}

bool ToolbarCustomizerDialog::moveActionByDelta(const QString& action, int delta) {
    if (delta == 0) return false;
    for (std::size_t i = 0; i < entries_.size(); ++i) {
        if (entries_[i].first == action) {
            return dragMoveAction(action, static_cast<int>(i) + delta);
        }
    }
    return false;
}

bool ToolbarCustomizerDialog::setActionVisibility(const QString& action, int visibility) {
    if (visibility < 0 || visibility > 2) return false;
    for (auto& [act, vis] : entries_) {
        if (act == action) {
            if (vis == visibility) return false;
            vis = visibility;
            restoreButton_->setEnabled(serializedValue() != QLatin1StringView(kDefaultCaptureFunctionButtons));
            emit buttonsConfigChanged(serializedValue());
            return true;
        }
    }
    return false;
}

void ToolbarCustomizerDialog::restoreDefaults() {
    const auto def = parseCaptureFunctionButtons(QLatin1StringView(kDefaultCaptureFunctionButtons));
    if (entries_ != def) {
        entries_ = def;
        syncRowOrderAndVisuals();
        emit buttonsConfigChanged(serializedValue());
    }
}

void ToolbarCustomizerDialog::cleanupDragHighlight() {
    if (draggedRow_) draggedRow_->setStyleSheet(QString{});
    draggedRow_ = nullptr;
    dragOriginIndex_ = -1;
    dragPlaceholderIndex_ = -1;
}

void ToolbarCustomizerDialog::onRowDragStarted(CustomizerActionRow* row, const QPoint& /*globalPos*/) {
    const auto it = std::find(rowWidgets_.begin(), rowWidgets_.end(), row);
    if (it == rowWidgets_.end()) return;
    cleanupDragHighlight();
    const int idx = static_cast<int>(std::distance(rowWidgets_.begin(), it));
    draggedRow_ = row;
    dragOriginIndex_ = idx;
    dragPlaceholderIndex_ = idx;
    row->setStyleSheet(QStringLiteral("QFrame#%1 { background-color: rgba(0, 120, 215, 0.3); border-radius: 4px; }").arg(row->objectName()));
}

void ToolbarCustomizerDialog::onRowDragMoved(CustomizerActionRow* row, const QPoint& globalPos) {
    if (row != draggedRow_) return;
    const int localY = rowsHost_->mapFromGlobal(globalPos).y();
    std::vector<CustomizerActionRow*> others;
    for (auto* w : rowWidgets_) if (w != row) others.push_back(w);
    int insertIdx = static_cast<int>(others.size());
    for (std::size_t i = 0; i < others.size(); ++i) {
        if (localY < others[i]->geometry().center().y()) {
            insertIdx = static_cast<int>(i);
            break;
        }
    }
    if (insertIdx != dragPlaceholderIndex_) {
        dragPlaceholderIndex_ = insertIdx;
        rowsLayout_->removeWidget(row);
        rowsLayout_->insertWidget(insertIdx, row);
        rowsLayout_->activate();
    }
}

void ToolbarCustomizerDialog::onRowDragFinished(CustomizerActionRow* row) {
    if (row != draggedRow_) return;
    const int target = dragPlaceholderIndex_;
    const int origin = dragOriginIndex_;
    const QString act = row->actionKey();
    if (target >= 0 && target != origin) {
        dragMoveAction(act, target);
    } else {
        syncRowOrderAndVisuals();
    }
}

void ToolbarCustomizerDialog::closeEvent(QCloseEvent* event) {
    syncRowOrderAndVisuals();
    GlassDialog::closeEvent(event);
}

void ToolbarCustomizerDialog::syncRowOrderAndVisuals() {
    cleanupDragHighlight();
    std::map<QString, CustomizerActionRow*> byKey;
    for (auto* r : rowWidgets_) byKey[r->actionKey()] = r;

    rowWidgets_.clear();
    const int total = static_cast<int>(entries_.size());
    for (int i = 0; i < total; ++i) {
        auto* row = byKey[entries_[static_cast<std::size_t>(i)].first];
        rowWidgets_.push_back(row);
        if (rowsLayout_->indexOf(row) != i) {
            rowsLayout_->removeWidget(row);
            rowsLayout_->insertWidget(i, row);
        }
        row->syncEntry(entries_[static_cast<std::size_t>(i)].second, i, total);
    }
    restoreButton_->setEnabled(serializedValue() != QLatin1StringView(kDefaultCaptureFunctionButtons));

    int maxRowW = 420;
    for (auto* r : rowWidgets_) maxRowW = std::max(maxRowW, r->minimumSizeHint().width());
    const int width = maxRowW + scrollArea_->verticalScrollBar()->sizeHint().width() + 8;
    const QScreen* sc = screen() ? screen() : QApplication::primaryScreen();
    const int screenH = sc ? sc->availableGeometry().height() : 800;
    const int heightLimit = std::max(160, screenH - 160);
    const int height = std::max(140, std::min(heightLimit, rowsLayout_->sizeHint().height()));
    scrollArea_->setMinimumWidth(width);
    scrollArea_->setFixedHeight(height);
    adjustSize();
}

}  // namespace pixelpin::ui
