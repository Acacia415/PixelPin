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
#include "common/ocr_text_format.hpp"
#include "ui/overlay/selection_info_bar.hpp"

namespace swooframe::ui {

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
    QWidget* parent,
    OcrWorker* worker)
    : GlassDialog(parent, QString::fromStdString(settings.glass_effect)),
      sourceBuffer_(imageBuffer),
      sourceImage_(imageFromOcrBuffer(imageBuffer)),
      settings_(settings),
      worker_(worker),
      layoutMode_(std::clamp(settings.ocr_layout, 0, 2)),
      punctuationMode_(std::clamp(settings.ocr_punctuation, 0, 2)),
      removeSpaces_(settings.ocr_remove_spaces) {
    setObjectName(QStringLiteral("ocrSplitWindow"));
    setWindowTitle(QStringLiteral("Swooframe 文字识别"));
    setWindowFlags(Qt::Window | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint);
    setMinimumSize(560, 320);
    resize(900, 520);
    setOcrEngine(ocrEngine);

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(1, 1, 1, 1);
    root->setSpacing(0);

    root->addWidget(buildTitleBar());

    splitter_ = new QSplitter(Qt::Horizontal, this);
    splitter_->setChildrenCollapsible(false);

    sourcePane_ = new QWidget(splitter_);
    auto* srcLayout = new QVBoxLayout(sourcePane_);
    srcLayout->setContentsMargins(12, 10, 6, 10);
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
    rightLayout->setContentsMargins(8, 10, 12, 10);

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
    auto* editorBox = new QWidget(rightStack_);
    editorBox->setObjectName(QStringLiteral("ocrEditorBox"));
    editorBox->setStyleSheet(QStringLiteral("#ocrEditorBox { background: white; border-radius: 5px; }"));
    auto* editorLayout = new QVBoxLayout(editorBox);
    editorLayout->setContentsMargins(24, 20, 28, 24);
    editor_ = new QPlainTextEdit(editorBox);
    editor_->setObjectName(QStringLiteral("ocrResultEditor"));
    editor_->setAccessibleName(QStringLiteral("可编辑的识别结果"));
    editor_->setFrameShape(QFrame::NoFrame);
    editor_->setTabChangesFocus(true);
    editor_->document()->setDocumentMargin(0);
    editorLayout->addWidget(editor_);
    applyTextFont();
    rightStack_->addWidget(editorBox);

    auto* emptyPage = new QLabel(QStringLiteral("未识别到文字，可切换语言重试"), rightStack_);
    emptyPage->setAlignment(Qt::AlignCenter);
    rightStack_->addWidget(emptyPage);
    rightLayout->addWidget(rightStack_, 1);

    auto* copyRow = new QHBoxLayout();
    auto* linkHint = new QLabel(QStringLiteral("可编辑"), rightPane);
    linkHint->setObjectName(QStringLiteral("ocrLinkedSelectionHint"));
    copyRow->addWidget(linkHint);
    copyRow->addStretch(1);
    copyButton_ = new QPushButton(QStringLiteral("复制文本"), rightPane);
    copyButton_->setObjectName(QStringLiteral("primary"));
    connect(copyButton_, &QPushButton::clicked, this, &OcrSplitWindow::copyActiveText);
    copyRow->addWidget(copyButton_);
    rightLayout->addLayout(copyRow);

    splitter_->addWidget(rightPane);
    splitter_->setSizes({360, 520});
    root->addWidget(splitter_, 1);

    auto* footerDivider = new QFrame(this);
    footerDivider->setFixedHeight(1);
    footerDivider->setStyleSheet(QStringLiteral("background:#e7e7e7;"));
    root->addWidget(footerDivider);
    auto* footer = new QHBoxLayout();
    footer->setContentsMargins(12, 10, 8, 10);
    directCopySwitch_ = new ToggleSwitchWidget(QStringLiteral("下次直接复制"), false, this);
    footer->addWidget(directCopySwitch_);
    footer->addWidget(new QLabel(QStringLiteral("下次直接复制"), this));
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

    connect(languageCombo_, &QComboBox::currentIndexChanged, this, [this](int) { runRecognition(); });

    connect(findInput_, &QLineEdit::textChanged, this, [this](const QString& q) { findMatches(q, false); });
    connect(nextFindBtn, &QPushButton::clicked, this, [this]() { findMatches(findInput_->text(), false); });
    connect(prevFindBtn, &QPushButton::clicked, this, [this]() { findMatches(findInput_->text(), true); });
    connect(closeFindBtn, &QPushButton::clicked, this, &OcrSplitWindow::closeFindBar);

    connect(imagePane_, &OcrImagePane::selectionChanged, this, &OcrSplitWindow::onImageSelectionChanged);
    connect(imagePane_, &OcrImagePane::positionClicked, this, [this](int cellIdx) {
        if (cellIdx >= 0 && static_cast<std::size_t>(cellIdx) < cellToEditorOffset_.size()) {
            const auto offset = cellToEditorOffset_[static_cast<std::size_t>(cellIdx)];
            if (offset < 0) return;
            QTextCursor c = editor_->textCursor();
            c.setPosition(offset);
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

void OcrSplitWindow::rebuildFormattedDocument() {
    syncingLink_ = true;
    const auto& cells = imagePane_->textLayer().cells();
    editorOffsetToCell_.clear();
    cellToEditorOffset_.assign(cells.size(), -1);
    linkedEditorSpan_ = {-1, -1};

    QString built;
    built.reserve(static_cast<int>(cells.size()) + 16);
    for (std::size_t i = 0; i < cells.size(); ++i) {
        built.append(cells[i].ch);
        editorOffsetToCell_.push_back(static_cast<int>(i));
        if (cells[i].lineEnd && i + 1 < cells.size()) {
            const auto& cell = cells[i];
            const auto& next = cells[i + 1];
            const auto gap = next.sourceBounds.top() - cell.sourceBounds.bottom();
            QStringView separator;
            if (layoutMode_ == 2) separator = u"\n";
            else if (cell.verticalColumn >= 0 && cell.verticalColumn == next.verticalColumn &&
                     gap <= cell.sourceBounds.width() * 0.6 &&
                     !QStringView(u".!?。！？：:;；…").contains(cell.ch)) {
                separator = u"";
            } else if (layoutMode_ == 1) separator = u" ";
            else if (cell.verticalColumn >= 0 || next.verticalColumn >= 0) separator = u"\n";
            else separator = gap > std::max(8.0, cell.sourceBounds.height()) * 0.75 ? u"\n\n" : u" ";
            built.append(separator);
            editorOffsetToCell_.insert(editorOffsetToCell_.end(), static_cast<std::size_t>(separator.size()), -1);
        }
    }
    if (cells.empty() && currentResult_.ok) built = QString::fromStdString(currentResult_.fullText);
    built = ocr_text::formatOcrText(std::move(built), punctuationMode_, removeSpaces_, &editorOffsetToCell_);
    for (std::size_t offset = 0; offset < editorOffsetToCell_.size(); ++offset) {
        const auto cell = editorOffsetToCell_[offset];
        if (cell >= 0 && cellToEditorOffset_[static_cast<std::size_t>(cell)] < 0)
            cellToEditorOffset_[static_cast<std::size_t>(cell)] = static_cast<int>(offset);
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
    if (currentResult_.ok) rebuildFormattedDocument();
}

void OcrSplitWindow::setShowOriginalPane(bool visible) {
    sourcePane_->setVisible(visible);
}

void OcrSplitWindow::setTopmostWindow(bool topmost) {
    const bool vis = isVisible();
    setWindowFlag(Qt::WindowStaysOnTopHint, topmost);
    if (vis) show();
}

}  // namespace swooframe::ui
