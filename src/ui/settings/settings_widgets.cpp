#include "settings_widgets.hpp"

#include <algorithm>
#include <cmath>

#include <QApplication>
#include <QCursor>
#include <QFrame>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QStyle>
#include <QStylePainter>
#include <QToolButton>
#include <QVBoxLayout>
#include <QWindow>

#include "ui/foundation/dwm_glass_helper.hpp"
#include "ui/foundation/glass_caption_bar.hpp"
#include "ui/foundation/theme_manager.hpp"
#include "ui/foundation/ui_theme_tokens.hpp"

namespace swooframe::ui {

void fitSettingsChoice(QComboBox* choice) {
    const auto metrics = choice->fontMetrics();
    const bool standalone = choice->property("settingsLabel").isValid();
    if (auto* flags = dynamic_cast<SettingsFlagsCombo*>(choice)) {
        if (standalone)
            flags->setFixedWidth(std::clamp(metrics.horizontalAdvance(flags->toolTip()) + 46, 200, 300));
        return;
    }
    int longest = 0;
    for (int i = 0; i < choice->count(); ++i)
        longest = std::max(longest, metrics.horizontalAdvance(choice->itemText(i)));
    QStyleOptionComboBox option;
    option.initFrom(choice);
    option.editable = choice->isEditable();
    const auto field = choice->style()->subControlRect(QStyle::CC_ComboBox, &option,
                                                        QStyle::SC_ComboBoxEditField, choice);
    const int wanted = longest + choice->width() - field.width() + 6;
    if (standalone) {
        choice->setFixedWidth(std::clamp(wanted, 200, 340));
    } else if (wanted > choice->minimumWidth() && choice->objectName() != QStringLiteral("imageFormatPicker")) {
        choice->setMinimumWidth(std::min(wanted, 320));
    }
    if (wanted > choice->maximumWidth()) {
        choice->view()->setMinimumWidth(std::min(wanted + 20, 600));
        for (int i = 0; i < choice->count(); ++i) {
            if (!choice->itemData(i, Qt::ToolTipRole).isValid())
                choice->setItemData(i, choice->itemText(i), Qt::ToolTipRole);
        }
    }
}

SettingsRows::SettingsRows(QWidget* parent, bool inset)
    : QWidget(parent), layout_(new QVBoxLayout(this)) {
    const int margin = inset ? 12 : 0;
    layout_->setContentsMargins(margin, margin, margin, margin);
    layout_->setSpacing(0);
}

void SettingsRows::addRow(QWidget* field) { add({}, field); }
void SettingsRows::addRow(const QString& label, QWidget* field) { add(label, field); }

void SettingsRows::setRowVisible(QWidget* field, bool visible) {
    if (auto* row = field->property("settingsRow").value<QWidget*>()) row->setVisible(visible);
    if (auto* separator = field->property("settingsDivider").value<QWidget*>()) separator->setVisible(visible);
}

void SettingsRows::add(const QString& label, QWidget* field) {
    if (layout_->count()) {
        auto* separator = new QFrame(this);
        separator->setObjectName(QStringLiteral("settingsSeparator"));
        separator->setFixedHeight(1);
        layout_->addWidget(separator);
        field->setProperty("settingsDivider", QVariant::fromValue<QWidget*>(separator));
    }
    auto* row = new QWidget(this);
    field->setProperty("settingsRow", QVariant::fromValue(row));
    row->setMinimumHeight(46);
    auto* columns = new QHBoxLayout(row);
    columns->setContentsMargins(8, 8, 8, 8);
    columns->setSpacing(14);
    if (label.isNull()) {
        if (dynamic_cast<SettingsRows*>(field)) columns->setContentsMargins(0, 0, 0, 0);
        columns->addWidget(field);
    } else {
        auto* title = new QLabel(label, row);
        title->setWordWrap(true);
        field->setProperty("settingsLabel", QVariant::fromValue<QWidget*>(title));
        columns->addWidget(title, 1);
        auto* right = new QWidget(row);
        auto* values = new QHBoxLayout(right);
        values->setContentsMargins(0, 0, 0, 0);
        field->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
        if (qobject_cast<QComboBox*>(field) || qobject_cast<QLineEdit*>(field) ||
            qobject_cast<QSpinBox*>(field)) field->setFixedWidth(200);
        else if (field->maximumWidth() == QWIDGETSIZE_MAX) field->setMaximumWidth(260);
        values->addWidget(field);
        values->addStretch();
        columns->addWidget(right, 1);
    }
    layout_->addWidget(row);
}

SettingsFlagsCombo::SettingsFlagsCombo(const Choices& choices, int initial, QWidget* parent)
    : QComboBox(parent), list_(new QListWidget(this)) {
    setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    list_->setFrameShape(QFrame::NoFrame);
    list_->installEventFilter(this);
    for (const auto& [label, flag] : choices) {
        auto* item = new QListWidgetItem(list_);
        auto* check = new SettingsCheckBox(label);
        item->setSizeHint(check->sizeHint() + QSize(12, 8));
        list_->setItemWidget(item, check);
        checks_.emplace_back(check, flag);
        connect(check, &QCheckBox::toggled, this, [this]() {
            refreshText();
            if (valueChanged) valueChanged(value());
        });
    }
    setModel(list_->model());
    setView(list_);
    connect(this, &QComboBox::activated, this, [this](int i) {
        if (i >= 0 && i < int(checks_.size())) checks_[i].first->toggle();
    });
    connect(this, &QComboBox::currentIndexChanged, this, [this]() { refreshText(); });
    setValue(initial);
}

int SettingsFlagsCombo::value() const {
    int mask = 0;
    for (const auto& [check, flag] : checks_) if (check->isChecked()) mask |= flag;
    return mask;
}

void SettingsFlagsCombo::setValue(int value) {
    for (const auto& [check, flag] : checks_) {
        const QSignalBlocker blocker(check);
        check->setChecked((value & flag) != 0);
    }
    refreshText();
}

void SettingsFlagsCombo::refreshText() {
    QStringList selected;
    for (const auto& [check, flag] : checks_) {
        if (check->isChecked()) selected.push_back(check->text());
    }
    summary_ = selected.join(u';');
    setToolTip(summary_);
    setAccessibleDescription(summary_);
    if (isVisible()) fitSettingsChoice(this);
    fitSummary();
}

void SettingsFlagsCombo::fitSummary() {
    const auto rows = fontMetrics().boundingRect(QRect(0, 0, std::max(1, width() - 42), 4096),
        Qt::TextWrapAnywhere | Qt::AlignLeft, summary_);
    setMinimumHeight(std::max(fontMetrics().height(), rows.height()) + 12);
    update();
}

void SettingsFlagsCombo::resizeEvent(QResizeEvent* event) {
    QComboBox::resizeEvent(event);
    fitSummary();
}

void SettingsFlagsCombo::changeEvent(QEvent* event) {
    QComboBox::changeEvent(event);
    if (isVisible() && (event->type() == QEvent::FontChange || event->type() == QEvent::StyleChange)) fitSummary();
}

void SettingsFlagsCombo::showEvent(QShowEvent* event) {
    QComboBox::showEvent(event);
    fitSummary();
}

void SettingsFlagsCombo::paintEvent(QPaintEvent*) {
    const auto tokens = resolveWidgetSurfaceTokens(this);
    QStylePainter painter(this);
    QStyleOptionComboBox option;
    initStyleOption(&option);
    painter.drawComplexControl(QStyle::CC_ComboBox, option);
    const QRect textRect = rect().adjusted(10, 3, -32, -3);
    painter.setPen(isEnabled() ? tokens.textPrimary : tokens.textDisabled);
    painter.drawText(textRect, Qt::AlignLeft | Qt::AlignVCenter | Qt::TextWrapAnywhere, summary_);
}

bool SettingsFlagsCombo::eventFilter(QObject* watched, QEvent* event) {
    if (watched == list_ && event->type() == QEvent::KeyPress) {
        const auto key = static_cast<QKeyEvent*>(event)->key();
        if (key == Qt::Key_Escape) { QComboBox::hidePopup(); return true; }
        if (key == Qt::Key_Space) {
            const int row = list_->currentRow();
            if (row >= 0 && row < int(checks_.size())) checks_[row].first->toggle();
            return true;
        }
    }
    return QComboBox::eventFilter(watched, event);
}

void SettingsFlagsCombo::hideEvent(QHideEvent* event) {
    QComboBox::hidePopup();
    QComboBox::hideEvent(event);
}

void SettingsFlagsCombo::hidePopup() {
    const auto* popup = list_->window();
    if (!popup->isVisible() || !popup->geometry().contains(QCursor::pos())) QComboBox::hidePopup();
}

void SettingsFlagsCombo::wheelEvent(QWheelEvent* event) { event->ignore(); }

bool needsSettingsCaption() noexcept {
    return needsGlassCaption();
}

int SettingsCaption::resizeBorder(qreal dpr) noexcept {
    return glassCaptionResizeBorder(dpr);
}

SettingsCaption::SettingsCaption(QWidget* window) : QWidget(window), window_(window) {
    setObjectName(QStringLiteral("settingsCaption"));
    setFixedHeight(34);
    setAutoFillBackground(false);
    auto* row = new QHBoxLayout(this);
    row->setContentsMargins(10, 0, 0, 0);
    row->setSpacing(0);
    auto* icon = new QLabel(this);
    icon->setAttribute(Qt::WA_TransparentForMouseEvents);
    icon->setStyleSheet(QStringLiteral("background:transparent;"));
    auto setIcon = [this, icon](const QIcon& value) {
        const QIcon effective = value.isNull() ? QApplication::windowIcon() : value;
        icon->setPixmap(effective.pixmap(QSize(16, 16), devicePixelRatioF()));
    };
    setIcon(window_->windowIcon());
    connect(window_, &QWidget::windowIconChanged, this, setIcon);
    row->addWidget(icon);
    row->addSpacing(7);
    auto* title = new QLabel(window_->windowTitle(), this);
    title->setAttribute(Qt::WA_TransparentForMouseEvents);
    title->setStyleSheet(QStringLiteral("background:transparent; font-size:13px;"));
    connect(window_, &QWidget::windowTitleChanged, title, &QLabel::setText);
    row->addWidget(title);
    row->addStretch();

    const auto button = [this, row](const QString& label) {
        auto* tool = new QToolButton(this);
        tool->setFixedSize(46, height());
        tool->setIconSize(QSize(12, 12));
        tool->setFocusPolicy(Qt::NoFocus);
        tool->setToolTip(label);
        tool->setAccessibleName(label);
        tool->setStyleSheet(QStringLiteral(
            "QToolButton { background:transparent; border:0; }"
            "QToolButton:hover, QToolButton:focus { background:rgba(120,128,140,45); }"));
        row->addWidget(tool);
        return tool;
    };
    minimize_ = button(QStringLiteral("最小化"));
    maximize_ = button(QStringLiteral("最大化"));
    close_ = button(QStringLiteral("关闭"));
    connect(minimize_, &QToolButton::clicked, window_, &QWidget::showMinimized);
    connect(maximize_, &QToolButton::clicked, this, &SettingsCaption::toggleMaximize);
    connect(close_, &QToolButton::clicked, window_, &QWidget::close);
    syncTheme();
}

void SettingsCaption::syncMaximizeButton() {
    const bool maximized = window_->isMaximized();
    const auto label = maximized ? QStringLiteral("还原") : QStringLiteral("最大化");
    const auto tokens = resolveWidgetSurfaceTokens(this);
    maximize_->setIcon(buildGlassCaptionIcon(maximized ? QStringLiteral("restore") : QStringLiteral("max"), tokens.iconPrimary));
    maximize_->setToolTip(label);
    maximize_->setAccessibleName(label);
}

void SettingsCaption::syncTheme() {
    const auto tokens = resolveWidgetSurfaceTokens(this);
    minimize_->setIcon(buildGlassCaptionIcon(QStringLiteral("min"), tokens.iconPrimary));
    close_->setIcon(buildGlassCaptionIcon(QStringLiteral("close"), tokens.iconPrimary));
    syncMaximizeButton();
}

void SettingsCaption::changeEvent(QEvent* event) {
    QWidget::changeEvent(event);
    if (event && (event->type() == QEvent::ApplicationPaletteChange || event->type() == QEvent::PaletteChange)) {
        syncTheme();
    }
}

void SettingsCaption::toggleMaximize() {
    if (window_->isMaximized()) window_->showNormal();
    else window_->showMaximized();
}

void SettingsCaption::mousePressEvent(QMouseEvent* event) {
    if (event->button() == Qt::RightButton) {
        showNativeWindowSystemMenu(window_, event->globalPosition().toPoint());
        event->accept();
        return;
    }
    auto* handle = window_->windowHandle();
    if (event->button() == Qt::LeftButton && handle && handle->startSystemMove()) event->accept();
    else QWidget::mousePressEvent(event);
}

void SettingsCaption::mouseDoubleClickEvent(QMouseEvent* event) {
    if (event->button() == Qt::LeftButton) {
        toggleMaximize();
        event->accept();
    } else QWidget::mouseDoubleClickEvent(event);
}

QIcon settingsNavigationIcon(const QString& name, const QColor& accent, bool dark) {
    const auto tokens = deriveSurfaceTokens(accent, dark, true);
    QIcon icon;
    for (const auto mode : {QIcon::Normal, QIcon::Selected}) {
        QPixmap pixmap(48, 48);
        pixmap.setDevicePixelRatio(2.0);
        pixmap.fill(Qt::transparent);
        QPainter p(&pixmap);
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(QPen(mode == QIcon::Selected ? tokens.navSelectedFg : tokens.iconPrimary,
                      1.7, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        if (name == QStringLiteral("系统")) {
            for (const auto& knob : {QPoint(9, 6), QPoint(16, 12), QPoint(8, 18)}) {
                p.drawLine(3, knob.y(), 21, knob.y());
                p.setBrush(mode == QIcon::Selected ? tokens.navSelectedBg : tokens.sidebarBg);
                p.drawEllipse(QPointF(knob), 2, 2);
            }
        } else if (name == QStringLiteral("外观")) {
            p.drawEllipse(QRectF(3, 3, 18, 18));
            for (const auto& dot : {QPointF(8, 7), QPointF(15, 7), QPointF(6, 13)}) p.drawEllipse(dot, 1, 1);
            p.drawLine(17, 14, 13, 19);
        } else if (name == QStringLiteral("截图")) {
            for (int x : {4, 20}) for (int y : {4, 20}) {
                p.drawLine(x, y, x + (x == 4 ? 5 : -5), y);
                p.drawLine(x, y, x, y + (y == 4 ? 5 : -5));
            }
        } else if (name == QStringLiteral("标注")) {
            QPainterPath pencil(QPointF(5, 19));
            for (const auto& point : {QPointF(8.5, 18), QPointF(18.5, 8), QPointF(16, 5.5), QPointF(6, 15.5)}) pencil.lineTo(point);
            pencil.closeSubpath();
            p.drawPath(pencil);
            p.drawLine(14, 7, 16, 10);
        } else if (name == QStringLiteral("贴图")) {
            QPainterPath pin(QPointF(8, 4));
            for (const auto& point : {QPointF(16, 4), QPointF(15, 7), QPointF(15, 12), QPointF(18, 15),
                                      QPointF(6, 15), QPointF(9, 12), QPointF(9, 7), QPointF(8, 4)}) pin.lineTo(point);
            p.drawPath(pin);
            p.drawLine(12, 15, 12, 22);
        } else if (name == QStringLiteral("保存")) {
            p.drawLine(12, 3, 12, 17);
            p.drawLine(7, 12, 12, 17);
            p.drawLine(17, 12, 12, 17);
            p.drawLine(4, 21, 20, 21);
        } else if (name == QStringLiteral("鼠标")) {
            p.drawRoundedRect(QRectF(6, 3, 12, 18), 6, 6);
            p.drawLine(6, 10, 18, 10);
            p.drawLine(12, 5, 12, 8);
        } else {
            p.drawRoundedRect(QRectF(2, 5, 20, 14), 2, 2);
            for (int y : {9, 12}) for (int x : {6, 10, 14, 18}) p.drawPoint(x, y);
            p.drawLine(7, 16, 17, 16);
        }
        p.end();
        icon.addPixmap(pixmap, mode);
    }
    return icon;
}

}  // namespace swooframe::ui
