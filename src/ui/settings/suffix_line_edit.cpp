#include "ui/settings/suffix_line_edit.hpp"

#include <algorithm>

#include <QComboBox>
#include <QPainter>
#include <QSignalBlocker>
#include <QStyle>

#include "ui/foundation/ui_theme_tokens.hpp"

namespace swooframe::ui {
namespace {

class SuffixSeparator final : public QWidget {
public:
    using QWidget::QWidget;

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter painter(this);
        painter.setPen(resolveWidgetSurfaceTokens(this).rowSeparator);
        painter.drawLine(0, 0, 0, height() - 1);
    }
};

}  // namespace

SuffixLineEdit::SuffixLineEdit(const QStringList& suffixes)
    : selector_(new QComboBox(this)), separator_(new SuffixSeparator(this)) {
    selector_->setObjectName(QStringLiteral("imageFormatPicker"));
    selector_->setProperty("settingsInternalControl", true);
    selector_->setCursor(Qt::ArrowCursor);
    selector_->setFocusPolicy(Qt::NoFocus);
    selector_->setFixedWidth(76);
    for (const auto& suffix : suffixes) {
        selector_->addItem(u'.' + suffix);
        selector_->setItemData(selector_->count() - 1, Qt::AlignCenter, Qt::TextAlignmentRole);
    }
    selector_->setStyleSheet(QStringLiteral(
        "QComboBox#imageFormatPicker { background:transparent;border:0;border-radius:0;padding:0 8px; }"
        "QComboBox#imageFormatPicker::drop-down { background:transparent;border:0;width:10px; }"));
    separator_->setAttribute(Qt::WA_TransparentForMouseEvents);
    connect(selector_, &QComboBox::currentIndexChanged, this, [this](int index) {
        if (index >= 0) emit suffixSelected(selector_->itemText(index).mid(1));
    });
    connect(this, &QLineEdit::textChanged, this, &SuffixLineEdit::syncSuffix);
    syncSuffix();
    updateSelectorGeometry();
}

void SuffixLineEdit::syncSuffix() {
    auto name = text();
    name.replace(u'\\', u'/');
    name = name.section(u'/', -1);
    const auto position = name.lastIndexOf(u'.');
    const auto suffix = position > 0 && position + 1 < name.size() ? name.mid(position).toLower() : QString{};
    const QSignalBlocker blocked(selector_);
    selector_->setCurrentIndex(selector_->findText(suffix, Qt::MatchExactly));
}

void SuffixLineEdit::resizeEvent(QResizeEvent* event) {
    QLineEdit::resizeEvent(event);
    updateSelectorGeometry();
}

void SuffixLineEdit::updateSelectorGeometry() {
    const int frame = std::max(0, style()->pixelMetric(QStyle::PM_DefaultFrameWidth, nullptr, this));
    const int inside = std::max(1, height() - 2 * frame);
    const int selectorLeft = width() - frame - selector_->width();
    selector_->setGeometry(selectorLeft, frame, selector_->width(), inside);
    const int lineHeight = std::max(1, inside - 8);
    separator_->setGeometry(selectorLeft - 2, frame + (inside - lineHeight) / 2, 1, lineHeight);
    setTextMargins(0, 0, selector_->width() + 6, 0);
}

}  // namespace swooframe::ui
