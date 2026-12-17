#pragma once

#include <utility>
#include <vector>

#include <QColor>
#include <QFrame>
#include <QPoint>
#include <QString>
#include <QWidget>

#include "ui/foundation/dwm_glass_helper.hpp"
#include "ui/toolbar/vector_icon_atlas.hpp"

class QComboBox;
class QLabel;
class QPushButton;
class QScrollArea;
class QVBoxLayout;

namespace swooframe::ui {

class GlassCaptionBar;
class ToolbarCustomizerDialog;

class CustomizerActionRow final : public QFrame {
    Q_OBJECT

public:
    CustomizerActionRow(const QString& action, ToolbarCustomizerDialog* dialogOwner, QWidget* parent = nullptr);

    [[nodiscard]] const QString& actionKey() const noexcept { return action_; }
    [[nodiscard]] QComboBox* visibilityCombo() const noexcept { return combo_; }
    [[nodiscard]] QPushButton* moveUpButton() const noexcept { return upButton_; }
    [[nodiscard]] QPushButton* moveDownButton() const noexcept { return downButton_; }
    void syncEntry(int visibility, int index, int total);
    void refreshThemeVisuals();

signals:
    void dragStarted(CustomizerActionRow* row, const QPoint& globalPos);
    void dragMoved(CustomizerActionRow* row, const QPoint& globalPos);
    void dragFinished(CustomizerActionRow* row);

protected:
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;

private:
    QString action_;
    QPoint pressGlobal_;
    bool hasPress_ = false;
    bool dragging_ = false;
    QLabel* iconLabel_ = nullptr;
    QPushButton* upButton_ = nullptr;
    QPushButton* downButton_ = nullptr;
    QComboBox* combo_ = nullptr;
};

class ToolbarCustomizerDialog final : public GlassDialog {
    Q_OBJECT

public:
    explicit ToolbarCustomizerDialog(
        const QString& initialValue = QLatin1StringView(kDefaultCaptureFunctionButtons),
        QWidget* parent = nullptr,
        const QString& effect = QStringLiteral("liquid"),
        const QColor& accentColor = QColor(QStringLiteral("#ff3388ff")),
        bool confirmChanges = false,
        std::optional<bool> dark = std::nullopt);

    [[nodiscard]] QString serializedValue() const;
    [[nodiscard]] const std::vector<std::pair<QString, int>>& entries() const noexcept { return entries_; }
    [[nodiscard]] const std::vector<CustomizerActionRow*>& rowWidgets() const noexcept { return rowWidgets_; }
    [[nodiscard]] QPushButton* restoreButton() const noexcept { return restoreButton_; }
    [[nodiscard]] QPushButton* doneButton() const noexcept { return doneButton_; }

    void setSerializedValue(const QString& raw);
    void focusActionRow(const QString& action);
    bool dragMoveAction(const QString& action, int targetIndex);
    bool moveActionByDelta(const QString& action, int delta);
    bool setActionVisibility(const QString& action, int visibility);
    void restoreDefaults();

signals:
    void buttonsConfigChanged(const QString& serialized);

protected:
    void changeEvent(QEvent* event) override;
    void closeEvent(QCloseEvent* event) override;
    void onGlassAppearanceChanged() override;

private:
    void syncThemeVisuals();
    void syncRowOrderAndVisuals();
    void cleanupDragHighlight();
    void onRowDragStarted(CustomizerActionRow* row, const QPoint& globalPos);
    void onRowDragMoved(CustomizerActionRow* row, const QPoint& globalPos);
    void onRowDragFinished(CustomizerActionRow* row);

    std::vector<std::pair<QString, int>> entries_;
    std::vector<CustomizerActionRow*> rowWidgets_;
    CustomizerActionRow* draggedRow_ = nullptr;
    int dragOriginIndex_ = -1;
    int dragPlaceholderIndex_ = -1;

    GlassCaptionBar* captionBar_ = nullptr;
    GlassCard* card_ = nullptr;
    QScrollArea* scrollArea_ = nullptr;
    QWidget* rowsHost_ = nullptr;
    QVBoxLayout* rowsLayout_ = nullptr;
    QLabel* tipsLabel_ = nullptr;
    QPushButton* restoreButton_ = nullptr;
    QPushButton* doneButton_ = nullptr;
};

}  // namespace swooframe::ui
