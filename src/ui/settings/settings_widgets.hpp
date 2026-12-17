#pragma once

#include <QCheckBox>
#include <QComboBox>
#include <QIcon>
#include <QLineEdit>
#include <QWidget>

#include "ui/foundation/settings_check_box.hpp"

#include <functional>
#include <utility>
#include <vector>

class QLabel;
class QListWidget;
class QVBoxLayout;
class QToolButton;

namespace swooframe::ui {

class SettingsHotkeyEdit final : public QLineEdit {
public:
    explicit SettingsHotkeyEdit(const QString& value, bool global = true);
protected:
    bool event(QEvent* event) override;
    void focusInEvent(QFocusEvent* event) override;
    void focusOutEvent(QFocusEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    void keyReleaseEvent(QKeyEvent* event) override;
private:
    bool global_;
    int pendingModifier_ = 0;
};

void fitSettingsChoice(QComboBox* choice);

class SettingsRows final : public QWidget {
public:
    explicit SettingsRows(QWidget* parent = nullptr, bool inset = false);
    void addRow(QWidget* field);
    void addRow(const QString& label, QWidget* field);
    static void setRowVisible(QWidget* field, bool visible);

private:
    void add(const QString& label, QWidget* field);
    QVBoxLayout* layout_;
};

class SettingsFlagsCombo final : public QComboBox {
public:
    using Choices = std::vector<std::pair<QString, int>>;
    SettingsFlagsCombo(const Choices& choices, int value, QWidget* parent = nullptr);
    void setValue(int value);
    [[nodiscard]] int value() const;
    std::function<void(int)> valueChanged;

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;
    void paintEvent(QPaintEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    void changeEvent(QEvent* event) override;
    void showEvent(QShowEvent* event) override;
    void hideEvent(QHideEvent* event) override;
    void hidePopup() override;
    void wheelEvent(QWheelEvent* event) override;

private:
    void refreshText();
    void fitSummary();
    QString summary_;
    QListWidget* list_;
    std::vector<std::pair<SettingsCheckBox*, int>> checks_;
};

class SettingsCaption final : public QWidget {
public:
    explicit SettingsCaption(QWidget* window);
    [[nodiscard]] static int resizeBorder(qreal dpr) noexcept;
    void syncMaximizeButton();
    void syncTheme();
protected:
    void changeEvent(QEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseDoubleClickEvent(QMouseEvent* event) override;
private:
    void toggleMaximize();
    QWidget* window_;
    QToolButton* minimize_;
    QToolButton* maximize_;
    QToolButton* close_;
};

[[nodiscard]] QIcon settingsNavigationIcon(const QString& name, const QColor& accent, bool dark);
[[nodiscard]] bool needsSettingsCaption() noexcept;

}  // namespace swooframe::ui
