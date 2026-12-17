#include "ui/overlay/selection_info_bar.hpp"

#include <algorithm>

#include <QAction>
#include <QMenu>
#include <QPushButton>
#include <QScopedValueRollback>
#include <QSpinBox>

#include "ui/overlay/selection_preset_dialogs.hpp"

namespace swooframe::ui {

void SelectionCoordinateDialog::resetPresetLabel() {
    if (!updating_) presetButton_->setText(QStringLiteral("预设..."));
}

void SelectionCoordinateDialog::openPresetMenu() {
    presetMenu_->clear();
    if (lastSelection_)
        presetMenu_->addAction(QStringLiteral("上次截图区域"), this, &SelectionCoordinateDialog::applyLastSelection);
    presetMenu_->addAction(QStringLiteral("添加到预设列表..."), this, &SelectionCoordinateDialog::promptAddPreset);
    presetMenu_->addAction(QStringLiteral("管理预设列表..."), this, &SelectionCoordinateDialog::openManagePresets);

    const auto presets = presetStore_.load();
    if (!presets) {
        presetMenu_->addSeparator();
        presetMenu_->addAction(QStringLiteral("无法读取预设列表"))->setEnabled(false);
    } else if (!presets->isEmpty()) {
        presetMenu_->addSeparator();
        for (const auto& preset : *presets)
            presetMenu_->addAction(preset.label(), this, [this, preset] { applyPreset(preset); });
    }
    presetMenu_->popup(presetButton_->mapToGlobal(QPoint(0, presetButton_->height() + 2)));
}

void SelectionCoordinateDialog::applyPreset(const CapturePreset& preset) {
    const QScopedValueRollback guard(updating_, true);
    sizeEnabled_->setChecked(preset.sizeEnabled);
    if (preset.sizeEnabled) {
        widthInput_->setValue(preset.width);
        heightInput_->setValue(preset.height);
        ratioW_ = preset.width;
        ratioH_ = preset.height;
    }
    lockRatio_->setChecked(preset.sizeEnabled && preset.lockRatio);
    positionEnabled_->setChecked(preset.positionEnabled);
    if (preset.positionEnabled) {
        xInput_->setValue(preset.x);
        yInput_->setValue(preset.y);
    }
    presetButton_->setText(preset.title);
}

void SelectionCoordinateDialog::promptAddPreset() {
    for (auto* spin : {widthInput_, heightInput_, xInput_, yInput_}) spin->interpretText();
    const bool size = sizeEnabled_->isChecked();
    const bool position = positionEnabled_->isChecked();
    if (!size && !position) {
        showPresetNotice(QStringLiteral("保存预设前请至少启用截图尺寸或截图位置。"));
        return;
    }
    auto* dialog = new AddCapturePresetDialog({
        .sizeEnabled = size,
        .width = size ? widthInput_->value() : 800,
        .height = size ? heightInput_->value() : 600,
        .positionEnabled = position,
        .x = position ? xInput_->value() : 0,
        .y = position ? yInput_->value() : 0,
        .lockRatio = size && lockRatio_->isChecked(),
    }, this);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    connect(dialog, &QDialog::accepted, this, [this, dialog] {
        const auto preset = dialog->preset();
        if (presetStore_.append(preset)) presetButton_->setText(preset.title);
        else showPresetNotice(QStringLiteral("无法保存预设列表。"));
    });
    dialog->open();
}

void SelectionCoordinateDialog::openManagePresets() {
    const QString selected = presetButton_->text();
    const auto hasTitle = [&selected](const QList<CapturePreset>& presets) {
        return std::ranges::any_of(presets, [&selected](const auto& preset) { return preset.title == selected; });
    };
    const auto before = presetStore_.load();
    const bool selectedWasPreset = before && hasTitle(*before);
    auto* dialog = new ManageCapturePresetsDialog(presetStore_, this);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    connect(dialog, &QDialog::finished, this, [this, selected, selectedWasPreset] {
        if (!selectedWasPreset) return;
        const auto after = presetStore_.load();
        if (after && std::ranges::none_of(*after, [&selected](const auto& preset) { return preset.title == selected; }))
            resetPresetLabel();
    });
    dialog->open();
}

void SelectionCoordinateDialog::showPresetNotice(const QString& message) {
    auto* dialog = createPresetMessage(this, QStringLiteral("提示"), message);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->open();
}

}  // namespace swooframe::ui
