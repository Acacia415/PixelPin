#pragma once

#include <vector>

#include <QPointer>
#include <QPoint>
#include <QPropertyAnimation>
#include <QRect>
#include <QString>
#include <QStringList>
#include <QTimer>
#include <QToolButton>
#include <QWidget>

#include "ui/desktop/desktop_action_model.hpp"

class QHBoxLayout;

namespace swooframe::ui {

class FloatingBallDrawer final : public QWidget {
    Q_OBJECT
    Q_PROPERTY(qreal expansionProgress READ expansionProgress WRITE setExpansionProgress)

public:
    explicit FloatingBallDrawer(QWidget* parent = nullptr);

    void setGlassEffect(const QString& effect);
    void setActionKeys(const QStringList& alwaysShowKeys, bool includeMoreButton = true);

    [[nodiscard]] qreal expansionProgress() const noexcept { return expansion_; }
    void setExpansionProgress(qreal progress);

    [[nodiscard]] bool isExpanded() const noexcept { return expanded_; }
    [[nodiscard]] bool isPointerInside() const noexcept { return pointerInside_; }
    [[nodiscard]] const std::vector<DesktopActionButton*>& buttons() const noexcept { return buttons_; }
    [[nodiscard]] DesktopActionButton* moreButton() const noexcept { return moreButton_; }

    void presentAt(const QPoint& globalPos);
    void retract();

signals:
    void actionRequested(const QString& key);
    void moreHovered(const QPoint& anchorGlobalPos);
    void moreClicked();
    void moreLeft();
    void drawerEntered();
    void drawerLeft();
    void drawerHidden();
    void contextMenuRequested(const QPoint& globalPos);

protected:
    void paintEvent(QPaintEvent* event) override;
    void hideEvent(QHideEvent* event) override;
    void enterEvent(QEnterEvent* event) override;
    void leaveEvent(QEvent* event) override;
    void contextMenuEvent(QContextMenuEvent* event) override;
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    void clearPressedButtons();
    QString effect_ = QStringLiteral("liquid");
    QHBoxLayout* layout_ = nullptr;
    std::vector<DesktopActionButton*> buttons_;
    DesktopActionButton* moreButton_ = nullptr;
    QPropertyAnimation* anim_ = nullptr;
    qreal expansion_ = 0.0;
    bool expanded_ = false;
    bool pointerInside_ = false;
};

class DesktopMorePanel final : public QWidget {
    Q_OBJECT

public:
    explicit DesktopMorePanel(QWidget* ownerWindow = nullptr, QString effect = QStringLiteral("liquid"));
    ~DesktopMorePanel() override;

    void setGlassEffect(const QString& effect);
    void setHistoryEntryEnabled(bool enabled);
    void setActionKeys(const QStringList& moreKeys);
    void setOwnerWindow(QWidget* owner) { owner_ = owner; }
    void showAt(const QPoint& anchorGlobalPos, const QRect& workArea, const QRect& avoidGlobalRect = {});

    [[nodiscard]] const QStringList& effectiveKeys() const noexcept { return effectiveKeys_; }
    [[nodiscard]] const std::vector<DesktopActionButton*>& actionButtons() const noexcept { return buttons_; }
    [[nodiscard]] QToolButton* adjustButton() const noexcept { return adjustButton_; }
    [[nodiscard]] bool isPointerInside() const noexcept { return pointerInside_; }

signals:
    void actionRequested(const QString& key);
    void adjustRequested();
    void panelClosed();
    void panelEntered();
    void panelLeft();
    void contextMenuRequested(const QPoint& globalPos);

protected:
    void paintEvent(QPaintEvent* event) override;
    void showEvent(QShowEvent* event) override;
    void hideEvent(QHideEvent* event) override;
    void enterEvent(QEnterEvent* event) override;
    void leaveEvent(QEvent* event) override;
    void contextMenuEvent(QContextMenuEvent* event) override;
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    void rebuildLayout();

    QPointer<QWidget> owner_;
    QString effect_;
    QStringList rawKeys_;
    QStringList effectiveKeys_;
    std::vector<DesktopActionButton*> buttons_;
    QToolButton* adjustButton_ = nullptr;
    QTimer* leaveTimer_ = nullptr;
    MorePanelLayout layout_{};
    bool historyEnabled_ = false;
    bool pointerInside_ = false;
    bool opened_ = false;
};

}  // namespace swooframe::ui
