#include "ui/overlay/selection_info_bar.hpp"

#include <algorithm>
#include <cmath>

#include <QButtonGroup>
#include <QHBoxLayout>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QPen>
#include <QRadioButton>
#include <QSignalBlocker>
#include <QVBoxLayout>

namespace swooframe::ui {

MeasurementOptions MeasurementOptions::fromSettings(const contracts::SettingsData& settings) {
    const QString u = QString::fromStdString(settings.information_unit).trimmed().toLower();
    return MeasurementOptions{
        u == QStringLiteral("dp") ? QStringLiteral("dp") : QStringLiteral("px"),
        settings.information_show_position,
        settings.information_show_unit};
}

double computeMeasurementScale(
    const contracts::PixelRect& rect, std::span<const contracts::DisplayGeometry> displays) noexcept {
    const contracts::PixelPoint center{
        static_cast<int32_t>((rect.x + rect.right() - 1) / 2),
        static_cast<int32_t>((rect.y + rect.bottom() - 1) / 2)};
    for (const auto& d : displays) {
        if (d.physical.contains(center)) return (std::isfinite(d.dpr) && d.dpr > 0.0) ? d.dpr : 1.0;
    }
    for (const auto& d : displays) {
        if (rect.intersection(d.physical).has_value()) return (std::isfinite(d.dpr) && d.dpr > 0.0) ? d.dpr : 1.0;
    }
    return 1.0;
}

QString formatMeasurementText(
    const contracts::PixelRect& rect, const MeasurementOptions& options,
    std::span<const contracts::DisplayGeometry> displays) {
    const double scale = (options.unit == QStringLiteral("dp")) ? computeMeasurementScale(rect, displays) : 1.0;
    auto disp = [scale](int32_t val) { return static_cast<int64_t>(std::floor(val / scale + 0.5)); };
    QString text = options.showPosition ? QStringLiteral("%1,%2  ").arg(disp(rect.x)).arg(disp(rect.y)) : QString{};
    text += QStringLiteral("%1 × %2 ").arg(disp(rect.width)).arg(disp(rect.height));
    if (options.showUnit) text += QStringLiteral(" %1").arg(options.unit);
    return text;
}

QRectF computeSelectionInfoPillGeometry(
    const contracts::PixelRect& selection, const contracts::DisplayGeometry& screenDisplay,
    const QSize& screenLogicalSize, const QString& text, const QFontMetricsF& fontMetrics) {
    const int sw = std::max(1, screenLogicalSize.width());
    const int sh = std::max(1, screenLogicalSize.height());
    const qreal pillW = std::min<qreal>(fontMetrics.horizontalAdvance(text) + 24.0, std::max(1, sw - 16));
    const auto tl = screenDisplay.physicalToLocal({selection.x, selection.y});
    const auto localSel = screenDisplay.localRect(selection);
    const qreal x = std::clamp(tl.x, 8.0, std::max(8.0, sw - pillW - 8.0));
    const qreal below = tl.y + localSel.height + 10.0;
    qreal y = (tl.y >= 50.0) ? (tl.y - 42.0) : ((below + 32.0 <= sh - 8.0) ? below : 8.0);
    y = std::clamp(y, 8.0, std::max(8.0, sh - 40.0));
    return QRectF(x, y, pillW, 32.0);
}

void paintSelectionInfoPill(QPainter& painter, const QRectF& pillRect, const QString& text, const QFont& font) {
    if (pillRect.isEmpty()) return;
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.setPen(Qt::NoPen);
    painter.setBrush(QColor(46, 46, 46, 225));
    painter.drawRoundedRect(pillRect, 16.0, 16.0);
    painter.setFont(font);
    painter.setPen(Qt::white);
    painter.drawText(pillRect.adjusted(12.0, 0.0, -12.0, 0.0), Qt::AlignCenter, text);
    painter.restore();
}

ToggleSwitchWidget::ToggleSwitchWidget(const QString& accessibleLabel, bool checked, QWidget* parent, bool compact)
    : QAbstractButton(parent), compact_(compact) {
    setCheckable(true);
    setChecked(checked);
    setAccessibleName(accessibleLabel);
    setCursor(Qt::PointingHandCursor);
    setFixedSize(sizeHint());
}

void ToggleSwitchWidget::paintEvent(QPaintEvent* /*event*/) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setPen(Qt::NoPen);
    if (compact_) {
        p.setBrush(QColor(isChecked() ? QStringLiteral("#3288ff") : QStringLiteral("#dddddd")));
        p.drawRoundedRect(0, 1, 32, 18, 9, 9);
        p.setBrush(Qt::white);
        p.drawEllipse(isChecked() ? 16 : 2, 3, 14, 14);
        return;
    }
    p.setBrush(isEnabled() ? (isChecked() ? QColor(QStringLiteral("#3288ff")) : QColor(QStringLiteral("#cccccc")))
                           : QColor(QStringLiteral("#e2e2e2")));
    p.drawRoundedRect(QRectF(rect()), 10.0, 10.0);
    p.setBrush(Qt::white);
    const qreal knobX = isChecked() ? (width() - 18.0) : 2.0;
    p.drawEllipse(QRectF(knobX, 2.0, 16.0, 16.0));
}

InformationOptionsPanel::InformationOptionsPanel(const MeasurementOptions& initial, QWidget* parent)
    : QWidget(parent) {
    setObjectName(QStringLiteral("informationOptions"));
    setAccessibleName(QStringLiteral("截图信息显示选项"));
    setFocusPolicy(Qt::NoFocus);
    setCursor(Qt::ArrowCursor);
    setFixedWidth(240);
    setAttribute(Qt::WA_StyledBackground, true);
    setStyleSheet(QStringLiteral(R"(
        #informationOptions {background:white; border:1px solid #d8d8d8; border-radius:7px;}
        #informationOptions QWidget {color:#272727; background:transparent; font-size:13px;}
        #informationOptions QRadioButton {spacing:5px;}
        #informationOptions QRadioButton::indicator {width:12px; height:12px; border:1px solid #bcbcbc; border-radius:7px; background:white;}
        #informationOptions QRadioButton::indicator:checked {background:#3288ff; border-color:#3288ff;}
        #informationOptions QLabel#scaleExplanation {color:#777; font-size:11px;}
    )"));

    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(12, 10, 12, 10);
    layout->setSpacing(8);

    unitSection_ = new QWidget(this);
    auto* section = new QVBoxLayout(unitSection_);
    section->setContentsMargins(0, 0, 0, 0);
    section->setSpacing(2);
    auto* units = new QHBoxLayout();
    pxButton_ = new QRadioButton(QStringLiteral("px"), unitSection_);
    dpButton_ = new QRadioButton(QStringLiteral("dp"), unitSection_);
    auto* group = new QButtonGroup(this);
    pxButton_->setAccessibleName(QStringLiteral("物理像素 px"));
    dpButton_->setAccessibleName(QStringLiteral("缩放后尺寸 dp"));
    for (auto* btn : {pxButton_, dpButton_}) {
        btn->setFocusPolicy(Qt::NoFocus);
        group->addButton(btn);
        units->addWidget(btn);
    }
    units->addStretch();
    section->addLayout(units);
    auto* desc = new QLabel(QStringLiteral("* dp = px（像素）÷ 屏幕缩放"), unitSection_);
    desc->setObjectName(QStringLiteral("scaleExplanation"));
    section->addWidget(desc);
    layout->addWidget(unitSection_);

    positionSwitch_ = new ToggleSwitchWidget(QStringLiteral("显示位置"), initial.showPosition, this);
    unitSwitch_ = new ToggleSwitchWidget(QStringLiteral("显示单位"), initial.showUnit, this);
    for (const auto& [title, sw] : {std::pair(QStringLiteral("位置"), positionSwitch_), std::pair(QStringLiteral("单位"), unitSwitch_)}) {
        sw->setFocusPolicy(Qt::NoFocus);
        auto* row = new QHBoxLayout();
        row->setSpacing(8);
        row->addWidget(new QLabel(title, this));
        row->addStretch();
        row->addWidget(sw);
        layout->addLayout(row);
    }

    options_ = MeasurementOptions{QStringLiteral("__init__"), false, false};
    setOptions(initial);

    connect(pxButton_, &QRadioButton::toggled, this, [this](bool on) { if (on) applyChange({QStringLiteral("px"), options_.showPosition, options_.showUnit}); });
    connect(dpButton_, &QRadioButton::toggled, this, [this](bool on) { if (on) applyChange({QStringLiteral("dp"), options_.showPosition, options_.showUnit}); });
    connect(positionSwitch_, &ToggleSwitchWidget::toggled, this, [this](bool on) { applyChange({options_.unit, on, options_.showUnit}); });
    connect(unitSwitch_, &ToggleSwitchWidget::toggled, this, [this](bool on) { applyChange({options_.unit, options_.showPosition, on}); });
    hide();
}

void InformationOptionsPanel::setOptions(const MeasurementOptions& options) {
    if (options == options_) return;
    options_ = options;
    const QSignalBlocker b1(pxButton_), b2(dpButton_), b3(positionSwitch_), b4(unitSwitch_);
    pxButton_->setChecked(options_.unit == QStringLiteral("px"));
    dpButton_->setChecked(options_.unit == QStringLiteral("dp"));
    positionSwitch_->setChecked(options_.showPosition);
    unitSwitch_->setChecked(options_.showUnit);
    unitSection_->setVisible(options_.showUnit);
    layout()->activate();
    adjustSize();
}

void InformationOptionsPanel::applyChange(const MeasurementOptions& candidate) {
    if (candidate != options_) {
        setOptions(candidate);
        emit optionsChanged(options_);
    }
}

void InformationOptionsPanel::mousePressEvent(QMouseEvent* event) {
    if (event->button() == Qt::RightButton) emit cancelCaptureRequested();
    event->accept();
}
void InformationOptionsPanel::mouseMoveEvent(QMouseEvent* event) { event->accept(); }
void InformationOptionsPanel::mouseReleaseEvent(QMouseEvent* event) { event->accept(); }
void InformationOptionsPanel::mouseDoubleClickEvent(QMouseEvent* event) { event->accept(); }

}  // namespace swooframe::ui
