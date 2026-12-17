#pragma once

#include <QComboBox>
#include <QPushButton>
#include <QToolButton>

#include "swooframe/contracts/settings_data.hpp"

namespace swooframe::ui {

class WorkflowPanel : public QWidget {
    Q_OBJECT

public:
    explicit WorkflowPanel(QWidget* parent, Qt::WindowFlags type = Qt::Tool);

protected:
    void initializeToolbar(const contracts::SettingsData& settings);
    void paintEvent(QPaintEvent* event) override;
    void showEvent(QShowEvent* event) override;
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    void refreshTheme();
    void refreshBackdrop();
    bool themePending_ = false;
};

class HudCombo final : public QComboBox {
public:
    explicit HudCombo(QWidget* parent);
    QSize sizeHint() const override;
    QSize minimumSizeHint() const override { return sizeHint(); }

protected:
    void wheelEvent(QWheelEvent* event) override;
};

class HudButton final : public QPushButton {
public:
    HudButton(const QString& glyph, const QString& label, QWidget* parent);
    void setAction(const QString& glyph, const QString& label);

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    QString glyph_;
};

class HudOptionsButton final : public QToolButton {
public:
    explicit HudOptionsButton(QWidget* parent);

protected:
    void paintEvent(QPaintEvent* event) override;
};

}  // namespace swooframe::ui
