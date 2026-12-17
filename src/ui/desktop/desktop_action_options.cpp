#include "ui/desktop/desktop_action_options.hpp"

#include <array>

#include <QAbstractItemView>
#include <QComboBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QPainter>
#include <QPushButton>
#include <QVBoxLayout>
#include <QWheelEvent>

#include "ui/foundation/glass_caption_bar.hpp"
#include "ui/foundation/theme_manager.hpp"
#include "ui/foundation/ui_theme_tokens.hpp"

namespace swooframe::ui {
namespace {

class ActionHandle final : public QWidget {
public:
    explicit ActionHandle(QWidget* parent) : QWidget(parent) {
        setFixedSize(16, 31);
        setCursor(Qt::SizeAllCursor);
        setAttribute(Qt::WA_TransparentForMouseEvents);
    }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter painter(this);
        painter.setPen(Qt::NoPen);
        painter.setBrush(resolveWidgetSurfaceTokens(this).iconMuted);
        for (const auto x : {5, 8})
            for (const auto y : {11, 14, 17, 20}) painter.drawEllipse(QRectF(x, y, 1.3, 1.3));
    }
};

class ActionPlacement final : public QComboBox {
public:
    ActionPlacement(const UiSurfaceTokens& tokens, QWidget* parent) : QComboBox(parent) {
        setObjectName(QStringLiteral("desktopActionPlacement"));
        addItems({QStringLiteral("始终显示"), QStringLiteral("更多工具"), QStringLiteral("始终隐藏")});
        setFixedWidth(144);
        const QString arrow = tokens.dark
            ? QStringLiteral(":/swooframe/ui/icons/spin-down-light.svg")
            : QStringLiteral(":/swooframe/ui/icons/spin-down.svg");
        setStyleSheet(QStringLiteral(
            "QComboBox {border:0;background:transparent;color:%1;padding:5px 8px;}"
            "QComboBox::drop-down {border:0;background:transparent;width:16px;}"
            "QComboBox::down-arrow {image:url(\"%2\");width:9px;height:5px;}")
                .arg(colorToCssRgba(tokens.textSecondary), arrow));
    }

protected:
    void wheelEvent(QWheelEvent* event) override {
        if (view()->isVisible()) QComboBox::wheelEvent(event);
        else event->ignore();
    }
};

DesktopActionGroups settingsActions(const contracts::SettingsData& fields) {
    return parseDesktopActionGroups(QString::fromStdString(fields.desktop_always_show),
                                    QString::fromStdString(fields.desktop_more),
                                    QString::fromStdString(fields.desktop_always_hide));
}

}  // namespace

DesktopActionOptionsDialog::DesktopActionOptionsDialog(
    const contracts::SettingsData& current, const contracts::SettingsData& defaults, QWidget* parent)
    : GlassDialog(parent, QString::fromStdString(current.glass_effect),
                  QColor(QString::fromStdString(current.theme_color)), resolveEffectiveDarkMode(current.theme_mode)) {
    const bool isDark = resolveEffectiveDarkMode(current.theme_mode);
    const QColor accent(QString::fromStdString(current.theme_color));
    const auto tokens = deriveSurfaceTokens(accent, isDark, isFrostedGlassEffect(glassEffect()));
    setThemedCaption(true);
    setObjectName(QStringLiteral("desktopActionOptions"));
    setWindowTitle(QStringLiteral("Swooframe"));
    setWindowFlag(Qt::WindowContextHelpButtonHint, false);
    resize(422, 561);

    auto* root = new QVBoxLayout();
    if (needsGlassCaption()) {
        auto* caption = new GlassCaptionBar(this, false);
        enableGlassWindowFrame(caption, false);
        auto* frame = new QVBoxLayout(this);
        frame->setContentsMargins(0, 0, 0, 0);
        frame->setSpacing(0);
        frame->addWidget(caption);
        root->setContentsMargins(0, 8, 0, 0);
        frame->addLayout(root, 1);
    } else {
        setLayout(root);
        root->setContentsMargins(0, 16, 0, 0);
    }
    root->setSpacing(10);
    auto* body = new QHBoxLayout();
    body->setContentsMargins(18, 0, 18, 0);
    auto* card = new GlassCard(this, glassEffect(), isDark);
    auto* contents = new QVBoxLayout(card);
    contents->setContentsMargins(10, 8, 10, 8);

    list_ = new QListWidget(card);
    list_->setObjectName(QStringLiteral("desktopActionOrder"));
    list_->setDragDropMode(QAbstractItemView::InternalMove);
    list_->setDefaultDropAction(Qt::MoveAction);
    list_->setSelectionMode(QAbstractItemView::SingleSelection);
    list_->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    list_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    list_->setAutoFillBackground(false);
    list_->viewport()->setAutoFillBackground(false);
    list_->setStyleSheet(QStringLiteral(
        "QListWidget {border:0;background:transparent;outline:0;}"
        "QListWidget::item {background:transparent;border:0;} QListWidget::item:selected {background:%1;}")
            .arg(colorToCssRgba(tokens.selectedBg)));
    contents->addWidget(list_);
    body->addWidget(card);
    root->addLayout(body, 1);
    populate(settingsActions(current));

    auto* hint = new QLabel(QStringLiteral("* 拖动项目以调整顺序。使用下拉菜单更改每个操作的显示位置。"), this);
    hint->setStyleSheet(QStringLiteral("color:%1;font-size:11px;padding-left:18px;background:transparent;")
                            .arg(colorToCssRgba(tokens.textSecondary)));
    hint->setWordWrap(true);
    root->addWidget(hint);
    auto* footer = new QWidget(this);
    footer->setObjectName(QStringLiteral("desktopActionFooter"));
    footer->setStyleSheet(QStringLiteral("#desktopActionFooter {background:%1;border-top:1px solid %2;}")
                              .arg(colorToCssRgba(tokens.sidebarBg), colorToCssRgba(tokens.rowSeparator)));
    auto* buttons = new QHBoxLayout(footer);
    buttons->setContentsMargins(18, 10, 18, 12);
    auto* reset = new QPushButton(QStringLiteral("恢复默认"), footer);
    reset->setObjectName(QStringLiteral("resetDesktopActions"));
    reset->setStyleSheet(QStringLiteral("border:0;background:transparent;color:%1;padding:4px;")
                             .arg(colorToCssRgba(tokens.focusRing)));
    connect(reset, &QPushButton::clicked, this, [this, original = settingsActions(defaults)] { populate(original); });
    buttons->addWidget(reset);
    buttons->addStretch();
    auto* confirm = new QPushButton(QStringLiteral("确认"), footer);
    confirm->setObjectName(QStringLiteral("confirmDesktopActions"));
    confirm->setStyleSheet(QStringLiteral("background:%1;color:%2;border:0;border-radius:6px;padding:6px 14px;")
                               .arg(colorToCssRgba(tokens.navSelectedBg), colorToCssRgba(tokens.navSelectedFg)));
    connect(confirm, &QPushButton::clicked, this, &DesktopActionOptionsDialog::accept);
    buttons->addWidget(confirm);
    auto* cancel = new QPushButton(QStringLiteral("取消"), footer);
    cancel->setObjectName(QStringLiteral("cancelDesktopActions"));
    connect(cancel, &QPushButton::clicked, this, &DesktopActionOptionsDialog::reject);
    buttons->addWidget(cancel);
    root->addWidget(footer);
}

void DesktopActionOptionsDialog::populate(const DesktopActionGroups& groups) {
    list_->clear();
    const auto tokens = resolveWidgetSurfaceTokens(this, explicitDark(), glassEffect(), glassAccentColor());
    const std::array groupKeys{&groups.alwaysShow, &groups.more, &groups.alwaysHide};
    for (int group = 0; group < int(groupKeys.size()); ++group) {
        for (const auto& key : *groupKeys[group]) {
            auto* item = new QListWidgetItem(list_);
            item->setData(Qt::UserRole, key);
            item->setSizeHint(QSize(340, 43));

            auto* widget = new QWidget(list_);
            widget->setAutoFillBackground(false);
            auto* row = new QHBoxLayout(widget);
            row->setContentsMargins(10, 0, 10, 0);
            row->setSpacing(8);
            row->addWidget(new ActionHandle(widget));
            auto* icon = new DesktopActionButton(key, widget);
            icon->setAttribute(Qt::WA_TransparentForMouseEvents);
            icon->setCursor(Qt::ArrowCursor);
            row->addWidget(icon);
            const auto action = findDesktopAction(key);
            auto* label = new QLabel(action.label, widget);
            if (!action.available) label->setStyleSheet(QStringLiteral("color:%1;background:transparent;").arg(colorToCssRgba(tokens.textDisabled)));
            row->addWidget(label, 1);
            auto* placement = new ActionPlacement(tokens, widget);
            placement->setAccessibleName(action.label);
            placement->setCurrentIndex(group);
            row->addWidget(placement);
            list_->setItemWidget(item, widget);
        }
    }
}

DesktopActionGroups DesktopActionOptionsDialog::selectedActions() const {
    DesktopActionGroups result;
    const std::array groups{&result.alwaysShow, &result.more, &result.alwaysHide};
    for (int index = 0; index < list_->count(); ++index) {
        auto* item = list_->item(index);
        const auto* row = list_->itemWidget(item);
        const auto* placement = row ? row->findChild<QComboBox*>() : nullptr;
        if (placement && placement->currentIndex() >= 0)
            groups[placement->currentIndex()]->append(item->data(Qt::UserRole).toString());
    }
    return result;
}

}  // namespace swooframe::ui
