#include "ui/workflows/ocr_split_window.hpp"

#include <algorithm>
#include <initializer_list>

#include <QCheckBox>
#include <QComboBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QMouseEvent>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScreen>
#include <QVBoxLayout>
#include <QWindow>

#include "pixelpin/contracts/i_settings_store.hpp"
#include "ui/foundation/ocr_window_preferences.hpp"
#include "ui/toolbar/vector_icon_atlas.hpp"

namespace pixelpin::ui {
namespace {

class OcrTitleBar final : public QWidget {
public:
    explicit OcrTitleBar(QWidget* owner) : QWidget(owner) {}

protected:
    void mousePressEvent(QMouseEvent* event) override {
        auto* handle = window()->windowHandle();
        if (event->button() == Qt::LeftButton && handle && handle->startSystemMove()) event->accept();
        else QWidget::mousePressEvent(event);
    }

    void mouseDoubleClickEvent(QMouseEvent* event) override {
        if (event->button() != Qt::LeftButton) {
            QWidget::mouseDoubleClickEvent(event);
            return;
        }
        if (window()->isMaximized()) window()->showNormal();
        else window()->showMaximized();
        event->accept();
    }
};

class OcrOptionsPopup final : public GlassCard {
public:
    OcrOptionsPopup(OcrSplitWindow* parent, const QString& title, const QString& hint)
        : GlassCard(parent, parent->glassEffect()), body_(new QVBoxLayout(this)) {
        setWindowFlags(Qt::Popup | Qt::FramelessWindowHint);
        body_->setContentsMargins(16, 14, 16, 14);
        body_->setSpacing(12);
        auto* heading = new QLabel(title, this);
        heading->setStyleSheet(QStringLiteral("font-size: 16px; font-weight: 600;"));
        body_->addWidget(heading);
        auto* description = new QLabel(hint, this);
        description->setWordWrap(true);
        description->setMaximumWidth(320);
        description->setStyleSheet(QStringLiteral("color: #737373; font-size: 12px;"));
        body_->addWidget(description);
    }

    QComboBox* addChoice(const QString& label, std::initializer_list<std::pair<QString, int>> values, int current) {
        auto* row = new QHBoxLayout();
        row->addWidget(new QLabel(label, this));
        row->addStretch(1);
        auto* combo = new QComboBox(this);
        for (const auto& [caption, id] : values) combo->addItem(caption, id);
        combo->setCurrentIndex(combo->findData(current));
        row->addWidget(combo);
        body_->addLayout(row);
        return combo;
    }

    QCheckBox* addCheck(const QString& label, bool checked) {
        auto* check = new QCheckBox(label, this);
        check->setChecked(checked);
        body_->addWidget(check);
        return check;
    }

    void openAt(QWidget* anchor) {
        adjustSize();
        auto point = anchor->mapToGlobal(QPoint(0, anchor->height() + 4));
        if (const auto* screen = anchor->screen()) {
            const auto area = screen->availableGeometry();
            point.setX(std::clamp(point.x(), area.left(), std::max(area.left(), area.right() - width() + 1)));
            if (point.y() + height() > area.bottom() + 1)
                point.setY(std::max(area.top(), anchor->mapToGlobal(QPoint()).y() - height() - 4));
        }
        move(point);
        show();
    }

private:
    QVBoxLayout* body_;
};

QPushButton* titleIcon(QWidget* parent, const QString& action, const QString& tip) {
    auto* button = new QPushButton(parent);
    button->setIcon(QIcon(renderCaptureActionPixmap(action, 18)));
    button->setIconSize(QSize(18, 18));
    button->setFixedWidth(30);
    button->setToolTip(tip);
    button->setAccessibleName(tip);
    return button;
}

}  // namespace

QWidget* OcrSplitWindow::buildTitleBar() {
    auto* host = new OcrTitleBar(this);
    auto* title = new QHBoxLayout(host);
    title->setContentsMargins(12, 7, 7, 7);
    title->setSpacing(8);
    title->addWidget(new QLabel(QStringLiteral("PixelPin 文字识别"), host));
    title->addStretch(1);

    auto* layoutButton = titleIcon(host, QStringLiteral("image_edit"), QStringLiteral("布局"));
    auto* copyOptionsButton = titleIcon(host, QStringLiteral("more"), QStringLiteral("设置"));
    layoutButton->setObjectName(QStringLiteral("ocrLayoutOptionsButton"));
    copyOptionsButton->setObjectName(QStringLiteral("ocrCopyOptionsButton"));
    title->addWidget(layoutButton);
    title->addWidget(copyOptionsButton);
    showOriginalCheck_ = new QCheckBox(QStringLiteral("显示原图"), host);
    showOriginalCheck_->setChecked(true);
    title->addWidget(showOriginalCheck_);

    topmostButton_ = titleIcon(host, QStringLiteral("pin"), QStringLiteral("置顶"));
    topmostButton_->setCheckable(true);
    topmostButton_->setChecked(true);
    title->addWidget(topmostButton_);
    const auto captionButton = [&](const QString& label, const QString& tip) {
        auto* button = new QPushButton(label, host);
        button->setFixedWidth(30);
        button->setToolTip(tip);
        button->setAccessibleName(tip);
        title->addWidget(button);
        return button;
    };
    connect(captionButton(QStringLiteral("−"), QStringLiteral("最小化")), &QPushButton::clicked, this, &QWidget::showMinimized);
    connect(captionButton(QStringLiteral("□"), QStringLiteral("最大化/还原")), &QPushButton::clicked, this, [this] {
        if (isMaximized()) showNormal();
        else showMaximized();
    });
    connect(captionButton(QStringLiteral("×"), QStringLiteral("关闭")), &QPushButton::clicked, this, &QDialog::close);

    auto* layoutOptions = new OcrOptionsPopup(this, QStringLiteral("文本布局"),
                                               QStringLiteral("更改布局会从原始识别结果重新生成文本。"));
    layoutCombo_ = layoutOptions->addChoice(QStringLiteral("段落"),
        {{QStringLiteral("智能分段"), 0}, {QStringLiteral("合并换行"), 1}, {QStringLiteral("保留换行"), 2}}, layoutMode_);
    layoutCombo_->setObjectName(QStringLiteral("ocrLayoutCombo"));
    removeSpacesCheck_ = layoutOptions->addCheck(QStringLiteral("移除空格"), removeSpaces_);
    punctuationCombo_ = layoutOptions->addChoice(QStringLiteral("标点"),
        {{QStringLiteral("保持原样"), 0}, {QStringLiteral("英文符号"), 1}, {QStringLiteral("中文和日文符号"), 2}}, punctuationMode_);
    punctuationCombo_->setObjectName(QStringLiteral("ocrPunctuationCombo"));
    verticalCombo_ = layoutOptions->addChoice(QStringLiteral("竖排方向"),
        {{QStringLiteral("从右到左"), 0}, {QStringLiteral("从左到右"), 1}}, verticalOrder_);
    verticalCombo_->setObjectName(QStringLiteral("ocrVerticalOrderCombo"));
    fontSizeCombo_ = layoutOptions->addChoice(QStringLiteral("文字大小"),
        {{QStringLiteral("小"), -1}, {QStringLiteral("中"), 0}, {QStringLiteral("大"), 1}}, fontSizeLevel_);
    highlightCheck_ = layoutOptions->addCheck(QStringLiteral("高亮选定文字"), highlightSelection_);

    auto* copyOptions = new OcrOptionsPopup(this, QStringLiteral("复制与窗口"),
                                            QStringLiteral("下次直接复制将跳过文字识别确认窗口。"));
    closeAfterAllCheck_ = copyOptions->addCheck(QStringLiteral("复制全部文本后关闭"), closeAfterAll_);
    closeAfterSelectionCheck_ = copyOptions->addCheck(QStringLiteral("复制选定文本后关闭"), closeAfterSelection_);
    copyOnCloseCheck_ = copyOptions->addCheck(QStringLiteral("关闭窗口时复制文本"), copyOnClose_);
    closeSourceCheck_ = copyOptions->addCheck(QStringLiteral("复制后关闭来源贴图"), false);
    closeSourceCheck_->setObjectName(QStringLiteral("ocrCloseSourcePin"));
    closeSourceCheck_->hide();

    connect(layoutButton, &QPushButton::clicked, this, [layoutOptions, layoutButton] { layoutOptions->openAt(layoutButton); });
    connect(copyOptionsButton, &QPushButton::clicked, this, [copyOptions, copyOptionsButton] { copyOptions->openAt(copyOptionsButton); });
    connect(layoutCombo_, &QComboBox::currentIndexChanged, this, [this](int index) {
        if (index < 0) return;
        setParagraphLayoutMode(layoutCombo_->itemData(index).toInt());
        saveWindowOption(QStringLiteral("layout"), layoutMode_);
    });
    connect(punctuationCombo_, &QComboBox::currentIndexChanged, this, [this](int index) {
        if (index < 0) return;
        punctuationMode_ = punctuationCombo_->itemData(index).toInt();
        saveWindowOption(QStringLiteral("punctuation"), punctuationMode_);
        if (currentResult_.ok) rebuildFormattedDocument();
    });
    connect(verticalCombo_, &QComboBox::currentIndexChanged, this, [this](int index) {
        if (index < 0) return;
        verticalOrder_ = verticalCombo_->itemData(index).toInt();
        saveWindowOption(QStringLiteral("vertical_order"), verticalOrder_);
        imagePane_->textLayer().setVerticalOrder(verticalOrder_);
        imagePane_->update();
        if (currentResult_.ok) rebuildFormattedDocument();
    });
    connect(fontSizeCombo_, &QComboBox::currentIndexChanged, this, [this](int index) {
        if (index < 0) return;
        fontSizeLevel_ = fontSizeCombo_->itemData(index).toInt();
        saveWindowOption(QStringLiteral("font_size"), fontSizeLevel_);
        applyTextFont();
    });
    connect(highlightCheck_, &QCheckBox::toggled, this, [this](bool checked) {
        highlightSelection_ = checked;
        saveWindowOption(QStringLiteral("highlight_selection"), checked);
        if (!checked) imagePane_->setHighlightIndices({});
        applyEditorExtraSelections();
    });
    connect(removeSpacesCheck_, &QCheckBox::toggled, this, [this](bool checked) {
        setRemoveSpaces(checked);
        if (windowPreferencesStore_) {
            auto settings = windowPreferencesStore_->current();
            settings.ocr_remove_spaces = checked;
            (void)windowPreferencesStore_->save(settings);
        }
    });
    connect(showOriginalCheck_, &QCheckBox::toggled, this, [this](bool checked) {
        setShowOriginalPane(checked);
        saveWindowOption(QStringLiteral("show_original"), checked);
    });
    connect(topmostButton_, &QPushButton::toggled, this, [this](bool checked) {
        setTopmostWindow(checked);
        saveWindowOption(QStringLiteral("topmost"), checked);
    });
    const auto bindCopyFlag = [this](QCheckBox* control, bool OcrSplitWindow::*field, const QString& key) {
        connect(control, &QCheckBox::toggled, this, [this, field, key](bool checked) {
            this->*field = checked;
            saveWindowOption(key, checked);
        });
    };
    bindCopyFlag(closeAfterAllCheck_, &OcrSplitWindow::closeAfterAll_, QStringLiteral("close_after_all"));
    bindCopyFlag(closeAfterSelectionCheck_, &OcrSplitWindow::closeAfterSelection_, QStringLiteral("close_after_selection"));
    bindCopyFlag(copyOnCloseCheck_, &OcrSplitWindow::copyOnClose_, QStringLiteral("copy_on_close"));
    connect(closeSourceCheck_, &QCheckBox::toggled, this, [this](bool checked) {
        saveWindowOption(QStringLiteral("close_source_pin"), checked);
    });
    return host;
}

void OcrSplitWindow::applyTextFont() {
    auto family = QString::fromStdString(settings_.theme_font);
    for (const auto ch : {u'"', u';', u'\\', u'\n', u'\r'}) family.remove(ch);
    const int pixels = 16 + fontSizeLevel_ * 4;
    const QString style = QStringLiteral(
        "QPlainTextEdit#ocrResultEditor { background:white; color:#202020; border:0; padding:0;"
        " font-family:\"%1\"; font-size:%2px; }").arg(family).arg(pixels);
    editor_->setStyleSheet(style);
    QFont font(family);
    font.setPixelSize(pixels);
    editor_->setFont(font);
}

void OcrSplitWindow::saveWindowOption(const QString& key, const QJsonValue& value) {
    if (windowPreferencesStore_ && !saveOcrWindowPreference(windowPreferencesStore_, key, value))
        statusLabel_->setText(QStringLiteral("OCR 窗口偏好未保存"));
}

}  // namespace pixelpin::ui
