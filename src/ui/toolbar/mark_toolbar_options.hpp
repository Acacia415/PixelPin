#pragma once

#include "ui/foundation/dwm_glass_helper.hpp"

#include <QStringList>
#include <vector>

class QHBoxLayout;
class QLabel;
class QPushButton;

namespace swooframe::ui {

class GlassCaptionBar;

class MarkToolbarOptionsDialog final : public GlassDialog {
    Q_OBJECT

public:
    MarkToolbarOptionsDialog(const QString& raw, QWidget* parent, const QString& effect,
                             const QColor& accent, bool dark);

    [[nodiscard]] QString value() const;
    void setValue(const QString& raw);

signals:
    void buttonsChanged(const QString& value);

protected:
    void changeEvent(QEvent* event) override;
    bool eventFilter(QObject* watched, QEvent* event) override;
    void onGlassAppearanceChanged() override;

private:
    void moveColumn(int source, int target);
    void moveTool(const QString& slot, int column, qsizetype row);
    void appendTool(const QString& slot);
    void hideTool(const QString& slot);
    void commitColumns(std::vector<QStringList> columns);
    void rebuild();

    std::vector<QStringList> columns_;
    GlassCaptionBar* captionBar_ = nullptr;
    GlassCard* activeCard_ = nullptr;
    GlassCard* recycleCard_ = nullptr;
    QLabel *activeTitle_ = nullptr, *recycleTitle_ = nullptr;
    QWidget* visibleHost_ = nullptr;
    QWidget* recycleHost_ = nullptr;
    QHBoxLayout* visibleLayout_ = nullptr;
    QHBoxLayout* recycleLayout_ = nullptr;
    QPushButton* resetButton_ = nullptr;
};

}  // namespace swooframe::ui
