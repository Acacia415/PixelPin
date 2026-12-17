#pragma once

#include <vector>

#include <QAbstractButton>
#include <QImage>
#include <QPoint>
#include <QPointF>
#include <QRectF>
#include <QString>
#include <QWidget>

#include "ui/toolbar/vector_icon_atlas.hpp"

class QHBoxLayout;

namespace swooframe::ui {

class ToolbarDividerWidget final : public QWidget {
public:
    explicit ToolbarDividerWidget(QWidget* parent = nullptr, int baseHeight = 34);
    void setIconScale(double scale);

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    int baseHeight_ = 34;
    double scale_ = 1.0;
};

class ToolbarGripWidget final : public QWidget {
    Q_OBJECT

public:
    explicit ToolbarGripWidget(QWidget* toolbarOwner);
    void setIconScale(double scale);

signals:
    void positionRequested(const QPoint& newPos);
    void automaticPositionRequested();

protected:
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void mouseDoubleClickEvent(QMouseEvent* event) override;
    void hideEvent(QHideEvent* event) override;

private:
    double scale_ = 1.0;
    bool dragging_ = false;
    QPointF pointerStart_;
    QPointF toolbarStart_;
};

class CaptureActionButton final : public QAbstractButton {
    Q_OBJECT

public:
    CaptureActionButton(const QString& action, const QString& label, const QString& hint, QWidget* parent, bool inMainBar = true);

    [[nodiscard]] const QString& actionKey() const noexcept { return action_; }
    void setIconScale(double scale);
    void setInMainBar(bool inMainBar);
    [[nodiscard]] bool isInMainBar() const noexcept { return inMainBar_; }
    void setActiveState(bool active);
    [[nodiscard]] bool isActiveState() const noexcept { return active_; }

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    QString action_;
    double scale_ = 1.0;
    bool inMainBar_ = true;
    bool active_ = false;
};

class AnnotationToolButton final : public QAbstractButton {
    Q_OBJECT

public:
    AnnotationToolButton(const QString& slot, const QString& label, const QString& hint, bool hasCaret,
                         QWidget* parent, bool mainBarStyle = true);

    [[nodiscard]] const QString& slotKey() const noexcept { return slot_; }
    [[nodiscard]] bool hasSubmodeCaret() const noexcept { return hasCaret_; }
    [[nodiscard]] QRectF caretHitRect() const noexcept;
    void setGrouped(bool grouped);
    void setIconScale(double scale);
    void setActiveState(bool active);
    [[nodiscard]] bool isActiveState() const noexcept { return active_; }
    void setUiStyle(const ToolbarUiStyle& style);

signals:
    void submodeCycleRequested(const QString& slot);

protected:
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;

private:
    QString slot_;
    ToolbarUiStyle style_{};
    double scale_ = 1.0;
    bool baseCaret_ = true;
    bool hasCaret_ = true;
    bool mainBarStyle_ = true;
    bool active_ = false;
};

class CaptureSecondaryBar final : public QWidget {
    Q_OBJECT

public:
    explicit CaptureSecondaryBar(QWidget* parent = nullptr);
    void setGlassEffect(const QString& effect);
    void setBackdropImage(const QImage& backdrop);
    void setIconScale(double scale);
    void setButtons(const std::vector<CaptureActionButton*>& buttons);

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    QString effect_ = QStringLiteral("liquid");
    QImage backdrop_;
    double scale_ = 1.0;
    QHBoxLayout* layout_ = nullptr;
};

}  // namespace swooframe::ui
