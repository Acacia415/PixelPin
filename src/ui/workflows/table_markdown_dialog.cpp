#include "ui/workflows/table_markdown_dialog.hpp"

#include <algorithm>
#include <filesystem>
#include <utility>
#include <QApplication>
#include <QClipboard>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QLabel>
#include <QMimeData>
#include <QPainter>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSaveFile>
#include <QSignalBlocker>
#include <QStackedWidget>
#include <QStandardPaths>
#include <QTableWidget>
#include <QTextBrowser>
#include <QTextFrame>
#include "common/formula_latex.hpp"
#include "swooframe/fakes/fake_ai_toolbox.hpp"
#include "ui/foundation/theme_manager.hpp"
#include "ui/pin/pin_mime_cards.hpp"

namespace swooframe::ui {

namespace {

QString serializeTableMarkdown(const QTableWidget* grid) {
    if (!grid || grid->rowCount() <= 0 || grid->columnCount() <= 0) return {};
    QStringList lines;
    for (int r = 0; r < grid->rowCount(); ++r) {
        QStringList rowCells;
        for (int c = 0; c < grid->columnCount(); ++c) {
            const auto* item = grid->item(r, c);
            QString txt = item ? item->text() : QString{};
            txt.remove(u'\r').replace(u'\n', QStringLiteral("<br>")).replace(u'|', QStringLiteral("\\|"));
            rowCells.push_back(txt.trimmed());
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

QByteArray serializeTableCsv(const QTableWidget* grid) {
    QByteArray csv("\xEF\xBB\xBF");
    for (int r = 0; r < grid->rowCount(); ++r) {
        QStringList cols;
        for (int c = 0; c < grid->columnCount(); ++c) {
            QString cell = grid->item(r, c) ? grid->item(r, c)->text() : QString{};
            if (cell.contains(u',') || cell.contains(u'\r') || cell.contains(u'\n') || cell.contains(u'"') ||
                (cell.isEmpty() && grid->columnCount() == 1)) {
                cell = u'"' + cell.replace(u'"', QStringLiteral("\"\"")) + u'"';
            }
            cols.push_back(cell);
        }
        csv += cols.join(u',').toUtf8() + "\r\n";
    }
    return csv;
}
}  // namespace

FormulaCardWidget::FormulaCardWidget(QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("formulaPreviewCard"));
    setMinimumHeight(110);
}

void FormulaCardWidget::setFormulaData(const QString& latex, const QString& svgXml) {
    latex_ = latex;
    svgXml_ = svgXml;
    pinImage_ = latex.isEmpty() ? QImage{} : renderPinFormula(QStringLiteral("$$%1$$").arg(latex));
    update();
}

void FormulaCardWidget::paintEvent(QPaintEvent* /*event*/) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setPen(QPen(QColor(QStringLiteral("#dbeafe")), 1.0));
    p.setBrush(Qt::white);
    p.drawRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), 6.0, 6.0);

    const QRect inner = rect().adjusted(14, 12, -14, -12);
    if (!pinImage_.isNull()) {
        auto displayed = pinImage_.size();
        if (displayed.width() > inner.width() || displayed.height() > inner.height())
            displayed.scale(inner.size(), Qt::KeepAspectRatio);
        QRect target(QPoint(), displayed);
        target.moveCenter(inner.center());
        p.setRenderHint(QPainter::SmoothPixmapTransform);
        p.drawImage(target, pinImage_);
        return;
    }
    p.setFont(labelFont(14.0, true));
    p.setPen(QColor(QStringLiteral("#0f172a")));
    p.drawText(inner, Qt::AlignCenter, latex_.isEmpty() ? QStringLiteral("请输入或识别 LaTeX 公式") : latex_);
}

TableMarkdownDialog::TableMarkdownDialog(
    const contracts::ImageBuffer& sourceImage, AiRecognitionMode initialMode,
    const contracts::SettingsData& settings, std::shared_ptr<contracts::IAiToolboxService> aiService,
    contracts::ISettingsStore* settingsStore, QWidget* parent)
    : GlassDialog(parent, QString::fromStdString(settings.glass_effect)),
      sourceBuffer_(std::make_shared<const contracts::ImageBuffer>(sourceImage)), settings_(settings),
      aiService_(aiService ? std::move(aiService) : std::make_shared<fakes::FakeAiToolboxService>()),
      settingsStore_(settingsStore), mode_(initialMode) {
    buildRecognitionLayout();
    runRecognition();
}

void TableMarkdownDialog::setRecognitionMode(AiRecognitionMode mode) {
    if (mode_ == mode) return;
    mode_ = mode;
    syncRecognitionMode();
    runRecognition();
}

void TableMarkdownDialog::populateTableUi(const contracts::TableRecognitionResult& res) {
    tableGrid_->clear();
    tableGrid_->clearSpans();
    tableGrid_->setRowCount(std::max(0, res.rows));
    tableGrid_->setColumnCount(std::max(0, res.cols));
    QFont heading(QStringLiteral("Microsoft YaHei UI"), 10);
    heading.setBold(true);
    for (const auto& cell : res.cells) {
        if (cell.row >= 0 && cell.row < res.rows && cell.col >= 0 && cell.col < res.cols) {
            auto* item = new QTableWidgetItem(QString::fromStdString(cell.text));
            if (cell.row == 0 && res.rows > 1) {
                item->setFont(heading);
                item->setBackground(QColor(QStringLiteral("#f3f4f6")));
            }
            tableGrid_->setItem(cell.row, cell.col, item);
            if (cell.rowSpan > 1 || cell.colSpan > 1) {
                tableGrid_->setSpan(cell.row, cell.col, std::max(1, cell.rowSpan), std::max(1, cell.colSpan));
            }
        }
    }
    tableGrid_->resizeColumnsToContents();
    statusLabel_->setText(QStringLiteral("%1 行 × %2 列").arg(res.rows).arg(res.cols));
}

void TableMarkdownDialog::populateDocumentUi(const contracts::DocumentRecognitionResult& res) {
    const QString md = QString::fromStdString(res.markdown);
    markdownEditor_->setPlainText(md);
    markdownPreview_->setMarkdown(md);
    int blocks = 0;
    const auto* frame = markdownPreview_->document()->rootFrame();
    for (auto it = frame->begin(); !it.atEnd(); ++it) {
        if (it.currentFrame() || !it.currentBlock().text().trimmed().isEmpty()) ++blocks;
    }
    statusLabel_->setText(QStringLiteral("共 %1 个版面区块").arg(blocks));
}

void TableMarkdownDialog::populateFormulaUi(const contracts::FormulaRecognitionResult& res) {
    const QString lx = QString::fromStdString(res.latex);
    const QSignalBlocker editing(latexEditor_);
    latexEditor_->setPlainText(lx);
    formulaCard_->setFormulaData(lx, QString::fromStdString(res.svg));
    statusLabel_->setText(QStringLiteral("识别完成"));
}

void TableMarkdownDialog::setMarkdownPreviewVisible(bool previewMode) {
    (previewMode ? markdownPreviewButton_ : markdownSourceButton_)->setChecked(true);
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
    auto latex = latexEditor_->toPlainText().trimmed();
    if (latex.isEmpty()) return {false, {}, {}, {}, {}};
    if (latex == QString::fromStdString(formulaResult_.latex)) return formulaResult_;
    return formula::formatLatex(std::move(latex));
}

QString TableMarkdownDialog::copyPrimaryContent() {
    QString text;
    if (mode_ == AiRecognitionMode::Table) text = serializeTableMarkdown(tableGrid_);
    else if (mode_ == AiRecognitionMode::Document) text = markdownEditor_->toPlainText();
    else text = QString::fromStdString(currentFormulaResult().latex);
    if (!text.isEmpty()) {
        if (auto* cb = QApplication::clipboard()) cb->setText(text);
        emit contentCopied(text);
    }
    return text;
}

QString TableMarkdownDialog::copyTable() {
    const auto table = currentTableResult();
    if (!table.ok) return {};
    QStringList rows;
    QString html = QStringLiteral(
        "<table border=\"1\" cellspacing=\"0\" cellpadding=\"6\" style=\"border-collapse:collapse;"
        "font-family:'Microsoft YaHei UI',sans-serif;font-size:13px;\">");
    for (int r = 0; r < table.rows; ++r) {
        QStringList columns;
        const QString tag = r == 0 ? QStringLiteral("th") : QStringLiteral("td");
        const QString style = r == 0 ? QStringLiteral("background-color:#f3f4f6;font-weight:600;") : QString{};
        html += QStringLiteral("<tr>");
        for (int c = 0; c < table.cols; ++c) {
            const auto value = QString::fromStdString(table.cells[std::size_t(r) * table.cols + c].text);
            columns.append(QString(value).replace(u'\t', u' ').remove(u'\r').replace(u'\n', u' '));
            html += QStringLiteral("<%1 style=\"border:1px solid #d1d5db;%2\">%3</%1>")
                .arg(tag, style, value.toHtmlEscaped().replace(u'\n', QStringLiteral("<br>")));
        }
        html += QStringLiteral("</tr>");
        rows.append(columns.join(u'\t'));
    }
    html += QStringLiteral("</table>");
    const auto text = rows.join(u'\n');
    if (auto* clipboard = QApplication::clipboard()) {
        auto* mime = new QMimeData();
        mime->setText(text);
        mime->setHtml(html);
        clipboard->setMimeData(mime);
    }
    emit contentCopied(text);
    return text;
}

QString TableMarkdownDialog::copyWrappedFormula() {
    const auto result = currentFormulaResult();
    if (!result.ok) return {};
    const auto text = QStringLiteral("$$%1$$").arg(QString::fromStdString(result.latex));
    if (auto* clipboard = QApplication::clipboard()) clipboard->setText(text);
    emit contentCopied(text);
    return text;
}

QString TableMarkdownDialog::copyFormulaMathMl() {
    const auto mml = QString::fromStdString(currentFormulaResult().mathml);
    if (!mml.isEmpty()) {
        if (auto* clipboard = QApplication::clipboard()) {
            auto* mime = new QMimeData();
            mime->setText(mml);
            mime->setData(QStringLiteral("application/mathml+xml"), mml.toUtf8());
            clipboard->setMimeData(mime);
        }
        emit contentCopied(mml);
    }
    return mml;
}

QString TableMarkdownDialog::chooseExportPath(const QString& caption, const QString& name, const QString& filter) {
    const auto base = settingsStore_ ? QString::fromStdWString(settingsStore_->storagePolicy().dataDirectory.parent_path().wstring())
                                     : QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
    const auto folder = QDir(base).filePath(QStringLiteral("work/exports"));
    if (!settingsStore_ || settingsStore_->isStoragePathAllowed(std::filesystem::path(folder.toStdWString())))
        QDir().mkpath(folder);
    return QFileDialog::getSaveFileName(this, caption, QDir(folder).filePath(name), filter);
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

bool TableMarkdownDialog::writeTextExport(const QString& outputPath, const QByteArray& bytes, const QString& failure) {
    if (!checkAllowedExportPath(outputPath)) return false;
    QSaveFile file(outputPath);
    if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size() || !file.commit()) {
        emit exportFailed(failure);
        return false;
    }
    emit fileExported(QFileInfo(outputPath).absoluteFilePath());
    return true;
}

bool TableMarkdownDialog::exportTableToXlsx(const QString& outputPath) {
    if (!aiService_ || !checkAllowedExportPath(outputPath)) return false;
    const bool ok = aiService_->exportTableXlsx(currentTableResult(), std::filesystem::path(outputPath.toStdWString()));
    ok ? emit fileExported(QFileInfo(outputPath).absoluteFilePath()) : emit exportFailed(QStringLiteral("导出 XLSX 失败"));
    return ok;
}

bool TableMarkdownDialog::exportTableToCsv(const QString& outputPath) {
    return writeTextExport(outputPath, serializeTableCsv(tableGrid_), QStringLiteral("导出 CSV 失败"));
}

bool TableMarkdownDialog::exportDocumentToFile(const QString& outputPath, contracts::DocumentExportFormat format) {
    if (!aiService_ || !checkAllowedExportPath(outputPath)) return false;
    const bool ok = aiService_->exportDocument(currentDocumentResult(), format, std::filesystem::path(outputPath.toStdWString()));
    ok ? emit fileExported(QFileInfo(outputPath).absoluteFilePath()) : emit exportFailed(QStringLiteral("导出文档失败"));
    return ok;
}

bool TableMarkdownDialog::exportFormulaToSvg(const QString& outputPath) {
    const auto formula = currentFormulaResult();
    if (!formula.ok) return false;
    return writeTextExport(outputPath, QByteArray::fromStdString(formula.svg), QStringLiteral("导出 SVG 失败"));
}

bool TableMarkdownDialog::exportFormulaToDocx(const QString& outputPath) {
    const auto formula = currentFormulaResult();
    if (!formula.ok || !checkAllowedExportPath(outputPath)) return false;
    const auto latex = QString::fromStdString(formula.latex);
    const auto content = QStringLiteral("## 公式识别结果\n\n%1\n\nLaTeX: $$%2$$").arg(formatPinFormulaText(latex), latex);
    const contracts::DocumentRecognitionResult document{true, {}, content.toStdString(), {}};
    const bool ok = aiService_->exportDocument(document, contracts::DocumentExportFormat::Docx,
                                               std::filesystem::path(outputPath.toStdWString()));
    if (ok) emit fileExported(QFileInfo(outputPath).absoluteFilePath());
    else emit exportFailed(QStringLiteral("导出 Word 失败"));
    return ok;
}

}  // namespace swooframe::ui
