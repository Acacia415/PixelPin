#pragma once

#include <map>

#include <QImage>
#include <QPointF>
#include <QRectF>
#include <QString>
#include <QStringList>
#include <QWidget>

#include "ui/toolbar/annotation_subbar.hpp"
#include "ui/toolbar/toolbar_item_widgets.hpp"

class QHBoxLayout;
namespace swooframe::contracts { class ISettingsStore; }

namespace swooframe::ui {

class CaptureMainToolbar final : public QWidget {
    Q_OBJECT

public:
    enum class Mode { Capture, PinMarkup };
    explicit CaptureMainToolbar(
        QWidget* parent = nullptr, int iconSizeLevel = 1, Mode mode = Mode::Capture,
        const QString& glassEffect = QStringLiteral("liquid"));

    void syncShortcutHints(const contracts::ISettingsStore* store);
    void setGlassEffect(const QString& effect);
    void setBackdropImage(const QImage& backdrop);
    void setIconSizeLevel(int level);
    void setVisibleToolSlots(const QString& markToolbarButtonsCsv);
    void setFunctionButtonsConfig(const QString& functionButtonsCsv, bool displaySecondary = true);
    void syncAnnotationState(const QString& activeSlot, const ToolbarUiStyle& style, bool canUndo);
    void syncQrCodeState(bool visible, bool active);
    void toggleSecondaryBar();
    void closeSecondaryBar();

    [[nodiscard]] const QString& activeToolSlot() const noexcept { return activeSlot_; }
    [[nodiscard]] const ToolbarUiStyle& uiStyle() const noexcept { return style_; }
    [[nodiscard]] const QString& functionButtonsConfig() const noexcept { return functionConfigRaw_; }
    [[nodiscard]] QRectF mainBarRect() const noexcept;
    [[nodiscard]] bool containsLocalPoint(const QPointF& toolbarLocal) const;

    [[nodiscard]] ToolbarGripWidget* gripWidget() const noexcept { return grip_; }
    [[nodiscard]] AnnotationSubBar* subBar() const noexcept { return subBar_; }
    [[nodiscard]] CaptureSecondaryBar* secondaryBar() const noexcept { return secondaryBar_; }
    [[nodiscard]] CaptureActionButton* undoButton() const noexcept { return undoButton_; }
    [[nodiscard]] CaptureActionButton* moreButton() const noexcept { return moreButton_; }
    [[nodiscard]] AnnotationToolButton* toolButton(const QString& slot) const;
    [[nodiscard]] CaptureActionButton* actionButton(const QString& action) const;

signals:
    void actionRequested(const QString& action);
    void customizeRequested(const QString& focusedAction);
    void toolSelected(const QString& slotOrEmpty);
    void styleChanged(const ToolbarUiStyle& updated);
    void undoRequested();
    void clearAnnotationsRequested();

protected:
    void changeEvent(QEvent* event) override;
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void mouseDoubleClickEvent(QMouseEvent* event) override;
    void contextMenuEvent(QContextMenuEvent* event) override;

private:
    void relayoutToolColumns();
    void cycleToolSubmode(const QString& slot);

    QString effect_ = QStringLiteral("liquid");
    QImage backdrop_;
    QString activeSlot_;
    std::vector<QStringList> toolColumns_;
    QStringList columnHeads_;
    QString functionConfigRaw_;
    QStringList alwaysShowActions_;
    QStringList secondaryActions_;
    ToolbarUiStyle style_{};
    int iconSizeLevel_ = 1;
    double iconScale_ = 1.0;
    bool displaySecondary_ = true;
    bool functionConfigApplied_ = false;
    Mode mode_ = Mode::Capture;

    QHBoxLayout* mainRow_ = nullptr;
    ToolbarGripWidget* grip_ = nullptr;
    ToolbarDividerWidget* divLeft_ = nullptr;
    ToolbarDividerWidget* divRight_ = nullptr;
    CaptureActionButton* undoButton_ = nullptr;
    CaptureActionButton* qrCodeButton_ = nullptr;
    CaptureActionButton* moreButton_ = nullptr;
    AnnotationSubBar* subBar_ = nullptr;
    CaptureSecondaryBar* secondaryBar_ = nullptr;
    std::map<QString, AnnotationToolButton*> toolButtons_;
    std::map<QString, CaptureActionButton*> actionButtons_;
};

}  // namespace swooframe::ui
