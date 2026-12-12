#pragma once

#include <cstdint>
#include <memory>
#include <stop_token>

#include <QImage>
#include <QString>
#include <QWidget>

#include "pixelpin/contracts/i_ai_toolbox_and_system.hpp"
#include "pixelpin/contracts/i_settings_store.hpp"
#include "pixelpin/contracts/image_buffer.hpp"
#include "pixelpin/contracts/settings_data.hpp"
#include "ui/foundation/dwm_glass_helper.hpp"

class QCloseEvent;
class QComboBox;
class QLabel;
class QPlainTextEdit;
class QProgressBar;
class QPushButton;
class QStackedWidget;
class QTableWidget;
class QTextBrowser;

namespace pixelpin::ui {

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

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    QString latex_;
    QString svgXml_;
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
    QString copyFormulaMathMl();

    bool exportTableToXlsx(const QString& outputPath);
    bool exportTableToCsv(const QString& outputPath);
    bool exportDocumentToFile(const QString& outputPath, contracts::DocumentExportFormat format);
    bool exportFormulaToSvg(const QString& outputPath);

    [[nodiscard]] OcrImagePane* sourceImagePane() const noexcept { return imagePane_; }
    [[nodiscard]] QComboBox* modeCombo() const noexcept { return modeCombo_; }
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

protected:
    void closeEvent(QCloseEvent* event) override;

private:
    QWidget* buildRecognitionStatus();
    void stopRecognition();
    void setRecognitionStatus(const QString& title, const QString& detail, bool working);
    [[nodiscard]] bool checkAllowedExportPath(const QString& outputPath);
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
    QComboBox* modeCombo_ = nullptr;
    QStackedWidget* resultStack_ = nullptr;
    QStackedWidget* modeStack_ = nullptr;
    QWidget* statusPage_ = nullptr;
    QLabel* statusTitle_ = nullptr;
    QLabel* statusDetail_ = nullptr;
    QProgressBar* progress_ = nullptr;
    QPushButton* cancelRecognition_ = nullptr;
    QPushButton* retryRecognition_ = nullptr;
    QTableWidget* tableGrid_ = nullptr;
    QStackedWidget* docSubStack_ = nullptr;
    QPlainTextEdit* markdownEditor_ = nullptr;
    QTextBrowser* markdownPreview_ = nullptr;
    QPushButton* docTogglePreviewBtn_ = nullptr;
    FormulaCardWidget* formulaCard_ = nullptr;
    QPlainTextEdit* latexEditor_ = nullptr;
    QLabel* statusLabel_ = nullptr;
};

}  // namespace pixelpin::ui
