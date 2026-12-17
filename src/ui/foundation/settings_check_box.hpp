#pragma once

#include <QCheckBox>

namespace swooframe::ui {

class SettingsCheckBox final : public QCheckBox {
public:
    explicit SettingsCheckBox(const QString& label, QWidget* parent = nullptr);
    QSize sizeHint() const override;
    QSize minimumSizeHint() const override { return sizeHint(); }

protected:
    void paintEvent(QPaintEvent*) override;
};

}  // namespace swooframe::ui
