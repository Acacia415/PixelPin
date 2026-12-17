#include "ui/workflows/translation_window.hpp"

#include <algorithm>
#include <utility>

#include <QApplication>
#include <QClipboard>
#include <QCloseEvent>
#include <QComboBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QPainter>
#include <QProgressBar>
#include <QPushButton>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QStackedWidget>
#include <QTextBrowser>
#include <QTextDocument>
#include <QVBoxLayout>
#include <QtMath>

#include "ui/overlay/overlay_translate_layer.hpp"
#include "ui/toolbar/toolbar_item_widgets.hpp"
#include "ui/workflows/translation_worker.hpp"

namespace swooframe::ui {
namespace {

using contracts::TranslatedBlock;
using contracts::TranslationOutcome;

QString bilingualHtml(const TranslationOutcome& outcome) {
    QString html = QStringLiteral("<html><body style='font-family:Microsoft YaHei UI;font-size:14px'>");
    for (const auto& block : outcome.blocks) {
        html += QStringLiteral("<p style='color:#586676;margin-bottom:4px'>%1</p>"
                               "<p style='margin-top:0;margin-bottom:18px'>%2</p>")
                    .arg(QString::fromStdString(block.sourceText).toHtmlEscaped(),
                         QString::fromStdString(block.translatedText).toHtmlEscaped());
    }
    if (outcome.blocks.empty()) html += QString::fromStdString(outcome.fullTranslatedText).toHtmlEscaped();
    return html + QStringLiteral("</body></html>");
}

bool canShowOverlay(const QImage& source, const TranslationOutcome& outcome) {
    if (hasRenderedTranslation(source.size(), outcome)) return true;
    const contracts::PixelRect image{0, 0, source.width(), source.height()};
    return std::ranges::any_of(outcome.blocks, [&](const TranslatedBlock& block) {
        return !block.translatedText.empty() && image.intersection(block.bounds).has_value();
    });
}

QImage bilingualPinImage(const QImage& source, const TranslationOutcome& outcome) {
    const auto left = source.scaled(960, 900, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    QTextDocument document;
    document.setHtml(bilingualHtml(outcome));
    document.setTextWidth(460);
    const int height = std::min(8192, std::max(left.height(), qCeil(document.size().height())) + 32);
    QImage image(left.width() + 508, height, QImage::Format_ARGB32);
    image.fill(QColor(QStringLiteral("#f8fafc")));
    QPainter painter(&image);
    painter.drawImage(16, 16, left);
    painter.translate(left.width() + 32, 16);
    document.drawContents(&painter);
    return image;
}

void selectValue(QComboBox& combo, const std::string& value) {
    const auto index = combo.findData(QString::fromStdString(value));
    combo.setCurrentIndex(std::max(0, index));
}

}  // namespace

TranslationWindow::TranslationWindow(contracts::ImageBuffer source, const contracts::SettingsData& settings,
                                     TranslationWorker& worker, QWidget* parent)
    : GlassDialog(parent, QString::fromStdString(settings.glass_effect)),
      worker_(worker), source_(std::move(source)),
      sourceImage_(source_.data(), source_.width(), source_.height(), source_.stride(), QImage::Format_RGBA8888) {
    setObjectName(QStringLiteral("translationWindow"));
    setWindowTitle(QStringLiteral("Swooframe · 截图翻译"));
    setAttribute(Qt::WA_DeleteOnClose);
    setMinimumSize(680, 420);
    resize(850, 620);

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(20, 18, 20, 18);
    auto* heading = new QLabel(QStringLiteral("截图翻译"), this);
    heading->setStyleSheet(QStringLiteral("font-size:22px;font-weight:600;"));
    root->addWidget(heading);

    auto* controls = new QHBoxLayout();
    engine_ = new QComboBox(this);
    engine_->setAccessibleName(QStringLiteral("翻译引擎"));
    engine_->addItem(QStringLiteral("本地 Ollama"), QStringLiteral("local"));
    engine_->addItem(QStringLiteral("有道图片翻译"), QStringLiteral("youdao"));
    engine_->addItem(QStringLiteral("百度图片翻译"), QStringLiteral("baidu"));
    engine_->addItem(QStringLiteral("自有 AI 接口"), QStringLiteral("ai"));

    target_ = new QComboBox(this);
    target_->setAccessibleName(QStringLiteral("目标语言"));
    static constexpr std::pair<const char*, const char*> languages[] = {
        {"zh-CHS", "简体中文"}, {"zh-CHT", "繁体中文"}, {"en", "英语 (English)"},
        {"ja", "日语 (日本語)"}, {"ko", "韩语 (한국어)"}, {"fr", "法语 (Français)"},
        {"de", "德语 (Deutsch)"}, {"es", "西班牙语 (Español)"}, {"ru", "俄语 (Русский)"},
    };
    for (const auto& [code, label] : languages) target_->addItem(QString::fromUtf8(label), QString::fromLatin1(code));

    mode_ = new QComboBox(this);
    mode_->setAccessibleName(QStringLiteral("译文显示方式"));
    mode_->addItem(QStringLiteral("原图覆盖"), QStringLiteral("overlay"));
    mode_->addItem(QStringLiteral("双语对照"), QStringLiteral("bilingual"));

    for (auto* combo : {engine_, target_, mode_}) controls->addWidget(combo);
    retry_ = new CaptureActionButton(QStringLiteral("refresh"), QStringLiteral("重新翻译"), {}, this);
    retry_->setAccessibleName(QStringLiteral("重新翻译"));
    controls->addWidget(retry_);
    root->addLayout(controls);

    status_ = new QLabel(this);
    status_->setObjectName(QStringLiteral("translationStatus"));
    status_->setTextFormat(Qt::PlainText);
    status_->setWordWrap(true);
    root->addWidget(status_);
    progress_ = new QProgressBar(this);
    progress_->setRange(0, 0);
    progress_->setTextVisible(false);
    progress_->setFixedHeight(3);
    root->addWidget(progress_);

    views_ = new QStackedWidget(this);
    auto* scroll = new QScrollArea(views_);
    preview_ = new QLabel(scroll);
    preview_->setObjectName(QStringLiteral("translationImage"));
    preview_->setAlignment(Qt::AlignTop | Qt::AlignHCenter);
    scroll->setWidget(preview_);
    scroll->setWidgetResizable(true);
    views_->addWidget(scroll);
    bilingual_ = new QTextBrowser(views_);
    bilingual_->setObjectName(QStringLiteral("bilingualTranslation"));
    bilingual_->setOpenExternalLinks(false);
    views_->addWidget(bilingual_);
    root->addWidget(views_, 1);

    auto* footer = new QHBoxLayout();
    auto* setup = new QPushButton(QStringLiteral("翻译设置"), this);
    footer->addWidget(setup);
    footer->addStretch();
    copy_ = new CaptureActionButton(QStringLiteral("copy"), QStringLiteral("复制译文"), {}, this);
    pin_ = new CaptureActionButton(QStringLiteral("pin"), QStringLiteral("转为桌面贴图"), {}, this);
    copy_->setAccessibleName(QStringLiteral("复制译文"));
    pin_->setAccessibleName(QStringLiteral("转为桌面贴图"));
    footer->addWidget(copy_);
    footer->addWidget(pin_);
    root->addLayout(footer);
    previewTimer_.setInterval(32);
    previewTimer_.setSingleShot(true);

    connect(engine_, &QComboBox::currentIndexChanged, this, &TranslationWindow::startTranslation);
    connect(target_, &QComboBox::currentIndexChanged, this, &TranslationWindow::startTranslation);
    connect(mode_, &QComboBox::currentIndexChanged, this, &TranslationWindow::renderResult);
    connect(retry_, &QAbstractButton::clicked, this, &TranslationWindow::startTranslation);
    connect(&previewTimer_, &QTimer::timeout, this, &TranslationWindow::renderResult);
    connect(setup, &QPushButton::clicked, this, &TranslationWindow::settingsRequested);
    connect(copy_, &QAbstractButton::clicked, this, [this] {
        if (completed_) QApplication::clipboard()->setText(QString::fromStdString(outcome_.fullTranslatedText));
    });
    connect(pin_, &QAbstractButton::clicked, this, [this] {
        if (!completed_) return;
        const bool overlay = mode_->currentData() == QStringLiteral("overlay") && canShowOverlay(sourceImage_, outcome_);
        emit pinRequested(overlay ? renderTranslationOverlay(sourceImage_, outcome_)
                                  : bilingualPinImage(sourceImage_, outcome_));
    });

    applySettings(settings);
    status_->setText(QStringLiteral("准备翻译"));
}

TranslationWindow::~TranslationWindow() {
    cancelTranslation();
}

void TranslationWindow::reject() {
    close();
}

void TranslationWindow::closeEvent(QCloseEvent* event) {
    cancelTranslation();
    event->accept();
}

void TranslationWindow::cancelTranslation() {
    if (request_) request_->request_stop();
    request_.reset();
    previewTimer_.stop();
}

void TranslationWindow::setBusy(bool busy) {
    engine_->setEnabled(!busy);
    target_->setEnabled(!busy);
    retry_->setEnabled(!busy);
    progress_->setVisible(busy);
    copy_->setEnabled(!busy && completed_);
    pin_->setEnabled(!busy && completed_);
}

void TranslationWindow::showImage(const QImage& image) {
    preview_->setPixmap(QPixmap::fromImage(image).scaledToWidth(std::min(760, image.width()), Qt::SmoothTransformation));
    views_->setCurrentIndex(0);
}

void TranslationWindow::applySettings(const contracts::SettingsData& settings) {
    settings_ = settings;
    const QSignalBlocker engineSignals(engine_), targetSignals(target_), modeSignals(mode_);
    selectValue(*engine_, settings.translate_provider);
    selectValue(*target_, settings.translate_target_lang);
    selectValue(*mode_, settings.translate_display_mode);
    const bool visible = isVisible();
    setGlassEffect(QString::fromStdString(settings.glass_effect));
    setWindowFlag(Qt::WindowStaysOnTopHint, settings.translate_topmost);
    if (visible) show();
    cancelTranslation();
    outcome_ = {};
    completed_ = false;
    setBusy(false);
    showImage(sourceImage_);
    status_->setText(QStringLiteral("设置已更新，请点击重新翻译。"));
}

void TranslationWindow::startTranslation() {
    cancelTranslation();
    outcome_ = {};
    completed_ = false;
    showImage(sourceImage_);
    setBusy(true);
    status_->setText(QStringLiteral("正在识别并翻译…"));
    settings_.translate_provider = engine_->currentData().toString().toStdString();
    settings_.translate_target_lang = target_->currentData().toString().toStdString();
    request_ = worker_.submit(*this, source_, settings_, [this](TranslationOutcome result) {
        cancelTranslation();
        outcome_ = std::move(result);
        completed_ = outcome_.ok && (!outcome_.blocks.empty() || !outcome_.fullTranslatedText.empty()
                                      || hasRenderedTranslation(sourceImage_.size(), outcome_));
        setBusy(false);
        if (completed_) {
            renderResult();
        } else {
            showImage(sourceImage_);
            status_->setText(outcome_.errorMessage.empty() ? QStringLiteral("翻译失败，已保留原图")
                                                          : QString::fromStdString(outcome_.errorMessage));
        }
    }, [this](const TranslatedBlock& block) { receiveBlock(block); });
    if (!request_) {
        setBusy(false);
        status_->setText(QStringLiteral("没有可翻译的图像"));
    }
}

void TranslationWindow::receiveBlock(const TranslatedBlock& block) {
    const auto found = std::ranges::find(outcome_.blocks, block.blockIndex, &TranslatedBlock::blockIndex);
    if (found != outcome_.blocks.end()) *found = block;
    else outcome_.blocks.push_back(block);
    if (!previewTimer_.isActive()) previewTimer_.start();
}

void TranslationWindow::renderResult() {
    if (!completed_ && outcome_.blocks.empty() && outcome_.fullTranslatedText.empty()) return;
    const bool wantsOverlay = mode_->currentData() == QStringLiteral("overlay");
    const bool overlay = wantsOverlay && canShowOverlay(sourceImage_, outcome_);
    if (overlay) {
        showImage(renderTranslationOverlay(sourceImage_, outcome_));
    } else {
        bilingual_->setHtml(bilingualHtml(outcome_));
        views_->setCurrentIndex(1);
    }
    if (!completed_) return;
    status_->setText(wantsOverlay && !overlay
        ? QStringLiteral("当前结果没有文字坐标，已显示双语对照。")
        : QStringLiteral("%1 · %2").arg(engine_->currentText(), target_->currentText()));
}

}  // namespace swooframe::ui
