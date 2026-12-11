#include "ui/workflows/ocr_split_window.hpp"

#include <algorithm>
#include <cstring>

#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QFrame>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QShortcut>
#include <QSignalBlocker>
#include <QSizeGrip>
#include <QSplitter>
#include <QStackedWidget>
#include <QTextBlock>
#include <QTextCursor>
#include <QTextEdit>
#include <QVBoxLayout>

#include "ui/foundation/theme_manager.hpp"
#include "ui/foundation/ocr_application_language.hpp"
#include "ui/overlay/selection_info_bar.hpp"

namespace pixelpin::ui {

namespace {

QImage imageFromOcrBuffer(const contracts::ImageBuffer& buf) {
    if (buf.empty()) return {};
    const QImage view(buf.data(), buf.width(), buf.height(), buf.stride(), QImage::Format_RGBA8888);
    return view.copy();
}

}  // namespace

OcrSplitWindow::OcrSplitWindow(
    const contracts::ImageBuffer& imageBuffer,
    const contracts::SettingsData& settings,
    contracts::IOcrEngine* ocrEngine,
    std::optional<contracts::OcrResult> cachedResult,
    QWidget* parent)
    : GlassDialog(parent, QString::fromStdString(settings.glass_effect)),
      sourceBuffer_(imageBuffer),
      sourceImage_(imageFromOcrBuffer(imageBuffer)),
      settings_(settings),
      layoutMode_(std::clamp(settings.ocr_layout, 0, 2)),
      removeSpaces_(settings.ocr_remove_spaces) {
    setObjectName(QStringLiteral("ocrSplitWindow"));
    setWindowTitle(QStringLiteral("PixelPin 文字识别"));
    setWindowFlags(Qt::Window | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint);
    setMinimumSize(560, 320);
    resize(900, 520);
    setOcrEngine(ocrEngine);

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(1, 1, 1, 1);
    root->setSpacing(0);

    auto* titleHost = new QWidget(this);
    auto* titleRow = new QHBoxLayout(titleHost);
    titleRow->setContentsMargins(12, 7, 7, 7);
    titleRow->setSpacing(8);
    auto* titleLbl = new QLabel(QStringLiteral("PixelPin 文字识别"), titleHost);
    titleLbl->setFont(labelFont(10.0, true));
    titleRow->addWidget(titleLbl);
    titleRow->addStretch(1);

    layoutCombo_ = new QComboBox(titleHost);
    layoutCombo_->setObjectName(QStringLiteral("ocrLayoutCombo"));
    layoutCombo_->addItem(QStringLiteral("智能分段"), 0);
    layoutCombo_->addItem(QStringLiteral("合并换行"), 1);
    layoutCombo_->addItem(QStringLiteral("保留换行"), 2);
    layoutCombo_->setCurrentIndex(layoutMode_);
    titleRow->addWidget(layoutCombo_);

    removeSpacesCheck_ = new QCheckBox(QStringLiteral("移除空格"), titleHost);
    removeSpacesCheck_->setChecked(removeSpaces_);
    titleRow->addWidget(removeSpacesCheck_);

    showOriginalCheck_ = new QCheckBox(QStringLiteral("显示原图"), titleHost);
    showOriginalCheck_->setChecked(true);
    titleRow->addWidget(showOriginalCheck_);

    topmostButton_ = new QPushButton(QStringLiteral("置顶"), titleHost);
    topmostButton_->setCheckable(true);
    topmostButton_->setChecked(true);
    titleRow->addWidget(topmostButton_);

    auto* closeBtn = new QPushButton(QStringLiteral("×"), titleHost);
    closeBtn->setFixedWidth(30);
    connect(closeBtn, &QPushButton::clicked, this, &QDialog::close);
    titleRow->addWidget(closeBtn);
    root->addWidget(titleHost);

    splitter_ = new QSplitter(Qt::Horizontal, this);
    splitter_->setChildrenCollapsible(false);

    sourcePane_ = new QWidget(splitter_);
    auto* srcLayout = new QVBoxLayout(sourcePane_);
    srcLayout->setContentsMargins(12, 8, 6, 10);
    auto* srcHeader = new QHBoxLayout();
    srcHeader->addWidget(new QLabel(QStringLiteral("原始图像"), sourcePane_));
    srcHeader->addStretch(1);
    auto* qrScanBtn = new QPushButton(QStringLiteral("识别二维码"), sourcePane_);
    connect(qrScanBtn, &QPushButton::clicked, this, [this]() {
        if (!ocrEngine_ || sourceBuffer_.empty()) return;
        currentResult_.qrCodes = ocrEngine_->scanQrCodes(sourceBuffer_);
        imagePane_->setOcrResult(currentResult_);
        if (!currentResult_.qrCodes.empty()) {
            showReferenceBanner(QString::fromStdString(currentResult_.qrCodes.front().payload), true);
        }
    });
    srcHeader->addWidget(qrScanBtn);
    srcLayout->addLayout(srcHeader);

    imagePane_ = new OcrImagePane(sourceImage_, sourcePane_);
    srcLayout->addWidget(imagePane_, 1);

    referenceCard_ = new QFrame(sourcePane_);
    referenceCard_->setStyleSheet(QStringLiteral("background: #edf6ff; border: 1px solid #bfdbfe; border-radius: 6px;"));
    auto* refRow = new QHBoxLayout(referenceCard_);
    refRow->setContentsMargins(8, 5, 8, 5);
    referenceLabel_ = new QLabel(referenceCard_);
    referenceLabel_->setWordWrap(true);
    refRow->addWidget(referenceLabel_, 1);
    auto* refCopyBtn = new QPushButton(QStringLiteral("复制内容"), referenceCard_);
    connect(refCopyBtn, &QPushButton::clicked, this, [this]() {
        if (activeReferencePayload_.isEmpty()) return;
        if (auto* cb = QApplication::clipboard()) cb->setText(activeReferencePayload_);
        emit textCopied(activeReferencePayload_);
    });
    refRow->addWidget(refCopyBtn);
    referenceCard_->hide();
    srcLayout->addWidget(referenceCard_);
    splitter_->addWidget(sourcePane_);

    auto* rightPane = new QWidget(splitter_);
    auto* rightLayout = new QVBoxLayout(rightPane);
    rightLayout->setContentsMargins(6, 8, 12, 10);

    auto* resHeader = new QHBoxLayout();
    resHeader->addWidget(new QLabel(QStringLiteral("识别结果"), rightPane));
    resHeader->addStretch(1);
    statusLabel_ = new QLabel(QStringLiteral("就绪"), rightPane);
    statusLabel_->setStyleSheet(QStringLiteral("font-size: 12px; color: #64748b;"));
    resHeader->addWidget(statusLabel_);
    auto* findBtn = new QPushButton(QStringLiteral("查找 (Ctrl+F)"), rightPane);
    connect(findBtn, &QPushButton::clicked, this, &OcrSplitWindow::openFindBar);
    resHeader->addWidget(findBtn);
    rightLayout->addLayout(resHeader);

    findBar_ = new QWidget(rightPane);
    findBar_->setObjectName(QStringLiteral("ocrFindBar"));
    auto* findRow = new QHBoxLayout(findBar_);
    findRow->setContentsMargins(0, 2, 0, 4);
    findRow->setSpacing(6);
    findInput_ = new QLineEdit(findBar_);
    findInput_->setObjectName(QStringLiteral("ocrFindInput"));
    findInput_->setPlaceholderText(QStringLiteral("在识别文本中查找..."));
    findCountLabel_ = new QLabel(QStringLiteral("0/0"), findBar_);
    auto* prevFindBtn = new QPushButton(QStringLiteral("↑"), findBar_);
    auto* nextFindBtn = new QPushButton(QStringLiteral("↓"), findBar_);
    auto* closeFindBtn = new QPushButton(QStringLiteral("×"), findBar_);
    prevFindBtn->setFixedWidth(28); nextFindBtn->setFixedWidth(28); closeFindBtn->setFixedWidth(28);
    findRow->addWidget(findInput_, 1);
    findRow->addWidget(findCountLabel_);
    findRow->addWidget(prevFindBtn);
    findRow->addWidget(nextFindBtn);
    findRow->addWidget(closeFindBtn);
    findBar_->hide();
    rightLayout->addWidget(findBar_);

    rightStack_ = new QStackedWidget(rightPane);
    editor_ = new QPlainTextEdit(rightStack_);
    editor_->setObjectName(QStringLiteral("ocrResultEditor"));
    editor_->setAccessibleName(QStringLiteral("可编辑的识别结果"));
    editor_->setStyleSheet(QStringLiteral("QPlainTextEdit { background: white; border: 1px solid #e2e8f0; border-radius: 6px; padding: 10px; }"));
    rightStack_->addWidget(editor_);

    auto* emptyPage = new QLabel(QStringLiteral("未识别到文字，可切换语言重试"), rightStack_);
    emptyPage->setAlignment(Qt::AlignCenter);
    rightStack_->addWidget(emptyPage);
    rightLayout->addWidget(rightStack_, 1);

    auto* copyRow = new QHBoxLayout();
    auto* linkHint = new QLabel(QStringLiteral("支持左图划词与右文双向联动高亮"), rightPane);
    linkHint->setObjectName(QStringLiteral("ocrLinkedSelectionHint"));
    copyRow->addWidget(linkHint);
    copyRow->addStretch(1);
    copyButton_ = new QPushButton(QStringLiteral("复制文本"), rightPane);
    copyButton_->setObjectName(QStringLiteral("primary"));
    connect(copyButton_, &QPushButton::clicked, this, &OcrSplitWindow::copyActiveText);
    copyRow->addWidget(copyButton_);
    rightLayout->addLayout(copyRow);

    splitter_->addWidget(rightPane);
    splitter_->setSizes({370, 510});
    root->addWidget(splitter_, 1);

    auto* footer = new QHBoxLayout();
    footer->setContentsMargins(12, 8, 8, 8);
    directCopySwitch_ = new ToggleSwitchWidget(QStringLiteral("下次直接复制"), false, this);
    footer->addWidget(directCopySwitch_);
    footer->addWidget(new QLabel(QStringLiteral("下次直接复制"), this));
    closeSourceCheck_ = new QCheckBox(QStringLiteral("复制后关闭来源贴图"), this);
    closeSourceCheck_->setObjectName(QStringLiteral("ocrCloseSourcePin"));
    closeSourceCheck_->hide();
    footer->addWidget(closeSourceCheck_);
    footer->addStretch(1);
    languageLabel_ = new QLabel(QStringLiteral("识别语言"), this);
    footer->addWidget(languageLabel_);
    languageCombo_ = new QComboBox(this);
    refreshRecognitionLanguages();
    footer->addWidget(languageCombo_);
    footer->addWidget(new QSizeGrip(this));
    root->addLayout(footer);

    auto* findSc = new QShortcut(QKeySequence::Find, this);
    connect(findSc, &QShortcut::activated, this, &OcrSplitWindow::openFindBar);

    connect(layoutCombo_, &QComboBox::currentIndexChanged, this, [this](int idx) {
        setParagraphLayoutMode(layoutCombo_->itemData(idx).toInt());
    });
    connect(removeSpacesCheck_, &QCheckBox::toggled, this, &OcrSplitWindow::setRemoveSpaces);
    connect(showOriginalCheck_, &QCheckBox::toggled, this, &OcrSplitWindow::setShowOriginalPane);
    connect(topmostButton_, &QPushButton::toggled, this, &OcrSplitWindow::setTopmostWindow);
    connect(languageCombo_, &QComboBox::currentIndexChanged, this, [this](int) { runRecognition(); });

    connect(findInput_, &QLineEdit::textChanged, this, [this](const QString& q) { findMatches(q, false); });
    connect(nextFindBtn, &QPushButton::clicked, this, [this]() { findMatches(findInput_->text(), false); });
    connect(prevFindBtn, &QPushButton::clicked, this, [this]() { findMatches(findInput_->text(), true); });
    connect(closeFindBtn, &QPushButton::clicked, this, &OcrSplitWindow::closeFindBar);

    connect(imagePane_, &OcrImagePane::selectionChanged, this, &OcrSplitWindow::onImageSelectionChanged);
    connect(imagePane_, &OcrImagePane::positionClicked, this, [this](int cellIdx) {
        if (cellIdx >= 0 && static_cast<std::size_t>(cellIdx) < cellToEditorOffset_.size()) {
            QTextCursor c = editor_->textCursor();
            c.setPosition(cellToEditorOffset_[static_cast<std::size_t>(cellIdx)]);
            editor_->setTextCursor(c);
            editor_->setFocus();
        }
    });
    connect(imagePane_, &OcrImagePane::copyRequested, this, &OcrSplitWindow::copyActiveText);
    connect(imagePane_, &OcrImagePane::referenceClicked, this, [this](const QString& payload, bool isQr) {
        showReferenceBanner(payload, isQr);
        emit qrOrLinkActivated(payload, isQr);
    });

    connect(editor_, &QPlainTextEdit::cursorPositionChanged, this, &OcrSplitWindow::onEditorCursorOrSelectionChanged);
    connect(editor_, &QPlainTextEdit::selectionChanged, this, &OcrSplitWindow::onEditorCursorOrSelectionChanged);

    if (cachedResult.has_value() && cachedResult->ok) {
        applyOcrResult(*cachedResult);
    } else {
        runRecognition();
    }
}

void OcrSplitWindow::setOcrEngine(contracts::IOcrEngine* ocrEngine) {
    if (ocrEngine) {
        ocrEngine_ = ocrEngine;
        fallbackOcr_.reset();
    } else {
        if (!fallbackOcr_) fallbackOcr_ = std::make_unique<fakes::FakeOcrEngine>();
        ocrEngine_ = fallbackOcr_.get();
    }
    if (languageCombo_) refreshRecognitionLanguages();
}

void OcrSplitWindow::refreshRecognitionLanguages() {
    const QSignalBlocker blocker(languageCombo_);
    const auto preferred = languageCombo_->count() == 0 ? QString::fromStdString(settings_.ocr_language)
                                                       : languageCombo_->currentData().toString();
    languageCombo_->clear();
    languageCombo_->addItem(QStringLiteral("跟随软件"), QStringLiteral("follow_software"));
    for (const auto& language : ocrEngine_->languageCatalog()) {
        if (language.source == contracts::OcrLanguageSource::Unavailable) continue;
        languageCombo_->addItem(QString::fromStdString(language.displayName), QString::fromStdString(language.tag));
    }
    auto index = languageCombo_->findData(preferred, Qt::UserRole, Qt::MatchFixedString);
    if (index < 0 && !preferred.isEmpty()) {
        languageCombo_->addItem(preferred, preferred);
        index = languageCombo_->count() - 1;
    }
    languageCombo_->setCurrentIndex(std::max(0, index));
}

bool OcrSplitWindow::runRecognition() {
    if (!ocrEngine_ || sourceBuffer_.empty()) return false;
    contracts::OcrOptions opts;
    opts.language = languageCombo_ ? languageCombo_->currentData().toString().toStdString() : settings_.ocr_language;
    opts.applicationLanguage = ocrApplicationLanguage(settings_.app_language);
    opts.mergeParagraphs = (layoutMode_ != 2);
    opts.removeSpaces = removeSpaces_;
    opts.detectQrCodes = (settings_.capture_qrcode_detect > 0);
    const contracts::OcrResult res = ocrEngine_->recognize(sourceBuffer_, opts);
    applyOcrResult(res);
    return res.ok;
}

void OcrSplitWindow::applyOcrResult(const contracts::OcrResult& result) {
    currentResult_ = result;
    imagePane_->setOcrResult(result);
    rebuildFormattedDocument();
    rightStack_->setCurrentIndex((result.ok && !imagePane_->textLayer().cells().empty()) ? 0 : 1);
    statusLabel_->setText(result.ok
                              ? QStringLiteral("%1 行 · %2 ms").arg(result.lines.size()).arg(result.elapsedMs)
                              : QString::fromStdString(result.errorMessage));
    if (!result.qrCodes.empty()) {
        showReferenceBanner(QString::fromStdString(result.qrCodes.front().payload), true);
    }
    emit recognitionUpdated(currentResult_);
}

void OcrSplitWindow::rebuildFormattedDocument() {
    syncingLink_ = true;
    const auto& cells = imagePane_->textLayer().cells();
    editorOffsetToCell_.clear();
    cellToEditorOffset_.assign(cells.size(), 0);
    linkedEditorSpan_ = {-1, -1};

    QString built;
    built.reserve(static_cast<int>(cells.size()) + 16);
    for (std::size_t i = 0; i < cells.size(); ++i) {
        cellToEditorOffset_[i] = built.size();
        built.append(cells[i].ch);
        editorOffsetToCell_.push_back(static_cast<int>(i));
        if (cells[i].lineEnd && i + 1 < cells.size()) {
            if (layoutMode_ == 1) {
                built.append(QLatin1Char(' '));
                editorOffsetToCell_.push_back(-1);
            } else if (layoutMode_ == 0) {
                const double curBottom = cells[i].sourceBounds.bottom();
                const double nextTop = cells[i + 1].sourceBounds.top();
                const double lineH = std::max(8.0, cells[i].sourceBounds.height());
                if ((nextTop - curBottom) > lineH * 0.75) {
                    built.append(QStringLiteral("\n\n"));
                    editorOffsetToCell_.push_back(-1);
                    editorOffsetToCell_.push_back(-1);
                } else {
                    built.append(QLatin1Char(' '));
                    editorOffsetToCell_.push_back(-1);
                }
            } else {
                built.append(QLatin1Char('\n'));
                editorOffsetToCell_.push_back(-1);
            }
        }
    }
    editor_->setPlainText(built);
    syncingLink_ = false;
    if (!findBar_->isHidden() && !findInput_->text().isEmpty()) {
        findMatches(findInput_->text(), false);
    } else {
        applyEditorExtraSelections();
    }
}

void OcrSplitWindow::setParagraphLayoutMode(int mode) {
    const int clamped = std::clamp(mode, 0, 2);
    if (layoutMode_ == clamped) return;
    layoutMode_ = clamped;
    if (layoutCombo_->currentIndex() != clamped) layoutCombo_->setCurrentIndex(clamped);
    rebuildFormattedDocument();
}

void OcrSplitWindow::setRemoveSpaces(bool removeSpaces) {
    if (removeSpaces_ == removeSpaces) return;
    removeSpaces_ = removeSpaces;
    runRecognition();
}

void OcrSplitWindow::setShowOriginalPane(bool visible) {
    sourcePane_->setVisible(visible);
}

void OcrSplitWindow::setTopmostWindow(bool topmost) {
    const bool vis = isVisible();
    setWindowFlag(Qt::WindowStaysOnTopHint, topmost);
    if (vis) show();
}

}  // namespace pixelpin::ui
