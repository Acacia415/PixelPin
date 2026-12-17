#include "ui/workflows/table_markdown_dialog.hpp"

#include <utility>

#include <QButtonGroup>
#include <QCheckBox>
#include <QFrame>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QMenu>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QShortcut>
#include <QSizeGrip>
#include <QSplitter>
#include <QStackedWidget>
#include <QTableWidget>
#include <QTextBrowser>
#include <QVBoxLayout>

#include "ui/foundation/settings_check_box.hpp"
#include "ui/workflows/ocr_split_window.hpp"
#include "ui/workflows/workflow_title_bar.hpp"

namespace swooframe::ui {
namespace {

using Format = contracts::DocumentExportFormat;

struct DocumentExport {
    Format format;
    const char* label;
    const char* name;
    const char* filter;
};

constexpr DocumentExport documentExports[] = {
    {Format::Docx, "导出 Word (.docx) — 保留排版并继续编辑", "SwooframeDocument.docx", "Word 文档 (*.docx)"},
    {Format::Markdown, "导出 Markdown (.md) — 保留 Markdown 源码", "SwooframeDocument.md", "Markdown (*.md)"},
    {Format::LaTeX, "导出 LaTeX (.tex) — 用于公式与学术排版", "SwooframeDocument.tex", "LaTeX (*.tex)"},
    {Format::Pdf, "导出 PDF (.pdf) — 便于阅读与分享", "SwooframeDocument.pdf", "PDF (*.pdf)"},
};

template <typename Action>
QPushButton* addButton(QHBoxLayout& row, const char* text, Action action, bool primary = false) {
    auto* button = new QPushButton(QString::fromUtf8(text));
    if (primary) button->setObjectName(QStringLiteral("primary"));
    QObject::connect(button, &QPushButton::clicked, button, std::move(action));
    row.addWidget(button);
    return button;
}

}  // namespace

void TableMarkdownDialog::buildRecognitionLayout() {
    setObjectName(QStringLiteral("tableMarkdownDialog"));
    setWindowFlags(Qt::Window | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint);
    setMinimumSize(640, 380);
    resize(940, 560);
    connect(new QShortcut(QKeySequence(QStringLiteral("Ctrl+W")), this), &QShortcut::activated,
            this, &TableMarkdownDialog::close);

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(1, 1, 1, 1);
    root->setSpacing(0);
    root->addWidget(buildTitleBar());
    auto* divider = new QFrame(this);
    divider->setFixedHeight(1);
    divider->setStyleSheet(QStringLiteral("background:#e5e6eb;"));
    root->addWidget(divider);

    auto* splitter = new QSplitter(Qt::Horizontal, this);
    splitter->setChildrenCollapsible(false);
    sourcePane_ = new QWidget(splitter);
    sourcePane_->setObjectName(QStringLiteral("aiOriginalPane"));
    auto* sourceLayout = new QVBoxLayout(sourcePane_);
    sourceLayout->setContentsMargins(12, 10, 6, 10);
    auto* sourceHeading = new QLabel(QStringLiteral("原始图像"), sourcePane_);
    sourceHeading->setStyleSheet(QStringLiteral("font-weight:600;color:#4e5969;"));
    sourceLayout->addWidget(sourceHeading);
    const QImage source(sourceBuffer_->data(), sourceBuffer_->width(), sourceBuffer_->height(),
                        sourceBuffer_->stride(), QImage::Format_RGBA8888);
    imagePane_ = new OcrImagePane(source, sourcePane_, QColor(QStringLiteral("#f2f2f2")));
    sourceLayout->addWidget(imagePane_, 1);
    splitter->addWidget(sourcePane_);

    auto* resultsPane = new QWidget(splitter);
    auto* results = new QVBoxLayout(resultsPane);
    results->setContentsMargins(8, 10, 12, 10);
    auto* header = new QHBoxLayout();
    auto* heading = new QLabel(QStringLiteral("识别结果"), resultsPane);
    heading->setStyleSheet(QStringLiteral("font-weight:600;color:#4e5969;"));
    header->addWidget(heading);
    documentModeButtons_ = new QWidget(resultsPane);
    auto* modes = new QHBoxLayout(documentModeButtons_);
    modes->setContentsMargins(8, 0, 0, 0);
    modes->setSpacing(6);
    markdownSourceButton_ = addButton(*modes, "Markdown", [this] { setMarkdownPreviewVisible(false); });
    markdownPreviewButton_ = addButton(*modes, "预览", [this] { setMarkdownPreviewVisible(true); });
    auto* documentViews = new QButtonGroup(documentModeButtons_);
    for (auto* button : {markdownSourceButton_, markdownPreviewButton_}) {
        button->setCheckable(true);
        documentViews->addButton(button);
    }
    markdownSourceButton_->setChecked(true);
    header->addWidget(documentModeButtons_);
    header->addStretch();
    statusLabel_ = new QLabel(QStringLiteral("准备就绪"), resultsPane);
    statusLabel_->setTextFormat(Qt::PlainText);
    statusLabel_->setStyleSheet(QStringLiteral("font-size:12px;color:#86909c;"));
    header->addWidget(statusLabel_);
    results->addLayout(header);

    resultStack_ = new QStackedWidget(resultsPane);
    modeStack_ = new QStackedWidget(resultStack_);
    modeStack_->addWidget(buildTablePage());
    modeStack_->addWidget(buildDocumentPage());
    modeStack_->addWidget(buildFormulaPage());
    resultStack_->addWidget(modeStack_);
    resultStack_->addWidget(buildRecognitionStatus());
    results->addWidget(resultStack_, 1);

    footerStack_ = new QStackedWidget(resultsPane);
    for (const auto mode : {AiRecognitionMode::Table, AiRecognitionMode::Document, AiRecognitionMode::Formula})
        footerStack_->addWidget(buildResultFooter(mode));
    results->addWidget(footerStack_);

    splitter->addWidget(resultsPane);
    splitter->setStretchFactor(0, 0);
    splitter->setStretchFactor(1, 1);
    splitter->setSizes({360, 560});
    root->addWidget(splitter, 1);
    auto* gripRow = new QHBoxLayout();
    gripRow->setContentsMargins(12, 2, 4, 4);
    engineBadge_ = new QLabel(this);
    engineBadge_->setStyleSheet(QStringLiteral("font-size:11px;color:#86909c;"));
    gripRow->addWidget(engineBadge_);
    gripRow->addStretch();
    gripRow->addWidget(new QSizeGrip(this));
    root->addLayout(gripRow);
    syncRecognitionMode();
}

QWidget* TableMarkdownDialog::buildTitleBar() {
    auto* titleBar = new WorkflowTitleBar(this);
    auto* row = new QHBoxLayout(titleBar);
    row->setContentsMargins(14, 8, 8, 8);
    row->setSpacing(8);
    titleLabel_ = new QLabel(titleBar);
    titleLabel_->setStyleSheet(QStringLiteral("font-size:14px;font-weight:600;color:#1f2329;"));
    row->addWidget(titleLabel_);
    row->addStretch();

    documentToolbar_ = new QWidget(titleBar);
    auto* actions = new QHBoxLayout(documentToolbar_);
    actions->setContentsMargins(0, 0, 0, 0);
    actions->setSpacing(6);
    addButton(*actions, "复制 Markdown", [this] { copyPrimaryContent(); });
    auto* exportButton = new QPushButton(QStringLiteral("导出 ▾"), documentToolbar_);
    auto* menu = new QMenu(exportButton);
    for (const auto& choice : documentExports) {
        menu->addAction(QString::fromUtf8(choice.label), this, [this, choice] {
            const auto path = chooseExportPath(QString::fromUtf8(choice.label), QString::fromUtf8(choice.name),
                                               QString::fromUtf8(choice.filter));
            if (!path.isEmpty()) exportDocumentToFile(path, choice.format);
        });
    }
    exportButton->setMenu(menu);
    actions->addWidget(exportButton);
    row->addWidget(documentToolbar_);

    auto* showOriginal = new SettingsCheckBox(QStringLiteral("显示原图"), titleBar);
    showOriginal->setChecked(true);
    connect(showOriginal, &QCheckBox::toggled, this, [this](bool visible) { sourcePane_->setVisible(visible); });
    row->addWidget(showOriginal);

    auto* topmost = new QPushButton(QStringLiteral("置顶"), titleBar);
    topmost->setCheckable(true);
    topmost->setChecked(true);
    connect(topmost, &QPushButton::toggled, this, [this](bool enabled) {
        const bool visible = isVisible();
        setWindowFlag(Qt::WindowStaysOnTopHint, enabled);
        if (visible) show();
    });
    row->addWidget(topmost);

    auto* minimize = addButton(*row, "−", [this] { showMinimized(); });
    auto* maximize = addButton(*row, "□", [this] { isMaximized() ? showNormal() : showMaximized(); });
    auto* close = addButton(*row, "×", [this] { this->close(); });
    minimize->setToolTip(QStringLiteral("最小化"));
    maximize->setToolTip(QStringLiteral("最大化/还原"));
    close->setToolTip(QStringLiteral("关闭 (Ctrl+W)"));
    for (auto* control : {minimize, maximize, close}) control->setFixedWidth(30);
    return titleBar;
}

QWidget* TableMarkdownDialog::buildTablePage() {
    tableGrid_ = new QTableWidget(modeStack_);
    tableGrid_->setObjectName(QStringLiteral("aiTableWidget"));
    tableGrid_->setStyleSheet(QStringLiteral(
        "QTableWidget{background:#fff;border:1px solid #e5e6eb;border-radius:6px;gridline-color:#e5e6eb;}"
        "QHeaderView::section{background:#f7f8fa;color:#4e5969;border:none;"
        "border-right:1px solid #e5e6eb;border-bottom:1px solid #e5e6eb;padding:4px;}"));
    tableGrid_->horizontalHeader()->setSectionResizeMode(QHeaderView::Interactive);
    tableGrid_->horizontalHeader()->setStretchLastSection(true);
    return tableGrid_;
}

QWidget* TableMarkdownDialog::buildDocumentPage() {
    docSubStack_ = new QStackedWidget(modeStack_);
    markdownEditor_ = new QPlainTextEdit(docSubStack_);
    markdownEditor_->setObjectName(QStringLiteral("aiMarkdownEditor"));
    markdownEditor_->setStyleSheet(QStringLiteral(
        "QPlainTextEdit{background:#fff;border:1px solid #e5e6eb;border-radius:6px;"
        "padding:12px;font-family:'Microsoft YaHei UI',Consolas,sans-serif;font-size:13px;}"));
    markdownPreview_ = new QTextBrowser(docSubStack_);
    markdownPreview_->setObjectName(QStringLiteral("aiMarkdownPreview"));
    markdownPreview_->setOpenExternalLinks(false);
    markdownPreview_->setOpenLinks(false);
    markdownPreview_->setStyleSheet(QStringLiteral(
        "QTextBrowser{background:#fff;border:1px solid #e5e6eb;border-radius:6px;padding:14px;font-size:14px;}"));
    docSubStack_->addWidget(markdownEditor_);
    docSubStack_->addWidget(markdownPreview_);
    connect(markdownEditor_, &QPlainTextEdit::textChanged, this, [this] {
        if (isMarkdownPreviewVisible()) markdownPreview_->setMarkdown(markdownEditor_->toPlainText());
    });
    return docSubStack_;
}

QWidget* TableMarkdownDialog::buildFormulaPage() {
    auto* page = new QWidget(modeStack_);
    auto* layout = new QVBoxLayout(page);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(8);
    auto* previewHeading = new QLabel(QStringLiteral("渲染预览"), page);
    previewHeading->setStyleSheet(QStringLiteral("font-size:12px;color:#646a73;"));
    layout->addWidget(previewHeading);
    formulaCard_ = new FormulaCardWidget(page);
    layout->addWidget(formulaCard_);
    auto* codeHeading = new QLabel(QStringLiteral("LaTeX 公式源码（可编辑）"), page);
    codeHeading->setStyleSheet(previewHeading->styleSheet());
    layout->addWidget(codeHeading);
    latexEditor_ = new QPlainTextEdit(page);
    latexEditor_->setObjectName(QStringLiteral("aiLatexEditor"));
    latexEditor_->setStyleSheet(QStringLiteral(
        "QPlainTextEdit{background:#fff;border:1px solid #e5e6eb;border-radius:6px;padding:10px;"
        "font-family:Consolas,'Microsoft YaHei UI',monospace;font-size:13px;}"));
    layout->addWidget(latexEditor_, 1);
    connect(latexEditor_, &QPlainTextEdit::textChanged, this, [this] {
        const auto formula = currentFormulaResult();
        formulaCard_->setFormulaData(QString::fromStdString(formula.latex), QString::fromStdString(formula.svg));
    });
    return page;
}

QWidget* TableMarkdownDialog::buildResultFooter(AiRecognitionMode mode) {
    auto* page = new QWidget(footerStack_);
    auto* row = new QHBoxLayout(page);
    row->setContentsMargins(0, 6, 0, 0);
    row->setSpacing(8);
    if (mode == AiRecognitionMode::Table) {
        addButton(*row, "+ 行", [this] { tableGrid_->insertRow(tableGrid_->rowCount()); });
        addButton(*row, "+ 列", [this] { tableGrid_->insertColumn(tableGrid_->columnCount()); });
        row->addStretch();
        addButton(*row, "复制 Markdown", [this] { copyPrimaryContent(); });
        addButton(*row, "导出 CSV", [this] {
            const auto path = chooseExportPath(QStringLiteral("导出 CSV 表格"), QStringLiteral("SwooframeTable.csv"),
                                               QStringLiteral("CSV (*.csv)"));
            if (!path.isEmpty()) exportTableToCsv(path);
        })->setToolTip(QStringLiteral("CSV 不保留单元格样式，完整保留请使用「另存为 XLSX」"));
        addButton(*row, "复制表格", [this] { copyTable(); });
        addButton(*row, "另存为 XLSX", [this] {
            const auto path = chooseExportPath(QStringLiteral("另存为 Excel 工作簿"), QStringLiteral("SwooframeTable.xlsx"),
                                               QStringLiteral("XLSX (*.xlsx)"));
            if (!path.isEmpty()) exportTableToXlsx(path);
        }, true);
    } else if (mode == AiRecognitionMode::Document) {
        row->addStretch();
        addButton(*row, "导出为 Word (.docx)", [this] {
            const auto path = chooseExportPath(QStringLiteral("导出 Word 文档"), QStringLiteral("SwooframeDocument.docx"),
                                               QStringLiteral("Word 文档 (*.docx)"));
            if (!path.isEmpty()) exportDocumentToFile(path, Format::Docx);
        }, true);
    } else {
        auto* pin = addButton(*row, "贴到屏幕", [this] {
            if (!formulaCard_->pinImage().isNull()) emit pinRequested(formulaCard_->pinImage());
        });
        pin->setObjectName(QStringLiteral("pinRecognizedFormula"));
        addButton(*row, "另存为 SVG", [this] {
            const auto path = chooseExportPath(QStringLiteral("另存为 SVG 公式"), QStringLiteral("formula.svg"),
                                               QStringLiteral("SVG (*.svg)"));
            if (!path.isEmpty()) exportFormulaToSvg(path);
        });
        addButton(*row, "导出 Word", [this] {
            const auto path = chooseExportPath(QStringLiteral("导出 Word 公式文档"), QStringLiteral("formula.docx"),
                                               QStringLiteral("Word 文档 (*.docx)"));
            if (!path.isEmpty()) exportFormulaToDocx(path);
        });
        row->addStretch();
        addButton(*row, "复制 MathML 公式", [this] { copyFormulaMathMl(); })
            ->setToolTip(QStringLiteral("可直接粘贴至 Microsoft Word 公式区"));
        addButton(*row, "复制 $$...$$", [this] { copyWrappedFormula(); });
        addButton(*row, "复制 LaTeX 代码", [this] { copyPrimaryContent(); }, true);
    }
    return page;
}

void TableMarkdownDialog::syncRecognitionMode() {
    const int index = static_cast<int>(mode_);
    const QString titles[] = {QStringLiteral("Swooframe 表格识别"), QStringLiteral("Swooframe 文档识别"),
                              QStringLiteral("Swooframe 公式识别")};
    setWindowTitle(titles[index]);
    titleLabel_->setText(titles[index]);
    modeStack_->setCurrentIndex(index);
    for (int page = 0; page < footerStack_->count(); ++page)
        footerStack_->widget(page)->setSizePolicy(page == index ? QSizePolicy::Preferred : QSizePolicy::Ignored,
                                                 QSizePolicy::Preferred);
    footerStack_->setCurrentIndex(index);
    const bool documentMode = mode_ == AiRecognitionMode::Document;
    documentToolbar_->setVisible(documentMode);
    documentModeButtons_->setVisible(documentMode);
}

void TableMarkdownDialog::setResultActionsEnabled(bool enabled) {
    footerStack_->setEnabled(enabled);
    documentToolbar_->setEnabled(enabled);
    documentModeButtons_->setEnabled(enabled);
}

}  // namespace swooframe::ui
