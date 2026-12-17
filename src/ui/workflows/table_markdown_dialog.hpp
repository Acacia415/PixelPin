#pragma once

#include <cstdint>
#include <memory>
#include <stop_token>

#include <QImage>
#include <QString>
#include <QWidget>

#include "swooframe/contracts/i_ai_toolbox_and_system.hpp"
#include "swooframe/contracts/i_settings_store.hpp"
#include "swooframe/contracts/image_buffer.hpp"
#include "swooframe/contracts/settings_data.hpp"
#include "ui/foundation/dwm_glass_helper.hpp"

class QCloseEvent;
class QLabel;
class QPlainTextEdit;
class QProgressBar;
class QPushButton;
class QStackedWidget;
class QTableWidget;
class QTextBrowser;

namespace swooframe::contracts { struct AiRecognitionPreview; }

namespace swooframe::ui {

class OcrImagePane;

enum class AiRecognitionMode : uint8_t {
    Table = 0,
    Document = 1,
    Formula = 2
};

class FormulaCardWidget final : public QWidget {
    Q_OBJECT

public:
    explicit FormulaCardWidget(QWidget* parent = nullptr);

    void setFormulaData(const QString& latex, const QString& svgXml);
    [[nodiscard]] const QString& latex() const noexcept { return latex_; }
    [[nodiscard]] const QString& svgXml() const noexcept { return svgXml_; }
    [[nodiscard]] const QImage& pinImage() const noexcept { return pinImage_; }

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    QString latex_;
    QString svgXml_;
    QImage pinImage_;
};

class TableMarkdownDialog final : public GlassDialog {
    Q_OBJECT

public:
    explicit TableMarkdownDialog(
        const contracts::ImageBuffer& sourceImage,
        AiRecognitionMode initialMode = AiRecognitionMode::Table,
        const contracts::SettingsData& settings = {},
        std::shared_ptr<contracts::IAiToolboxService> aiService = {},
        contracts::ISettingsStore* settingsStore = nullptr,
        QWidget* parent = nullptr);
    ~TableMarkdownDialog() override;

    void setRecognitionMode(AiRecognitionMode mode);
    [[nodiscard]] AiRecognitionMode recognitionMode() const noexcept { return mode_; }

    bool runRecognition();
    void setMarkdownPreviewVisible(bool previewMode);
    [[nodiscard]] bool isMarkdownPreviewVisible() const noexcept;

    [[nodiscard]] contracts::TableRecognitionResult currentTableResult() const;
    [[nodiscard]] contracts::DocumentRecognitionResult currentDocumentResult() const;
    [[nodiscard]] contracts::FormulaRecognitionResult currentFormulaResult() const;

    QString copyPrimaryContent();
    QString copyTable();
    QString copyWrappedFormula();
    QString copyFormulaMathMl();

    bool exportTableToXlsx(const QString& outputPath);
    bool exportTableToCsv(const QString& outputPath);
    bool exportDocumentToFile(const QString& outputPath, contracts::DocumentExportFormat format);
    bool exportFormulaToSvg(const QString& outputPath);
    bool exportFormulaToDocx(const QString& outputPath);

    [[nodiscard]] OcrImagePane* sourceImagePane() const noexcept { return imagePane_; }
    [[nodiscard]] QTableWidget* tableWidget() const noexcept { return tableGrid_; }
    [[nodiscard]] QPlainTextEdit* markdownEditor() const noexcept { return markdownEditor_; }
    [[nodiscard]] QTextBrowser* markdownPreview() const noexcept { return markdownPreview_; }
    [[nodiscard]] FormulaCardWidget* formulaCard() const noexcept { return formulaCard_; }
    [[nodiscard]] QPlainTextEdit* latexEditor() const noexcept { return latexEditor_; }
    [[nodiscard]] QLabel* statusLabel() const noexcept { return statusLabel_; }

signals:
    void contentCopied(const QString& text);
    void fileExported(const QString& outputPath);
    void exportFailed(const QString& reason);
    void pinRequested(const QImage& image);

protected:
    void closeEvent(QCloseEvent* event) override;

private:
    void buildRecognitionLayout();
    QWidget* buildTitleBar();
    QWidget* buildTablePage();
    QWidget* buildDocumentPage();
    QWidget* buildFormulaPage();
    QWidget* buildResultFooter(AiRecognitionMode mode);
    void syncRecognitionMode();
    void setResultActionsEnabled(bool enabled);
    [[nodiscard]] QString chooseExportPath(const QString& caption, const QString& name, const QString& filter);
    QWidget* buildRecognitionStatus();
    void stopRecognition();
    void setRecognitionStatus(const QString& title, const QString& detail, bool working);
    void showRecognitionPreview(const contracts::AiRecognitionPreview& preview);
    [[nodiscard]] bool checkAllowedExportPath(const QString& outputPath);
    bool writeTextExport(const QString& outputPath, const QByteArray& bytes, const QString& failure);
    void populateTableUi(const contracts::TableRecognitionResult& res);
    void populateDocumentUi(const contracts::DocumentRecognitionResult& res);
    void populateFormulaUi(const contracts::FormulaRecognitionResult& res);

    std::shared_ptr<const contracts::ImageBuffer> sourceBuffer_;
    contracts::SettingsData settings_{};
    std::shared_ptr<contracts::IAiToolboxService> aiService_;
    std::shared_ptr<std::stop_source> request_;
    contracts::ISettingsStore* settingsStore_ = nullptr;
    AiRecognitionMode mode_ = AiRecognitionMode::Table;

    contracts::TableRecognitionResult tableResult_{};
    contracts::DocumentRecognitionResult docResult_{};
    contracts::FormulaRecognitionResult formulaResult_{};

    OcrImagePane* imagePane_ = nullptr;
    QWidget* sourcePane_ = nullptr;
    QLabel* titleLabel_ = nullptr;
    QLabel* engineBadge_ = nullptr;
    QWidget* documentToolbar_ = nullptr;
    QWidget* documentModeButtons_ = nullptr;
    QStackedWidget* resultStack_ = nullptr;
    QStackedWidget* modeStack_ = nullptr;
    QStackedWidget* footerStack_ = nullptr;
    QWidget* statusPage_ = nullptr;
    QLabel* statusTitle_ = nullptr;
    QLabel* statusDetail_ = nullptr;
    QProgressBar* progress_ = nullptr;
    QPlainTextEdit* recognitionPreview_ = nullptr;
    QPushButton* cancelRecognition_ = nullptr;
    QPushButton* retryRecognition_ = nullptr;
    QTableWidget* tableGrid_ = nullptr;
    QStackedWidget* docSubStack_ = nullptr;
    QPlainTextEdit* markdownEditor_ = nullptr;
    QTextBrowser* markdownPreview_ = nullptr;
    QPushButton* markdownSourceButton_ = nullptr;
    QPushButton* markdownPreviewButton_ = nullptr;
    FormulaCardWidget* formulaCard_ = nullptr;
    QPlainTextEdit* latexEditor_ = nullptr;
    QLabel* statusLabel_ = nullptr;
};

}  // namespace swooframe::ui
