#pragma once

#include <array>

#include <QMargins>
#include <QSize>

#include "swooframe/contracts/settings_data.hpp"
#include "ui/foundation/dwm_glass_helper.hpp"
#include "ui/foundation/image_resize_state.hpp"

class QComboBox;
class QDialogButtonBox;
class QLabel;
class QPushButton;
class QSpinBox;

namespace swooframe::contracts { class ISettingsStore; }

namespace swooframe::ui {

class ImageEditResizeDialog final : public GlassDialog {
public:
    ImageEditResizeDialog(QSize original, const contracts::SettingsData& settings, QWidget* parent);
    [[nodiscard]] QSize outputSize() const noexcept { return state_.pixels(); }

private:
    void refresh();

    ImageResizeState state_;
    qint64 maxPixels_;
    QSpinBox* width_ = nullptr;
    QSpinBox* height_ = nullptr;
    QLabel* details_ = nullptr;
    QDialogButtonBox* buttons_ = nullptr;
};

class ImageEditPaddingDialog final : public GlassDialog {
public:
    ImageEditPaddingDialog(QSize original, const contracts::SettingsData& settings, QWidget* parent,
                           const contracts::ISettingsStore* settingsStore = nullptr);
    [[nodiscard]] QMargins margins() const;
    [[nodiscard]] QColor color() const { return color_; }

private:
    void chooseColor();
    void refresh();

    QSize original_;
    int colorDialogStyle_;
    qint64 maxPixels_;
    const contracts::ISettingsStore* settingsStore_ = nullptr;
    QColor color_ = Qt::white;
    std::array<QSpinBox*, 4> edges_{};
    QPushButton* colorButton_ = nullptr;
    QLabel* details_ = nullptr;
    QDialogButtonBox* buttons_ = nullptr;
};

}  // namespace swooframe::ui
