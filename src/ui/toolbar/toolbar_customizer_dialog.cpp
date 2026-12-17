#include "ui/toolbar/toolbar_customizer_dialog.hpp"

#include <algorithm>
#include <map>

#include <QApplication>
#include <QComboBox>
#include <QEvent>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QScreen>
#include <QScrollArea>
#include <QScrollBar>
#include <QVBoxLayout>

#include "ui/foundation/glass_caption_bar.hpp"
#include "ui/foundation/ui_theme_tokens.hpp"

namespace swooframe::ui {

ToolbarCustomizerDialog::ToolbarCustomizerDialog(
    const QString& initialValue, QWidget* parent, const QString& effect, const QColor& accentColor,
    bool confirmChanges, std::optional<bool> dark)
    : GlassDialog(parent, effect, accentColor, dark),
      entries_(parseCaptureFunctionButtons(initialValue)) {
    setThemedCaption(true);
    setObjectName(QStringLiteral("EditButtonsDialog"));
    setWindowTitle(QStringLiteral("自定义截图工具栏"));
    setWindowFlag(Qt::WindowContextHelpButtonHint, false);
    setWindowFlag(Qt::WindowStaysOnTopHint, true);
    setMinimumWidth(490);

    auto* root = new QVBoxLayout();
    if (needsGlassCaption()) {
        captionBar_ = new GlassCaptionBar(this, false);
        enableGlassWindowFrame(captionBar_, false);
        auto* frame = new QVBoxLayout(this);
        frame->setContentsMargins(0, 0, 0, 0);
        frame->setSpacing(0);
        frame->addWidget(captionBar_);
        root->setContentsMargins(16, 10, 16, 14);
        frame->addLayout(root, 1);
    } else {
        setLayout(root);
        root->setContentsMargins(16, 16, 16, 14);
    }
    root->setSpacing(10);

    card_ = new GlassCard(this, effect, dark);
    card_->setObjectName(QStringLiteral("ActionItemsContainer"));
    auto* cardLayout = new QVBoxLayout(card_);
    cardLayout->setContentsMargins(8, 8, 8, 8);
    cardLayout->setSpacing(4);

    scrollArea_ = new QScrollArea(card_);
    scrollArea_->setFrameShape(QFrame::NoFrame);
    scrollArea_->setWidgetResizable(true);
    scrollArea_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scrollArea_->setAutoFillBackground(false);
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
    root->addWidget(card_);

    tipsLabel_ = new QLabel(QStringLiteral("拖动调整顺序。选择主工具栏、更多功能或隐藏。"), this);
    tipsLabel_->setAutoFillBackground(false);
    tipsLabel_->setStyleSheet(QStringLiteral("color: %1; font-size: 12px; background: transparent;")
                                  .arg(colorToCssRgba(resolveWidgetSurfaceTokens(this, explicitDark(), effect, accentColor).textSecondary)));
    root->addWidget(tipsLabel_);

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
    const auto tokens = resolveWidgetSurfaceTokens(this, explicitDark(), glassEffect(), glassAccentColor());
    row->setStyleSheet(QStringLiteral("QFrame#%1 { background-color: %2; border: 1px solid %3; border-radius: 6px; }")
                           .arg(row->objectName(), colorToCssRgba(tokens.selectedBg), colorToCssRgba(tokens.selectedBorder)));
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

void ToolbarCustomizerDialog::syncThemeVisuals() {
    if (card_) card_->setGlassAppearance(glassEffect(), explicitDark());
    if (captionBar_) captionBar_->syncTheme();
    const auto tokens = resolveWidgetSurfaceTokens(this, explicitDark(), glassEffect(), glassAccentColor());
    if (tipsLabel_) {
        tipsLabel_->setStyleSheet(QStringLiteral("color: %1; font-size: 12px; background: transparent;")
                                      .arg(colorToCssRgba(tokens.textSecondary)));
    }
    for (auto* row : rowWidgets_) row->refreshThemeVisuals();
}

void ToolbarCustomizerDialog::onGlassAppearanceChanged() {
    syncThemeVisuals();
}

void ToolbarCustomizerDialog::changeEvent(QEvent* event) {
    GlassDialog::changeEvent(event);
    if (!event) return;
    if (event->type() == QEvent::ApplicationPaletteChange || event->type() == QEvent::PaletteChange) {
        syncThemeVisuals();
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

}  // namespace swooframe::ui
