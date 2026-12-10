#include "settings_widgets.hpp"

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
#include <QToolButton>
#include <QVBoxLayout>
#include <QWindow>

#include "ui/foundation/dwm_glass_helper.hpp"
#include "ui/foundation/theme_manager.hpp"

namespace pixelpin::ui {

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
        if (dynamic_cast<SettingsFlagsCombo*>(field)) field->setFixedWidth(159);
        else if (qobject_cast<QComboBox*>(field) || qobject_cast<QLineEdit*>(field) ||
                 qobject_cast<QSpinBox*>(field)) field->setFixedWidth(200);
        else if (field->maximumWidth() == QWIDGETSIZE_MAX) field->setMaximumWidth(260);
        values->addWidget(field);
        values->addStretch();
        columns->addWidget(right, 1);
    }
    layout_->addWidget(row);
}

SettingsCheckBox::SettingsCheckBox(const QString& label, QWidget* parent) : QCheckBox(label, parent) {}
QSize SettingsCheckBox::sizeHint() const {
    return {fontMetrics().horizontalAdvance(text()) + 24, qMax(22, fontMetrics().height())};
}

void SettingsCheckBox::paintEvent(QPaintEvent*) {
    const auto theme = window()->property("effectiveDarkMode");
    const bool dark = theme.isValid() ? theme.toBool() : isEffectiveAppDark();
    const auto enabled = isEnabled();
    const QColor blue(enabled ? "#3388ff" : (dark ? "#3b5984" : "#b4cbee"));
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const qreal y = (height() - 15) / 2.0;
    p.setPen(QPen(isChecked() ? blue : QColor(dark ? "#5f6368" : "#c7c7c7"), 1));
    p.setBrush(isChecked() ? blue : QColor(dark ? "#2c2d31" : "white"));
    p.drawRoundedRect(QRectF(.5, y, 15, 15), 2, 2);
    if (isChecked()) {
        QPainterPath tick(QPointF(3.5, y + 7.5));
        tick.lineTo(6.5, y + 11);
        tick.lineTo(12, y + 4);
        p.setPen(QPen(Qt::white, 1.7, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.drawPath(tick);
    }
    if (hasFocus()) {
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(QColor("#3388ff"), 1, Qt::DotLine));
        p.drawRoundedRect(QRectF(0, y - 2, 18, 19), 3, 3);
    }
    p.setPen(QColor(dark ? (enabled ? "#e8eaed" : "#757980") : (enabled ? "#202020" : "#999999")));
    p.drawText(QRectF(24, 0, width() - 24, height()), Qt::AlignLeft | Qt::AlignVCenter, text());
}

SettingsFlagsCombo::SettingsFlagsCombo(const Choices& choices, int initial, QWidget* parent)
    : QComboBox(parent), list_(new QListWidget(this)) {
    setEditable(true);
    lineEdit()->setReadOnly(true);
    lineEdit()->installEventFilter(this);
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
    const auto text = selected.join(u';');
    lineEdit()->setText(text.size() > 16 ? text.left(16) + QStringLiteral("...") : text);
    lineEdit()->setCursorPosition(0);
    lineEdit()->setToolTip(text);
    setToolTip(text);
}

bool SettingsFlagsCombo::eventFilter(QObject* watched, QEvent* event) {
    if (watched == lineEdit() && event->type() == QEvent::MouseButtonRelease && !list_->window()->isVisible()) {
        showPopup();
        return true;
    }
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
    const int build = queryWindowsBuildNumber();
    return QGuiApplication::platformName() == QStringLiteral("windows") && build > 0 && build < 22000;
}

SettingsCaption::SettingsCaption(QWidget* window) : QWidget(window), window_(window) {
    setObjectName(QStringLiteral("settingsCaption"));
    setFixedHeight(34);
    auto* row = new QHBoxLayout(this);
    row->setContentsMargins(10, 0, 0, 0);
    row->setSpacing(0);
    auto* icon = new QLabel(this);
    icon->setAttribute(Qt::WA_TransparentForMouseEvents);
    auto setIcon = [this, icon](const QIcon& value) { icon->setPixmap(value.pixmap(QSize(16, 16), devicePixelRatioF())); };
    setIcon(window_->windowIcon());
    connect(window_, &QWidget::windowIconChanged, this, setIcon);
    row->addWidget(icon);
    row->addSpacing(7);
    auto* title = new QLabel(window_->windowTitle(), this);
    title->setAttribute(Qt::WA_TransparentForMouseEvents);
    connect(window_, &QWidget::windowTitleChanged, title, &QLabel::setText);
    row->addWidget(title);
    row->addStretch();

    const auto button = [this, row](const QString& title, QStyle::StandardPixmap icon) {
        auto* tool = new QToolButton(this);
        tool->setFixedSize(46, height());
        tool->setIconSize(QSize(12, 12));
        tool->setIcon(style()->standardIcon(icon));
        tool->setToolTip(title);
        tool->setAccessibleName(title);
        tool->setStyleSheet(QStringLiteral(
            "QToolButton { background:transparent; border:0; }"
            "QToolButton:hover, QToolButton:focus { background:rgba(120,128,140,45); }"));
        row->addWidget(tool);
        return tool;
    };
    auto* minimize = button(QStringLiteral("最小化"), QStyle::SP_TitleBarMinButton);
    maximize_ = button(QStringLiteral("最大化"), QStyle::SP_TitleBarMaxButton);
    auto* close = button(QStringLiteral("关闭"), QStyle::SP_TitleBarCloseButton);
    close->setStyleSheet(QStringLiteral(
        "QToolButton { background:transparent; border:0; }"
        "QToolButton:hover, QToolButton:focus { background:#e81123; }"));
    connect(minimize, &QToolButton::clicked, window_, &QWidget::showMinimized);
    connect(maximize_, &QToolButton::clicked, this, &SettingsCaption::toggleMaximize);
    connect(close, &QToolButton::clicked, window_, &QWidget::close);
}

void SettingsCaption::syncMaximizeButton() {
    const bool maximized = window_->isMaximized();
    const auto label = maximized ? QStringLiteral("还原") : QStringLiteral("最大化");
    maximize_->setIcon(style()->standardIcon(maximized ? QStyle::SP_TitleBarNormalButton : QStyle::SP_TitleBarMaxButton));
    maximize_->setToolTip(label);
    maximize_->setAccessibleName(label);
}

void SettingsCaption::toggleMaximize() {
    if (window_->isMaximized()) window_->showNormal();
    else window_->showMaximized();
}

void SettingsCaption::mousePressEvent(QMouseEvent* event) {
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
    QIcon icon;
    for (const auto mode : {QIcon::Normal, QIcon::Selected}) {
        QPixmap pixmap(48, 48);
        pixmap.setDevicePixelRatio(2.0);
        pixmap.fill(Qt::transparent);
        QPainter p(&pixmap);
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(QPen(QColor(mode == QIcon::Selected ? "#ffffff" : (dark ? "#d0d4dc" : "#555555")),
                      1.7, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        if (name == QStringLiteral("系统")) {
            for (const auto& knob : {QPoint(9, 6), QPoint(16, 12), QPoint(8, 18)}) {
                p.drawLine(3, knob.y(), 21, knob.y());
                p.setBrush(mode == QIcon::Selected ? accent : QColor(dark ? "#242528" : "white"));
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
            p.drawLine(QPointF(14, 7.5), QPointF(16.5, 10));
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
            p.drawLine(QPointF(12, 5.5), QPointF(12, 8.5));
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

}  // namespace pixelpin::ui
