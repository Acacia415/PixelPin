#include "ui/overlay/selection_info_bar.hpp"

#include <algorithm>
#include <cmath>

#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QMenu>
#include <QPainter>
#include <QPixmap>
#include <QPushButton>
#include <QScopedValueRollback>
#include <QSpinBox>
#include <QVBoxLayout>

#include "ui/foundation/theme_manager.hpp"
#include "ui/overlay/selection_preset_dialogs.hpp"
#include "ui/overlay/selection_rect_controller.hpp"

namespace swooframe::ui {
namespace {

class CoordinateDivider final : public QWidget {
public:
    explicit CoordinateDivider(QWidget* parent) : QWidget(parent) { setFixedHeight(6); }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter painter(this);
        painter.setPen(QPen(QColor(QStringLiteral("#e5e5e5")), 1, Qt::DashLine));
        painter.drawLine(0, height() / 2, width(), height() / 2);
    }
};

QIcon swapDimensionsIcon() {
    QPixmap icon(24, 24);
    icon.fill(Qt::transparent);
    QPainter painter(&icon);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(QPen(QColor(QStringLiteral("#777777")), 1.3));
    painter.drawLine(4, 8, 20, 8);
    painter.drawPolyline(QPolygon{{16, 4}, {20, 8}, {16, 12}});
    painter.drawLine(4, 16, 20, 16);
    painter.drawPolyline(QPolygon{{8, 12}, {4, 16}, {8, 20}});
    painter.end();
    return QIcon(icon);
}

}  // namespace

SelectionCoordinateDialog::SelectionCoordinateDialog(
    const contracts::PixelRect& initialSelection, const contracts::PixelRect& desktopBounds,
    QWidget* parent, std::optional<double> lockedAspectRatio,
    std::optional<contracts::PixelRect> lastSelection, const contracts::ISettingsStore* settingsStore)
    : QDialog(parent, Qt::Dialog | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint),
      original_(initialSelection),
      bounds_(desktopBounds),
      lastSelection_(lastSelection), presetStore_(settingsStore) {
    ensureFoundationIconsInitialized();
    const bool initialLocked = lockedAspectRatio.has_value() && *lockedAspectRatio > 0.0;
    ratioW_ = initialLocked ? *lockedAspectRatio : std::max<int32_t>(1, initialSelection.width);
    ratioH_ = initialLocked ? 1.0 : std::max<int32_t>(1, initialSelection.height);

    setObjectName(QStringLiteral("selectionEditor"));
    setWindowTitle(QStringLiteral("自定义截图"));
    setFixedWidth(380);
    setStyleSheet(selectionCardStyle(objectName()) + QStringLiteral(R"(
        #selectionEditor QSpinBox {background:white; border:1px solid #dedede; border-radius:4px; padding:2px -2px 2px -1px; min-height:20px; color:#333;}
        #selectionEditor QSpinBox:disabled {color:#aaa; background:#f5f5f5;}
        #selectionEditor QSpinBox::up-button {subcontrol-origin:border; subcontrol-position:top right; width:16px; border:0;}
        #selectionEditor QSpinBox::down-button {subcontrol-origin:border; subcontrol-position:bottom right; width:16px; border:0;}
        #selectionEditor QSpinBox::up-arrow {image:url(":/swooframe/ui/icons/spin-up.svg"); width:8px; height:5px;}
        #selectionEditor QSpinBox::down-arrow {image:url(":/swooframe/ui/icons/spin-down.svg"); width:8px; height:5px;}
    )"));

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(16, 10, 16, 16);
    root->setSpacing(12);

    auto* titleRow = new QHBoxLayout();
    titleRow->addSpacing(24);
    titleRow->addWidget(new QLabel(QStringLiteral("自定义截图"), this), 1, Qt::AlignCenter);
    auto* closeBtn = new QPushButton(QStringLiteral("×"), this);
    closeBtn->setObjectName(QStringLiteral("closeEditor"));
    closeBtn->setAccessibleName(QStringLiteral("关闭尺寸编辑"));
    closeBtn->setFixedWidth(24);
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

    sizeEnabled_ = new ToggleSwitchWidget(QStringLiteral("启用截图尺寸"), true, this, true);
    addHeading(QStringLiteral("截图尺寸（像素）"), sizeEnabled_);

    sizeFields_ = new QWidget(this);
    auto* sizeRow = new QHBoxLayout(sizeFields_);
    sizeRow->setContentsMargins(0, 0, 0, 0);
    widthInput_ = makeSpinBox(QStringLiteral("宽度（物理像素）"), 1, std::max(1, bounds_.width), initialSelection.width, sizeFields_);
    heightInput_ = makeSpinBox(QStringLiteral("高度（物理像素）"), 1, std::max(1, bounds_.height), initialSelection.height, sizeFields_);
    swapButton_ = new QPushButton(sizeFields_);
    swapButton_->setObjectName(QStringLiteral("swapDimensions"));
    swapButton_->setAccessibleName(QStringLiteral("交换宽高"));
    swapButton_->setFixedWidth(24);
    swapButton_->setIcon(swapDimensionsIcon());
    connect(swapButton_, &QPushButton::clicked, this, &SelectionCoordinateDialog::swapDimensions);
    sizeRow->addWidget(new QLabel(QStringLiteral("宽 × 高"), sizeFields_));
    sizeRow->addStretch();
    sizeRow->addWidget(widthInput_);
    sizeRow->addWidget(swapButton_);
    sizeRow->addWidget(heightInput_);
    root->addWidget(sizeFields_);

    lockRatio_ = new ToggleSwitchWidget(QStringLiteral("锁定纵横比"), initialLocked, this, true);
    addHeading(QStringLiteral("锁定纵横比"), lockRatio_);

    root->addWidget(new CoordinateDivider(this));

    positionEnabled_ = new ToggleSwitchWidget(QStringLiteral("启用截图位置"), true, this, true);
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
    presetButton_ = createPresetButton(this);
    presetMenu_ = new QMenu(this);
    presetMenu_->setObjectName(QStringLiteral("selectionPresetMenu"));
    presetMenu_->setWindowFlag(Qt::WindowStaysOnTopHint);
    presetMenu_->setStyleSheet(QStringLiteral(R"(
        QMenu {background:white; border:1px solid #dcdcdc; border-radius:6px; padding:4px; color:#272727; font-size:13px;}
        QMenu::item {padding:6px 16px; border-radius:4px;}
        QMenu::item:selected {background:#f0f5ff; color:#3288ff;}
        QMenu::separator {height:1px; background:#ebebeb; margin:4px 8px;}
    )"));
    connect(presetButton_, &QPushButton::clicked, this, &SelectionCoordinateDialog::openPresetMenu);
    footer->addWidget(presetButton_);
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
    for (auto* toggle : {sizeEnabled_, positionEnabled_, lockRatio_})
        connect(toggle, &ToggleSwitchWidget::toggled, this, &SelectionCoordinateDialog::resetPresetLabel);
    for (auto* spin : {widthInput_, heightInput_, xInput_, yInput_})
        connect(spin, &QSpinBox::valueChanged, this, &SelectionCoordinateDialog::resetPresetLabel);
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
    const QScopedValueRollback guard(updating_, true);
    widthInput_->setValue(std::max(1, static_cast<int>(std::nearbyint(ratioW_ * scale))));
    heightInput_->setValue(std::max(1, static_cast<int>(std::nearbyint(ratioH_ * scale))));
}

void SelectionCoordinateDialog::swapDimensions() {
    const int w = widthInput_->value(), h = heightInput_->value();
    updating_ = true;
    widthInput_->setValue(h);
    heightInput_->setValue(w);
    ratioW_ = widthInput_->value();
    ratioH_ = heightInput_->value();
    updating_ = false;
    resetPresetLabel();
}

bool SelectionCoordinateDialog::applyLastSelection() {
    if (!lastSelection_.has_value()) return false;
    applyPreset({
        .title = QStringLiteral("上次截图区域"),
        .width = std::clamp(lastSelection_->width, 1, std::max(1, bounds_.width)),
        .height = std::clamp(lastSelection_->height, 1, std::max(1, bounds_.height)),
        .positionEnabled = true,
        .x = lastSelection_->x,
        .y = lastSelection_->y,
    });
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

}  // namespace swooframe::ui
