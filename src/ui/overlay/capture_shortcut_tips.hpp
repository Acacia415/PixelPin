#pragma once

#include <QFont>
#include <QHash>
#include <QRect>
#include <QStringList>
#include <QVariantAnimation>
#include <QWidget>

#include <vector>

namespace swooframe::ui {

class OverlayScreenWidget;

class CaptureShortcutTips final : public QWidget {
public:
    explicit CaptureShortcutTips(OverlayScreenWidget* owner);
    void sync(const OverlayScreenWidget& overlay);

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    void hidePanel();

    struct Row {
        QStringList keys;
        QString label;
        bool operator==(const Row&) const = default;
    };

    qreal keyWidth(const QStringList& keys) const;
    QHash<QString, QString> bindings_;
    std::vector<Row> rowsFor(const OverlayScreenWidget& overlay);

    std::vector<Row> rows_;
    QFont keyFont_;
    QFont textFont_;
    qreal maxKeys_ = 0;
    QSize panelSize_;
    QRect target_;
    QVariantAnimation animation_;
};

}  // namespace swooframe::ui
