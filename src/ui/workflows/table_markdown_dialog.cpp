#include "ui/workflows/table_markdown_dialog.hpp"

#include <algorithm>
#include <filesystem>
#include <QApplication>
#include <QClipboard>
#include <QComboBox>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QPainter>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSaveFile>
#include <QSplitter>
#include <QStackedWidget>
#include <QSvgRenderer>
#include <QTableWidget>
#include <QTableWidgetItem>
#include <QTextBrowser>
#include <QVBoxLayout>
#include "ui/foundation/theme_manager.hpp"
#include "ui/workflows/ocr_split_window.hpp"

namespace pixelpin::ui {

namespace {

QImage imageFromAiBuffer(const contracts::ImageBuffer& buf) {
    if (buf.empty()) return {};
    const QImage view(buf.data(), buf.width(), buf.height(), buf.stride(), QImage::Format_RGBA8888);
    return view.copy();
}

QString serializeTableMarkdown(const QTableWidget* grid) {
    if (!grid || grid->rowCount() <= 0 || grid->columnCount() <= 0) return {};
    QStringList lines;
    for (int r = 0; r < grid->rowCount(); ++r) {
        QStringList rowCells;
        for (int c = 0; c < grid->columnCount(); ++c) {
            const auto* item = grid->item(r, c);
            QString txt = item ? item->text().trimmed() : QString{};
            txt.replace(QLatin1Char('|'), QStringLiteral("\\|"));
            rowCells.push_back(txt);
        }
        lines.push_back(QStringLiteral("| ") + rowCells.join(QStringLiteral(" | ")) + QStringLiteral(" |"));
        if (r == 0) {
            QStringList sep;
            for (int c = 0; c < grid->columnCount(); ++c) sep.push_back(QStringLiteral("---"));
            lines.push_back(QStringLiteral("| ") + sep.join(QStringLiteral(" | ")) + QStringLiteral(" |"));
        }
    }
    return lines.join(QLatin1Char('\n'));
}

QString serializeTableCsv(const QTableWidget* grid) {
    if (!grid) return {};
    QStringList rows;
    for (int r = 0; r < grid->rowCount(); ++r) {
        QStringList cols;
        for (int c = 0; c < grid->columnCount(); ++c) {
            QString cell = grid->item(r, c) ? grid->item(r, c)->text() : QString{};
            cols.push_back(QStringLiteral("\"%1\"").arg(cell.replace(QLatin1Char('"'), QStringLiteral("\"\""))));
        }
        rows.push_back(cols.join(QLatin1Char(',')));
    }
    return rows.join(QLatin1Char('\n'));
}
}  // namespace

FormulaCardWidget::FormulaCardWidget(QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("formulaPreviewCard"));
    setMinimumHeight(110);
}

void FormulaCardWidget::setFormulaData(const QString& latex, const QString& svgXml) {
    latex_ = latex; svgXml_ = svgXml; update();
}

void FormulaCardWidget::paintEvent(QPaintEvent* /*event*/) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setPen(QPen(QColor(QStringLiteral("#cbd5e1")), 1.0));
    p.setBrush(Qt::white);
    p.drawRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), 8.0, 8.0);

    const QRect inner = rect().adjusted(14, 12, -14, -12);
    if (!svgXml_.trimmed().isEmpty()) {
        QSvgRenderer svg(svgXml_.toUtf8());
        if (svg.isValid()) {
            QSize sz = svg.defaultSize().isEmpty() ? QSize(180, 48) : svg.defaultSize();
            sz.scale(inner.size(), Qt::KeepAspectRatio);
            svg.render(&p, QRectF(inner.center().x() - sz.width() * 0.5, inner.center().y() - sz.height() * 0.5, sz.width(), sz.height()));
            return;
        }
    }
    p.setFont(labelFont(14.0, true));
    p.setPen(QColor(QStringLiteral("#0f172a")));
    p.drawText(inner, Qt::AlignCenter, latex_.isEmpty() ? QStringLiteral("等待识别公式...") : latex_);
}

TableMarkdownDialog::TableMarkdownDialog(
    const contracts::ImageBuffer& sourceImage, AiRecognitionMode initialMode,
    const contracts::SettingsData& settings, contracts::IAiToolboxService* aiService,
    contracts::ISettingsStore* settingsStore, QWidget* parent)
    : GlassDialog(parent, QString::fromStdString(settings.glass_effect)),
      sourceBuffer_(sourceImage), settings_(settings), settingsStore_(settingsStore), mode_(initialMode) {
    setObjectName(QStringLiteral("tableMarkdownDialog"));
    setWindowTitle(QStringLiteral("PixelPin AI 识别工作台"));
    resize(920, 560);
    setAiService(aiService);

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(12, 10, 12, 10);
    root->setSpacing(8);

    auto* topBar = new QHBoxLayout();
    modeCombo_ = new QComboBox(this);
    modeCombo_->addItem(QStringLiteral("表格识别 (.xlsx / CSV)"), static_cast<int>(AiRecognitionMode::Table));
    modeCombo_->addItem(QStringLiteral("文档识别 (Markdown / .docx)"), static_cast<int>(AiRecognitionMode::Document));
    modeCombo_->addItem(QStringLiteral("公式识别 (LaTeX / MathML / SVG)"), static_cast<int>(AiRecognitionMode::Formula));
    modeCombo_->setCurrentIndex(static_cast<int>(mode_));
    topBar->addWidget(new QLabel(QStringLiteral("识别模式："), this));
    topBar->addWidget(modeCombo_);
    topBar->addStretch(1);

    statusLabel_ = new QLabel(QStringLiteral("就绪"), this);
    statusLabel_->setStyleSheet(QStringLiteral("color: #64748b; font-size: 12px;"));
    topBar->addWidget(statusLabel_);

    auto* rerunBtn = new QPushButton(QStringLiteral("重新识别"), this);
    connect(rerunBtn, &QPushButton::clicked, this, &TableMarkdownDialog::runRecognition);
    topBar->addWidget(rerunBtn);
    root->addLayout(topBar);

    auto* splitter = new QSplitter(Qt::Horizontal, this);
    splitter->setChildrenCollapsible(false);

    imagePane_ = new OcrImagePane(imageFromAiBuffer(sourceBuffer_), splitter);
    splitter->addWidget(imagePane_);

    modeStack_ = new QStackedWidget(splitter);

    // Page 0: Table grid + XLSX / CSV / Copy Markdown
    auto* tablePage = new QWidget(modeStack_);
    auto* tableLayout = new QVBoxLayout(tablePage);
    tableLayout->setContentsMargins(6, 0, 0, 0);
    tableGrid_ = new QTableWidget(tablePage);
    tableGrid_->setObjectName(QStringLiteral("aiTableWidget"));
    tableGrid_->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    tableLayout->addWidget(tableGrid_, 1);
    auto* tableBtns = new QHBoxLayout();
    auto* copyTableBtn = new QPushButton(QStringLiteral("复制 Markdown"), tablePage);
    copyTableBtn->setObjectName(QStringLiteral("primary"));
    tableBtns->addStretch(1);
    tableBtns->addWidget(copyTableBtn);
    tableLayout->addLayout(tableBtns);
    modeStack_->addWidget(tablePage);

    // Page 1: Document Markdown editor + Rendered preview toggle
    auto* docPage = new QWidget(modeStack_);
    auto* docLayout = new QVBoxLayout(docPage);
    docLayout->setContentsMargins(6, 0, 0, 0);
    auto* docHeader = new QHBoxLayout();
    docTogglePreviewBtn_ = new QPushButton(QStringLiteral("预览渲染"), docPage);
    docTogglePreviewBtn_->setCheckable(true);
    docHeader->addWidget(new QLabel(QStringLiteral("Markdown 文档"), docPage));
    docHeader->addStretch(1);
    docHeader->addWidget(docTogglePreviewBtn_);
    docLayout->addLayout(docHeader);

    docSubStack_ = new QStackedWidget(docPage);
    markdownEditor_ = new QPlainTextEdit(docSubStack_);
    markdownEditor_->setObjectName(QStringLiteral("aiMarkdownEditor"));
    markdownPreview_ = new QTextBrowser(docSubStack_);
    markdownPreview_->setObjectName(QStringLiteral("aiMarkdownPreview"));
    docSubStack_->addWidget(markdownEditor_);
    docSubStack_->addWidget(markdownPreview_);
    docLayout->addWidget(docSubStack_, 1);

    auto* docBtns = new QHBoxLayout();
    auto* copyDocBtn = new QPushButton(QStringLiteral("复制 Markdown"), docPage);
    copyDocBtn->setObjectName(QStringLiteral("primary"));
    docBtns->addStretch(1);
    docBtns->addWidget(copyDocBtn);
    docLayout->addLayout(docBtns);
    modeStack_->addWidget(docPage);

    // Page 2: Formula SVG card + LaTeX editor + Copy LaTeX / MathML
    auto* formulaPage = new QWidget(modeStack_);
    auto* formulaLayout = new QVBoxLayout(formulaPage);
    formulaLayout->setContentsMargins(6, 0, 0, 0);
    formulaCard_ = new FormulaCardWidget(formulaPage);
    latexEditor_ = new QPlainTextEdit(formulaPage);
    latexEditor_->setObjectName(QStringLiteral("aiLatexEditor"));
    formulaLayout->addWidget(formulaCard_);
    formulaLayout->addWidget(new QLabel(QStringLiteral("LaTeX 表达式："), formulaPage));
    formulaLayout->addWidget(latexEditor_, 1);
    auto* formulaBtns = new QHBoxLayout();
    auto* copyMathMlBtn = new QPushButton(QStringLiteral("复制 MathML"), formulaPage);
    auto* copyLatexBtn = new QPushButton(QStringLiteral("复制 LaTeX"), formulaPage);
    copyLatexBtn->setObjectName(QStringLiteral("primary"));
    formulaBtns->addStretch(1);
    formulaBtns->addWidget(copyMathMlBtn);
    formulaBtns->addWidget(copyLatexBtn);
    formulaLayout->addLayout(formulaBtns);
    modeStack_->addWidget(formulaPage);

    splitter->addWidget(modeStack_);
    splitter->setSizes({360, 530});
    root->addWidget(splitter, 1);

    connect(modeCombo_, &QComboBox::currentIndexChanged, this, [this](int idx) {
        setRecognitionMode(static_cast<AiRecognitionMode>(std::clamp(idx, 0, 2)));
    });
    connect(docTogglePreviewBtn_, &QPushButton::toggled, this, &TableMarkdownDialog::setMarkdownPreviewVisible);
    connect(markdownEditor_, &QPlainTextEdit::textChanged, this, [this]() {
        if (isMarkdownPreviewVisible()) markdownPreview_->setMarkdown(markdownEditor_->toPlainText());
    });
    connect(latexEditor_, &QPlainTextEdit::textChanged, this, [this]() {
        formulaCard_->setFormulaData(latexEditor_->toPlainText().trimmed(), QString::fromStdString(formulaResult_.svg));
    });
    connect(copyTableBtn, &QPushButton::clicked, this, &TableMarkdownDialog::copyPrimaryContent);
    connect(copyDocBtn, &QPushButton::clicked, this, &TableMarkdownDialog::copyPrimaryContent);
    connect(copyLatexBtn, &QPushButton::clicked, this, &TableMarkdownDialog::copyPrimaryContent);
    connect(copyMathMlBtn, &QPushButton::clicked, this, &TableMarkdownDialog::copyFormulaMathMl);

    modeStack_->setCurrentIndex(static_cast<int>(mode_));
    runRecognition();
}

void TableMarkdownDialog::setAiService(contracts::IAiToolboxService* aiService) {
    if (aiService) { aiService_ = aiService; fallbackAi_.reset(); }
    else { if (!fallbackAi_) fallbackAi_ = std::make_unique<fakes::FakeAiToolboxService>(); aiService_ = fallbackAi_.get(); }
}

void TableMarkdownDialog::setRecognitionMode(AiRecognitionMode mode) {
    mode_ = mode;
    if (modeCombo_->currentIndex() != static_cast<int>(mode)) modeCombo_->setCurrentIndex(static_cast<int>(mode));
    modeStack_->setCurrentIndex(static_cast<int>(mode));
    runRecognition();
}

bool TableMarkdownDialog::runRecognition() {
    if (!aiService_ || sourceBuffer_.empty()) return false;
    if (mode_ == AiRecognitionMode::Table) {
        tableResult_ = aiService_->recognizeTable(sourceBuffer_);
        populateTableUi(tableResult_);
        return tableResult_.ok;
    }
    if (mode_ == AiRecognitionMode::Document) {
        docResult_ = aiService_->recognizeDocument(sourceBuffer_);
        populateDocumentUi(docResult_);
        return docResult_.ok;
    }
    formulaResult_ = aiService_->recognizeFormula(sourceBuffer_);
    populateFormulaUi(formulaResult_);
    return formulaResult_.ok;
}

void TableMarkdownDialog::populateTableUi(const contracts::TableRecognitionResult& res) {
    tableGrid_->clear();
    tableGrid_->setRowCount(std::max(0, res.rows));
    tableGrid_->setColumnCount(std::max(0, res.cols));
    for (const auto& cell : res.cells) {
        if (cell.row >= 0 && cell.row < res.rows && cell.col >= 0 && cell.col < res.cols) {
            tableGrid_->setItem(cell.row, cell.col, new QTableWidgetItem(QString::fromStdString(cell.text)));
            if (cell.rowSpan > 1 || cell.colSpan > 1) {
                tableGrid_->setSpan(cell.row, cell.col, std::max(1, cell.rowSpan), std::max(1, cell.colSpan));
            }
        }
    }
    statusLabel_->setText(res.ok ? QStringLiteral("表格 %1 × %2").arg(res.rows).arg(res.cols)
                                 : QString::fromStdString(res.error));
}

void TableMarkdownDialog::populateDocumentUi(const contracts::DocumentRecognitionResult& res) {
    const QString md = QString::fromStdString(res.markdown);
    markdownEditor_->setPlainText(md); markdownPreview_->setMarkdown(md);
    statusLabel_->setText(res.ok ? QStringLiteral("文档识别完成 · %1 字符").arg(md.size()) : QString::fromStdString(res.error));
}

void TableMarkdownDialog::populateFormulaUi(const contracts::FormulaRecognitionResult& res) {
    const QString lx = QString::fromStdString(res.latex);
    latexEditor_->setPlainText(lx); formulaCard_->setFormulaData(lx, QString::fromStdString(res.svg));
    statusLabel_->setText(res.ok ? QStringLiteral("公式识别完成") : QString::fromStdString(res.error));
}

void TableMarkdownDialog::setMarkdownPreviewVisible(bool previewMode) {
    docTogglePreviewBtn_->setChecked(previewMode);
    if (previewMode) markdownPreview_->setMarkdown(markdownEditor_->toPlainText());
    docSubStack_->setCurrentIndex(previewMode ? 1 : 0);
}

bool TableMarkdownDialog::isMarkdownPreviewVisible() const noexcept { return docSubStack_->currentIndex() == 1; }

contracts::TableRecognitionResult TableMarkdownDialog::currentTableResult() const {
    contracts::TableRecognitionResult out = tableResult_;
    out.ok = (tableGrid_->rowCount() > 0 && tableGrid_->columnCount() > 0);
    out.rows = tableGrid_->rowCount();
    out.cols = tableGrid_->columnCount();
    out.cells.clear();
    for (int r = 0; r < out.rows; ++r) {
        for (int c = 0; c < out.cols; ++c) {
            const QString txt = tableGrid_->item(r, c) ? tableGrid_->item(r, c)->text() : QString{};
            out.cells.push_back({r, c, 1, 1, txt.toStdString()});
        }
    }
    out.markdownPreview = serializeTableMarkdown(tableGrid_).toStdString();
    return out;
}

contracts::DocumentRecognitionResult TableMarkdownDialog::currentDocumentResult() const {
    contracts::DocumentRecognitionResult out = docResult_;
    out.ok = !markdownEditor_->toPlainText().trimmed().isEmpty();
    out.markdown = markdownEditor_->toPlainText().toStdString();
    return out;
}

contracts::FormulaRecognitionResult TableMarkdownDialog::currentFormulaResult() const {
    contracts::FormulaRecognitionResult out = formulaResult_;
    out.ok = !latexEditor_->toPlainText().trimmed().isEmpty();
    out.latex = latexEditor_->toPlainText().trimmed().toStdString();
    return out;
}

QString TableMarkdownDialog::copyPrimaryContent() {
    QString text;
    if (mode_ == AiRecognitionMode::Table) text = serializeTableMarkdown(tableGrid_);
    else if (mode_ == AiRecognitionMode::Document) text = markdownEditor_->toPlainText();
    else text = latexEditor_->toPlainText().trimmed();
    if (!text.isEmpty()) {
        if (auto* cb = QApplication::clipboard()) cb->setText(text);
        emit contentCopied(text);
    }
    return text;
}

QString TableMarkdownDialog::copyFormulaMathMl() {
    const QString mml = QString::fromStdString(formulaResult_.mathml);
    if (!mml.isEmpty()) {
        if (auto* cb = QApplication::clipboard()) cb->setText(mml);
        emit contentCopied(mml);
    }
    return mml;
}

bool TableMarkdownDialog::checkAllowedExportPath(const QString& outputPath) {
    if (outputPath.trimmed().isEmpty()) return false;
    const std::filesystem::path fsPath(outputPath.toStdWString());
    if (settingsStore_ && !settingsStore_->isStoragePathAllowed(fsPath, true)) {
        emit exportFailed(QStringLiteral("导出路径不在允许的磁盘沙盒范围内"));
        return false;
    }
    QDir().mkpath(QFileInfo(outputPath).absolutePath());
    return true;
}

bool TableMarkdownDialog::exportTableToXlsx(const QString& outputPath) {
    if (!aiService_ || !checkAllowedExportPath(outputPath)) return false;
    const bool ok = aiService_->exportTableXlsx(currentTableResult(), std::filesystem::path(outputPath.toStdWString()));
    ok ? emit fileExported(QFileInfo(outputPath).absoluteFilePath()) : emit exportFailed(QStringLiteral("导出 XLSX 失败"));
    return ok;
}

bool TableMarkdownDialog::exportTableToCsv(const QString& outputPath) {
    if (!checkAllowedExportPath(outputPath)) return false;
    QSaveFile f(outputPath);
    const QByteArray utf8 = serializeTableCsv(tableGrid_).toUtf8();
    if (!f.open(QIODevice::WriteOnly) || f.write(utf8) != utf8.size() || !f.commit()) return false;
    emit fileExported(QFileInfo(outputPath).absoluteFilePath());
    return true;
}

bool TableMarkdownDialog::exportDocumentToFile(const QString& outputPath, contracts::DocumentExportFormat format) {
    if (!aiService_ || !checkAllowedExportPath(outputPath)) return false;
    const bool ok = aiService_->exportDocument(currentDocumentResult(), format, std::filesystem::path(outputPath.toStdWString()));
    ok ? emit fileExported(QFileInfo(outputPath).absoluteFilePath()) : emit exportFailed(QStringLiteral("导出文档失败"));
    return ok;
}

bool TableMarkdownDialog::exportFormulaToSvg(const QString& outputPath) {
    if (!checkAllowedExportPath(outputPath)) return false;
    QString svg = QString::fromStdString(formulaResult_.svg);
    if (svg.trimmed().isEmpty()) {
        svg = QStringLiteral("<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"240\" height=\"48\"><text x=\"8\" y=\"30\">%1</text></svg>")
                  .arg(latexEditor_->toPlainText().toHtmlEscaped());
    }
    QSaveFile f(outputPath);
    if (!f.open(QIODevice::WriteOnly)) return false;
    const QByteArray bytes = svg.toUtf8();
    if (f.write(bytes) != bytes.size() || !f.commit()) return false;
    emit fileExported(QFileInfo(outputPath).absoluteFilePath());
    return true;
}

}  // namespace pixelpin::ui
