#include "ui/overlay/selection_info_bar.hpp"

#include <algorithm>
#include <cmath>

#include <QButtonGroup>
#include <QFrame>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QPen>
#include <QPixmap>
#include <QPushButton>
#include <QRadioButton>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QVBoxLayout>

#include "ui/foundation/theme_manager.hpp"
#include "ui/overlay/selection_rect_controller.hpp"

namespace pixelpin::ui {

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

ToggleSwitchWidget::ToggleSwitchWidget(const QString& accessibleLabel, bool checked, QWidget* parent)
    : QAbstractButton(parent) {
    setCheckable(true);
    setChecked(checked);
    setAccessibleName(accessibleLabel);
    setCursor(Qt::PointingHandCursor);
    setFixedSize(38, 20);
}

void ToggleSwitchWidget::paintEvent(QPaintEvent* /*event*/) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setPen(Qt::NoPen);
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

SelectionCoordinateDialog::SelectionCoordinateDialog(
    const contracts::PixelRect& initialSelection, const contracts::PixelRect& desktopBounds,
    QWidget* parent, std::optional<double> lockedAspectRatio,
    std::optional<contracts::PixelRect> lastSelection)
    : QDialog(parent, Qt::Dialog | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint),
      original_(initialSelection),
      bounds_(desktopBounds),
      lastSelection_(lastSelection) {
    ensureFoundationIconsInitialized();
    const bool initialLocked = lockedAspectRatio.has_value() && *lockedAspectRatio > 0.0;
    ratioW_ = initialLocked ? *lockedAspectRatio : std::max<int32_t>(1, initialSelection.width);
    ratioH_ = initialLocked ? 1.0 : std::max<int32_t>(1, initialSelection.height);

    setObjectName(QStringLiteral("selectionEditor"));
    setWindowTitle(QStringLiteral("自定义截图"));
    setFixedWidth(380);
    setStyleSheet(QStringLiteral(R"(
        QDialog#selectionEditor {background:white; border:1px solid #d8d8d8; border-radius:10px;}
        #selectionEditor QWidget {color:#272727; font-size:13px;}
        #selectionEditor QSpinBox {background:white; border:1px solid #dedede; border-radius:4px; padding:2px 18px 2px 6px; min-height:20px; color:#333;}
        #selectionEditor QSpinBox:disabled {color:#aaa; background:#f5f5f5;}
        #selectionEditor QSpinBox::up-button {subcontrol-origin:border; subcontrol-position:top right; width:16px; border:0;}
        #selectionEditor QSpinBox::down-button {subcontrol-origin:border; subcontrol-position:bottom right; width:16px; border:0;}
        #selectionEditor QSpinBox::up-arrow {image:url(":/pixelpin/ui/icons/spin-up.svg"); width:8px; height:5px;}
        #selectionEditor QSpinBox::down-arrow {image:url(":/pixelpin/ui/icons/spin-down.svg"); width:8px; height:5px;}
        #selectionEditor QPushButton {background:white; border:1px solid #dcdcdc; border-radius:5px; padding:5px 12px;}
        #selectionEditor QPushButton#applySelection {background:#3288ff; color:white; border-color:#3288ff;}
    )"));

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(16, 10, 16, 16);
    root->setSpacing(10);

    auto* titleRow = new QHBoxLayout();
    titleRow->addSpacing(24);
    titleRow->addWidget(new QLabel(QStringLiteral("自定义截图"), this), 1, Qt::AlignCenter);
    auto* closeBtn = new QPushButton(QStringLiteral("×"), this);
    closeBtn->setFixedWidth(26);
    connect(closeBtn, &QPushButton::clicked, this, &QDialog::reject);
    titleRow->addWidget(closeBtn);
    root->addLayout(titleRow);

    auto addHeading = [&](const QString& title, QWidget* ctrl) {
        auto* row = new QHBoxLayout();
        row->addWidget(new QLabel(title, this));
        row->addStretch();
        row->addWidget(ctrl);
        root->addLayout(row);
    };

    sizeEnabled_ = new ToggleSwitchWidget(QStringLiteral("启用截图尺寸"), true, this);
    addHeading(QStringLiteral("截图尺寸（像素）"), sizeEnabled_);

    sizeFields_ = new QWidget(this);
    auto* sizeRow = new QHBoxLayout(sizeFields_);
    sizeRow->setContentsMargins(0, 0, 0, 0);
    widthInput_ = makeSpinBox(QStringLiteral("宽度（物理像素）"), 1, std::max(1, bounds_.width), initialSelection.width, sizeFields_);
    heightInput_ = makeSpinBox(QStringLiteral("高度（物理像素）"), 1, std::max(1, bounds_.height), initialSelection.height, sizeFields_);
    swapButton_ = new QPushButton(QStringLiteral("⇄"), sizeFields_);
    swapButton_->setObjectName(QStringLiteral("swapDimensions"));
    swapButton_->setAccessibleName(QStringLiteral("交换宽高"));
    swapButton_->setFixedWidth(30);
    connect(swapButton_, &QPushButton::clicked, this, &SelectionCoordinateDialog::swapDimensions);
    sizeRow->addWidget(new QLabel(QStringLiteral("宽 × 高"), sizeFields_));
    sizeRow->addStretch();
    sizeRow->addWidget(widthInput_);
    sizeRow->addWidget(swapButton_);
    sizeRow->addWidget(heightInput_);
    root->addWidget(sizeFields_);

    lockRatio_ = new ToggleSwitchWidget(QStringLiteral("锁定纵横比"), initialLocked, this);
    addHeading(QStringLiteral("锁定纵横比"), lockRatio_);

    auto* div = new QFrame(this);
    div->setFrameShape(QFrame::HLine);
    root->addWidget(div);

    positionEnabled_ = new ToggleSwitchWidget(QStringLiteral("启用截图位置"), true, this);
    addHeading(QStringLiteral("截图位置"), positionEnabled_);

    positionFields_ = new QWidget(this);
    auto* posRow = new QHBoxLayout(positionFields_);
    posRow->setContentsMargins(0, 0, 0, 0);
    xInput_ = makeSpinBox(QStringLiteral("左上角 X（物理像素）"), bounds_.x, bounds_.right() - 1, initialSelection.x, positionFields_);
    yInput_ = makeSpinBox(QStringLiteral("左上角 Y（物理像素）"), bounds_.y, bounds_.bottom() - 1, initialSelection.y, positionFields_);
    posRow->addWidget(new QLabel(QStringLiteral("左上角坐标 (X, Y)"), positionFields_));
    posRow->addStretch();
    posRow->addWidget(xInput_);
    posRow->addWidget(new QLabel(QStringLiteral(","), positionFields_));
    posRow->addWidget(yInput_);
    root->addWidget(positionFields_);

    auto* footer = new QHBoxLayout();
    lastAreaButton_ = new QPushButton(QStringLiteral("上次截图区域"), this);
    lastAreaButton_->setEnabled(lastSelection_.has_value());
    connect(lastAreaButton_, &QPushButton::clicked, this, &SelectionCoordinateDialog::applyLastSelection);
    footer->addWidget(lastAreaButton_);
    footer->addStretch();
    auto* cancelBtn = new QPushButton(QStringLiteral("取消"), this);
    connect(cancelBtn, &QPushButton::clicked, this, &QDialog::reject);
    applyButton_ = new QPushButton(QStringLiteral("开始"), this);
    applyButton_->setObjectName(QStringLiteral("applySelection"));
    applyButton_->setDefault(true);
    connect(applyButton_, &QPushButton::clicked, this, &QDialog::accept);
    footer->addWidget(cancelBtn);
    footer->addWidget(applyButton_);
    root->addLayout(footer);

    connect(sizeEnabled_, &ToggleSwitchWidget::toggled, sizeFields_, &QWidget::setEnabled);
    connect(sizeEnabled_, &ToggleSwitchWidget::toggled, lockRatio_, &QWidget::setEnabled);
    connect(positionEnabled_, &ToggleSwitchWidget::toggled, positionFields_, &QWidget::setEnabled);
    connect(lockRatio_, &ToggleSwitchWidget::toggled, this, [this](bool on) {
        if (on && !updating_) {
            ratioW_ = std::max(1, widthInput_->value());
            ratioH_ = std::max(1, heightInput_->value());
        }
    });
    connect(widthInput_, &QSpinBox::valueChanged, this, [this](int val) { adjustLockedRatio(true, val); });
    connect(heightInput_, &QSpinBox::valueChanged, this, [this](int val) { adjustLockedRatio(false, val); });
}

QSpinBox* SelectionCoordinateDialog::makeSpinBox(
    const QString& name, int minVal, int maxVal, int initialVal, QWidget* parent) {
    auto* spin = new QSpinBox(parent);
    spin->setAccessibleName(name);
    spin->setRange(minVal, std::max(minVal, maxVal));
    spin->setValue(std::clamp(initialVal, minVal, std::max(minVal, maxVal)));
    spin->setFixedWidth(86);
    spin->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    spin->setKeyboardTracking(false);
    return spin;
}

void SelectionCoordinateDialog::adjustLockedRatio(bool changedWidth, int newValue) {
    if (updating_ || !lockRatio_->isChecked() || ratioW_ <= 0.0 || ratioH_ <= 0.0) return;
    const double scale = std::min({
        newValue / (changedWidth ? ratioW_ : ratioH_),
        bounds_.width / ratioW_,
        bounds_.height / ratioH_});
    updating_ = true;
    widthInput_->setValue(std::max(1, static_cast<int>(std::lround(ratioW_ * scale))));
    heightInput_->setValue(std::max(1, static_cast<int>(std::lround(ratioH_ * scale))));
    updating_ = false;
}

void SelectionCoordinateDialog::swapDimensions() {
    const int w = widthInput_->value(), h = heightInput_->value();
    updating_ = true;
    widthInput_->setValue(h);
    heightInput_->setValue(w);
    ratioW_ = widthInput_->value();
    ratioH_ = heightInput_->value();
    updating_ = false;
}

bool SelectionCoordinateDialog::applyLastSelection() {
    if (!lastSelection_.has_value()) return false;
    updating_ = true;
    sizeEnabled_->setChecked(true);
    sizeFields_->setEnabled(true);
    lockRatio_->setEnabled(true);
    lockRatio_->setChecked(false);
    positionEnabled_->setChecked(true);
    positionFields_->setEnabled(true);
    widthInput_->setValue(std::clamp(lastSelection_->width, 1, std::max(1, bounds_.width)));
    heightInput_->setValue(std::clamp(lastSelection_->height, 1, std::max(1, bounds_.height)));
    xInput_->setValue(std::clamp(lastSelection_->x, bounds_.x, bounds_.right() - 1));
    yInput_->setValue(std::clamp(lastSelection_->y, bounds_.y, bounds_.bottom() - 1));
    ratioW_ = widthInput_->value();
    ratioH_ = heightInput_->value();
    updating_ = false;
    return true;
}

contracts::PixelRect SelectionCoordinateDialog::requestedRect() const {
    for (auto* sp : {widthInput_, heightInput_, xInput_, yInput_}) sp->interpretText();
    const int32_t w = sizeEnabled_->isChecked() ? widthInput_->value() : original_.width;
    const int32_t h = sizeEnabled_->isChecked() ? heightInput_->value() : original_.height;
    const int32_t x = positionEnabled_->isChecked() ? xInput_->value() : original_.x;
    const int32_t y = positionEnabled_->isChecked() ? yInput_->value() : original_.y;
    return fitRectToBounds(contracts::PixelRect{x, y, w, h}, bounds_);
}

std::optional<double> SelectionCoordinateDialog::lockedAspectRatio() const {
    if (!sizeEnabled_->isChecked() || !lockRatio_->isChecked()) return std::nullopt;
    const contracts::PixelRect r = requestedRect();
    return (r.height > 0) ? std::optional<double>(static_cast<double>(r.width) / r.height) : std::nullopt;
}

void SelectionCoordinateDialog::keyPressEvent(QKeyEvent* event) {
    if (event->key() == Qt::Key_Escape) { emit cancelCaptureRequested(); event->accept(); return; }
    QDialog::keyPressEvent(event);
}

}  // namespace pixelpin::ui
