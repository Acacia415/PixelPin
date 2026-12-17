#include "image_edit_controls.hpp"

#include <QCheckBox>
#include <QColorDialog>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QLabel>
#include <QLocale>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSpinBox>

#include "ui/foundation/color_picker_controls.hpp"
#include "ui/foundation/modern_color_picker.hpp"
#include "ui/workflows/image_edit_operations.hpp"

namespace swooframe::ui {
namespace {

void nameEditorDialog(GlassDialog& dialog, const QString& name) {
    dialog.setObjectName(name);
    // Retarget the glass stylesheet's dialog-scoped spin box selectors.
    dialog.setStyleSheet(dialog.styleSheet().replace(QStringLiteral("#glassDialog"), u'#' + name));
}

QDialogButtonBox* acceptCancel(QDialog* dialog) {
    auto* box = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, dialog);
    QObject::connect(box, &QDialogButtonBox::accepted, dialog, &QDialog::accept);
    QObject::connect(box, &QDialogButtonBox::rejected, dialog, &QDialog::reject);
    return box;
}

QString describeSize(qint64 width, qint64 height, qint64 pixels) {
    if (width < 1 || height < 1 || width > 99999 || height > 99999)
        return QStringLiteral("目标宽高必须在 1 至 99999 像素之间");
    if (!validEditedImageSize(width, height, pixels))
        return QStringLiteral("目标尺寸超过 %1 像素的图像上限")
            .arg(QLocale(QLocale::English, QLocale::UnitedStates).toString(pixels));
    return QStringLiteral("输出 %1 × %2 px").arg(width).arg(height);
}

}  // namespace

ImageEditResizeDialog::ImageEditResizeDialog(QSize original, const contracts::SettingsData& settings, QWidget* parent)
    : GlassDialog(parent, QString::fromStdString(settings.glass_effect), {}, false),
      state_(original, true), maxPixels_(settings.max_capture_pixels) {
    nameEditorDialog(*this, QStringLiteral("imageEditResizeDialog"));
    setWindowTitle(QStringLiteral("调整图像尺寸"));
    setWindowFlag(Qt::WindowContextHelpButtonHint, false);
    auto* layout = new QFormLayout(this);
    auto* units = new QComboBox(this);
    units->setObjectName(QStringLiteral("editorResizeUnits"));
    units->addItems({QStringLiteral("像素"), QStringLiteral("百分比")});
    width_ = new QSpinBox(this);
    width_->setObjectName(QStringLiteral("editorResizeWidth"));
    height_ = new QSpinBox(this);
    height_->setObjectName(QStringLiteral("editorResizeHeight"));
    auto* lock = new QCheckBox(QStringLiteral("锁定宽高比"), this);
    lock->setChecked(true);
    details_ = new QLabel(this);
    details_->setWordWrap(true);
    buttons_ = acceptCancel(this);
    layout->addRow(QStringLiteral("单位"), units);
    layout->addRow(QStringLiteral("宽度"), width_);
    layout->addRow(QStringLiteral("高度"), height_);
    layout->addRow(lock);
    layout->addRow(details_);
    layout->addRow(buttons_);
    connect(units, &QComboBox::currentIndexChanged, this, [this](int index) { state_.setPercent(index == 1); refresh(); });
    connect(width_, &QSpinBox::valueChanged, this, [this](int width) { state_.setWidth(width); refresh(); });
    connect(height_, &QSpinBox::valueChanged, this, [this](int height) { state_.setHeight(height); refresh(); });
    connect(lock, &QCheckBox::toggled, this, [this](bool enabled) { state_.setLocked(enabled); });
    refresh();
}

void ImageEditResizeDialog::refresh() {
    const QSignalBlocker blockWidth(width_);
    const QSignalBlocker blockHeight(height_);
    const QString suffix = state_.percent() ? QStringLiteral(" %") : QStringLiteral(" px");
    width_->setRange(1, state_.maximum());
    height_->setRange(1, state_.maximum());
    width_->setSuffix(suffix);
    height_->setSuffix(suffix);
    width_->setValue(state_.values().width());
    height_->setValue(state_.values().height());
    const auto output = state_.pixels();
    details_->setText(describeSize(output.width(), output.height(), maxPixels_));
    buttons_->button(QDialogButtonBox::Ok)->setEnabled(validEditedImageSize(output.width(), output.height(), maxPixels_));
}

ImageEditPaddingDialog::ImageEditPaddingDialog(QSize original, const contracts::SettingsData& settings, QWidget* parent,
                                               const contracts::ISettingsStore* settingsStore)
    : GlassDialog(parent, QString::fromStdString(settings.glass_effect), {}, false), original_(original),
      colorDialogStyle_(settings.color_dialog_style), maxPixels_(settings.max_capture_pixels), settingsStore_(settingsStore) {
    nameEditorDialog(*this, QStringLiteral("imageEditPaddingDialog"));
    setWindowTitle(QStringLiteral("图像扩边"));
    setWindowFlag(Qt::WindowContextHelpButtonHint, false);
    auto* layout = new QFormLayout(this);
    const std::array labels{QStringLiteral("左侧"), QStringLiteral("上方"), QStringLiteral("右侧"), QStringLiteral("下方")};
    const std::array names{QStringLiteral("editorPadLeft"), QStringLiteral("editorPadTop"),
                           QStringLiteral("editorPadRight"), QStringLiteral("editorPadBottom")};
    for (std::size_t index = 0; index < edges_.size(); ++index) {
        auto*& spin = edges_[index];
        spin = new QSpinBox(this);
        spin->setObjectName(names[index]);
        spin->setMinimumWidth(123);
        spin->setRange(0, 99999);
        spin->setSuffix(QStringLiteral(" px"));
        connect(spin, &QSpinBox::valueChanged, this, [this]() { refresh(); });
        layout->addRow(labels[index], spin);
    }
    colorButton_ = new QPushButton(color_.name(), this);
    colorButton_->setIcon(makeColorSwatchIcon(color_));
    connect(colorButton_, &QPushButton::clicked, this, &ImageEditPaddingDialog::chooseColor);
    layout->addRow(QStringLiteral("边框颜色"), colorButton_);
    details_ = new QLabel(this);
    details_->setWordWrap(true);
    buttons_ = acceptCancel(this);
    layout->addRow(details_);
    layout->addRow(buttons_);
    refresh();
}

QMargins ImageEditPaddingDialog::margins() const {
    return {edges_[0]->value(), edges_[1]->value(), edges_[2]->value(), edges_[3]->value()};
}

void ImageEditPaddingDialog::chooseColor() {
    if (colorDialogStyle_ == 0) {
        configureClassicColorPickerStorage(settingsStore_);
        QColorDialog dialog(color_, this);
        dialog.setWindowTitle(QStringLiteral("边框颜色"));
        dialog.setOptions(QColorDialog::ShowAlphaChannel | QColorDialog::DontUseNativeDialog);
        dialog.setWindowFlag(Qt::WindowStaysOnTopHint, true);
        dialog.setWindowModality(Qt::WindowModal);
        if (dialog.exec() == QDialog::Accepted && dialog.selectedColor().isValid()) color_ = dialog.selectedColor();
    } else {
        ModernColorPickerDialog dialog(color_, this, glassEffect(), {}, settingsStore_);
        dialog.setWindowTitle(QStringLiteral("边框颜色"));
        if (dialog.exec() == QDialog::Accepted && dialog.selectedColor().isValid()) color_ = dialog.selectedColor();
    }
    colorButton_->setText(color_.name(color_.alpha() < 255 ? QColor::HexArgb : QColor::HexRgb));
    colorButton_->setIcon(makeColorSwatchIcon(color_));
}

void ImageEditPaddingDialog::refresh() {
    const auto border = margins();
    const qint64 width = qint64(original_.width()) + border.left() + border.right();
    const qint64 height = qint64(original_.height()) + border.top() + border.bottom();
    details_->setText(describeSize(width, height, maxPixels_));
    buttons_->button(QDialogButtonBox::Ok)->setEnabled(!border.isNull() && validEditedImageSize(width, height, maxPixels_));
}

}  // namespace swooframe::ui
