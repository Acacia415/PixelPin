#include "annotation_subbar.hpp"

#include <algorithm>
#include <array>
#include <cmath>

#include <QComboBox>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QSignalBlocker>
#include <QSlider>

#include "ui/foundation/theme_manager.hpp"
#include "ui/foundation/ui_theme_tokens.hpp"
#include "ui/toolbar/toolbar_fluent_style.hpp"
#include "ui/toolbar/toolbar_item_widgets.hpp"

namespace swooframe::ui {

void AnnotationSubBar::buildWatermarkControls() {
    btnPlainText_ = new SubPillButton(QStringLiteral("文字"), this);
    btnWatermark_ = new SubPillButton(QStringLiteral("水印"), this);
    btnWatermark_->setToolTip(QStringLiteral("水印 Shift+J"));
    btnWatermarkText_ = new SubPillButton(QStringLiteral("设置水印文字…"), this, false);
    btnWatermarkText_->setToolTip(QStringLiteral("点击编辑水印文字与时间变量"));
    btnWatermarkStyle_ = new SubPillButton(QStringLiteral("样式 ▾"), this, false);
    btnWatermarkStyle_->setToolTip(QStringLiteral("不透明度 / 字号 / 间距 / 角度"));
    btnWatermarkOutline_ = new SubPillButton(QStringLiteral("描边"), this);
    btnWatermarkOutline_->setToolTip(QStringLiteral("水印文字对比色描边"));
    textModeDivider_ = new ToolbarDividerWidget(this, 24);
    watermarkPosition_ = new QComboBox(this);
    watermarkPosition_->setFocusPolicy(Qt::NoFocus);
    watermarkPosition_->setToolTip(QStringLiteral("水印位置"));
    watermarkPosition_->setFont(labelFont(9));
    watermarkPosition_->setFixedHeight(24);
    const QStringList positions{QStringLiteral("平铺"), QStringLiteral("右下"), QStringLiteral("左下"),
                                QStringLiteral("右上"), QStringLiteral("左上"), QStringLiteral("顶部居中"),
                                QStringLiteral("底部居中"), QStringLiteral("居中")};
    for (const auto& position : positions) watermarkPosition_->addItem(position);
    int index = layout_->indexOf(btnTextBold_);
    layout_->insertWidget(index++, btnPlainText_);
    layout_->insertWidget(index++, btnWatermark_);
    layout_->insertWidget(index++, textModeDivider_);
    layout_->insertWidget(index++, btnWatermarkText_);
    layout_->insertWidget(index++, watermarkPosition_);
    layout_->insertWidget(index++, btnWatermarkStyle_);
    layout_->insertWidget(index, btnWatermarkOutline_);

    const auto chooseMode = [this](bool watermark) {
        auto next = style_;
        next.watermarkMode = watermark;
        emitUpdatedStyle(next);
    };
    connect(btnPlainText_, &QAbstractButton::clicked, this, [chooseMode]() { chooseMode(false); });
    connect(btnWatermark_, &QAbstractButton::clicked, this, [chooseMode]() { chooseMode(true); });
    connect(btnWatermarkText_, &QAbstractButton::clicked, this, [this]() {
        const auto text = editWatermarkText(window(), effect_, style_.watermark.text);
        if (!text) return;
        auto next = style_;
        next.watermark.text = *text;
        emitUpdatedStyle(next);
    });
    connect(btnWatermarkStyle_, &QAbstractButton::clicked, this, &AnnotationSubBar::openWatermarkStyle);
    connect(btnWatermarkOutline_, &QAbstractButton::clicked, this, [this]() {
        auto next = style_;
        next.watermark.outline = !next.watermark.outline;
        emitUpdatedStyle(next);
    });
    connect(watermarkPosition_, &QComboBox::currentIndexChanged, this, [this](int index) {
        if (index < 0) return;
        auto next = style_;
        next.watermark.position = index;
        emitUpdatedStyle(next);
    });
}

void AnnotationSubBar::syncWatermarkControls(bool active) {
    const bool visible = active && style_.watermarkMode;
    btnPlainText_->setVisible(active);
    btnPlainText_->setSelectedState(!visible);
    btnWatermark_->setVisible(active);
    btnWatermark_->setSelectedState(visible);
    textModeDivider_->setVisible(active);
    for (auto* button : {btnWatermarkText_, btnWatermarkStyle_, btnWatermarkOutline_}) button->setVisible(visible);
    watermarkPosition_->setVisible(visible);
    if (!visible) return;
    const QSignalBlocker blocker(watermarkPosition_);
    watermarkPosition_->setCurrentIndex(style_.watermark.position);
    auto text = style_.watermark.text.trimmed().replace(u'\n', QStringLiteral(" ↵ "));
    if (text.size() > 12) text = text.left(12) + u'…';
    btnWatermarkText_->setLabel(text.isEmpty() ? QStringLiteral("设置水印文字…") : QStringLiteral("文字：%1").arg(text));
    btnWatermarkOutline_->setSelectedState(style_.watermark.outline);
}

void AnnotationSubBar::scaleWatermarkControls() {
    for (auto* button : {btnPlainText_, btnWatermark_, btnWatermarkText_, btnWatermarkStyle_, btnWatermarkOutline_})
        button->setIconScale(scale_);
    textModeDivider_->setIconScale(scale_);
    watermarkPosition_->setFont(labelFont(std::max(8, qRound(9 * scale_))));
    watermarkPosition_->setFixedHeight(qRound(24 * scale_));
}

void AnnotationSubBar::setToolbarColor(const QColor& color) {
    auto next = style_;
    if (activeSlot_ == QStringLiteral("text") && style_.watermarkMode) next.watermark.color = color;
    else next.setQStrokeColor(color);
    emitUpdatedStyle(next);
}

void AnnotationSubBar::openWatermarkStyle() {
    auto* popup = new QWidget(this, Qt::Popup | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint);
    popup->setAttribute(Qt::WA_DeleteOnClose);
    popup->setObjectName(QStringLiteral("watermarkStylePopup"));
    popup->setStyleSheet(watermarkPopupStylesheet(resolveWidgetSurfaceTokens(this, std::nullopt, effect_)));
    auto* grid = new QGridLayout(popup);
    grid->setContentsMargins(12, 10, 12, 10);
    grid->setHorizontalSpacing(8);
    grid->setVerticalSpacing(6);
    struct Control {
        const char* label;
        int minimum, maximum;
        int WatermarkPreferences::*field;
    };
    constexpr std::array fields{
        Control{"不透明度", 10, 100, &WatermarkPreferences::opacity}, Control{"字号", 8, 80, &WatermarkPreferences::fontSize},
        Control{"间距", 0, 100, &WatermarkPreferences::gap}, Control{"旋转角度", 0, 359, nullptr},
    };
    for (int row = 0; row < int(fields.size()); ++row) {
        const auto item = fields[row];
        const int initial = item.field ? style_.watermark.*(item.field) : qRound(style_.watermark.angle);
        auto* title = new QLabel(QString::fromUtf8(item.label), popup);
        auto* slider = new QSlider(Qt::Horizontal, popup);
        slider->setRange(item.minimum, item.maximum);
        slider->setValue(initial);
        slider->setFixedWidth(120);
        auto* number = new QLabel(QString::number(initial), popup);
        number->setFixedWidth(30);
        number->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        grid->addWidget(title, row, 0);
        grid->addWidget(slider, row, 1);
        grid->addWidget(number, row, 2);
        connect(slider, &QSlider::valueChanged, popup, [this, item, number](int value) {
            auto next = style_;
            if (item.field) next.watermark.*(item.field) = value;
            else next.watermark.angle = value;
            number->setText(QString::number(value));
            emitUpdatedStyle(next);
        });
    }
    popup->move(btnWatermarkStyle_->mapToGlobal(QPoint(0, btnWatermarkStyle_->height() + 4)));
    popup->show();
}

}  // namespace swooframe::ui
