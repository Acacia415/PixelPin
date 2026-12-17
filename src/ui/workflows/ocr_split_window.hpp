#pragma once

#include <memory>
#include <optional>
#include <utility>
#include <vector>

#include <QImage>
#include <QPointF>
#include <QRectF>
#include <QString>
#include <QWidget>

#include "swooframe/contracts/i_ocr_engine.hpp"
#include "swooframe/contracts/image_buffer.hpp"
#include "swooframe/contracts/settings_data.hpp"
#include "swooframe/fakes/fake_ocr_engine.hpp"
#include "ui/foundation/dwm_glass_helper.hpp"
#include "ui/pin/pin_ocr_text_layer.hpp"

class QCheckBox;
class QComboBox;
class QFrame;
class QLabel;
class QLineEdit;
class QJsonValue;
class QPlainTextEdit;
class QPushButton;
class QSplitter;
class QStackedWidget;

namespace swooframe::contracts { class ISettingsStore; }

namespace swooframe::ui {

class ToggleSwitchWidget;
class OcrWorker;

class OcrImagePane final : public QWidget {
    Q_OBJECT

public:
    explicit OcrImagePane(const QImage& image, QWidget* parent = nullptr,
                          QColor background = QColor(QStringLiteral("#f3f5f8")));

    void setImage(const QImage& image);
    void setOcrResult(const contracts::OcrResult& result);
    void clearSelection(bool notify = true);
    void setHighlightIndices(std::vector<int> indices);

    [[nodiscard]] const QImage& image() const noexcept { return image_; }
    [[nodiscard]] PinOcrTextLayer& textLayer() noexcept { return layer_; }
    [[nodiscard]] const PinOcrTextLayer& textLayer() const noexcept { return layer_; }
    [[nodiscard]] QRectF fittedImageRect() const noexcept;
    [[nodiscard]] QPointF mapToSource(const QPointF& widgetLocal) const noexcept;
    [[nodiscard]] QPointF mapFromSource(const QPointF& sourcePt) const noexcept;
    [[nodiscard]] QString selectedText() const { return layer_.selectedText(false); }

signals:
    void selectionChanged();
    void positionClicked(int cellIndex);
    void copyRequested();
    void referenceClicked(const QString& payload, bool isQrCode);

protected:
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void contextMenuEvent(QContextMenuEvent* event) override;

private:
    QImage image_;
    QColor background_;
    PinOcrTextLayer layer_;
    bool draggedDuringPress_ = false;
};

class OcrSplitWindow final : public GlassDialog {
    Q_OBJECT

public:
    explicit OcrSplitWindow(
        const contracts::ImageBuffer& imageBuffer,
        const contracts::SettingsData& settings = {},
        contracts::IOcrEngine* ocrEngine = nullptr,
        std::optional<contracts::OcrResult> cachedResult = std::nullopt,
        QWidget* parent = nullptr, OcrWorker* worker = nullptr);
    void setOcrEngine(contracts::IOcrEngine* ocrEngine);
    bool runRecognition();
    void applyOcrResult(const contracts::OcrResult& result);

    void setParagraphLayoutMode(int mode);  // 0 = smart paragraphs, 1 = merge lines, 2 = preserve lines
    [[nodiscard]] int paragraphLayoutMode() const noexcept { return layoutMode_; }
    void setRemoveSpaces(bool removeSpaces);
    void setShowOriginalPane(bool visible);
    void setTopmostWindow(bool topmost);

    void openFindBar();
    void closeFindBar();
    int findMatches(const QString& query, bool stepBackward = false);
    QString copyActiveText();
    void loadWindowPreferences(contracts::ISettingsStore* store);
    void configureCopyConfirmation(int flag, const QString& initialText, contracts::ISettingsStore* store);

    [[nodiscard]] OcrImagePane* imagePane() const noexcept { return imagePane_; }
    [[nodiscard]] QPlainTextEdit* editor() const noexcept { return editor_; }
    [[nodiscard]] QWidget* findBar() const noexcept { return findBar_; }
    [[nodiscard]] QLineEdit* findInput() const noexcept { return findInput_; }
    [[nodiscard]] QLabel* findCountLabel() const noexcept { return findCountLabel_; }
    [[nodiscard]] QComboBox* layoutCombo() const noexcept { return layoutCombo_; }
    [[nodiscard]] QCheckBox* removeSpacesCheck() const noexcept { return removeSpacesCheck_; }
    [[nodiscard]] QCheckBox* showOriginalCheck() const noexcept { return showOriginalCheck_; }
    [[nodiscard]] QComboBox* languageCombo() const noexcept { return languageCombo_; }
    [[nodiscard]] QPushButton* copyButton() const noexcept { return copyButton_; }
    [[nodiscard]] ToggleSwitchWidget* directCopySwitch() const noexcept { return directCopySwitch_; }
    [[nodiscard]] std::pair<int, int> linkedEditorHighlightSpan() const noexcept { return linkedEditorSpan_; }

signals:
    void textCopied(const QString& copiedText);
    void closeSourcePinRequested();
    void recognitionUpdated(const contracts::OcrResult& result);
    void qrOrLinkActivated(const QString& payload, bool isQrCode);

protected:
    void keyPressEvent(QKeyEvent* event) override;
    void closeEvent(QCloseEvent* event) override;

private:
    QWidget* buildTitleBar();
    void applyTextFont();
    void saveWindowOption(const QString& key, const QJsonValue& value);
    void rebuildFormattedDocument();
    void refreshRecognitionLanguages();
    void onImageSelectionChanged();
    void onEditorCursorOrSelectionChanged();
    void applyEditorExtraSelections();
    void showReferenceBanner(const QString& payload, bool isQrCode);

    contracts::ImageBuffer sourceBuffer_;
    QImage sourceImage_;
    contracts::SettingsData settings_{};
    std::unique_ptr<fakes::FakeOcrEngine> fallbackOcr_;
    contracts::IOcrEngine* ocrEngine_ = nullptr;
    OcrWorker* worker_ = nullptr;
    std::shared_ptr<std::stop_source> request_;
    contracts::OcrResult currentResult_{};

    int layoutMode_ = 0;
    int punctuationMode_ = 0;
    int verticalOrder_ = 0;
    int fontSizeLevel_ = 0;
    bool highlightSelection_ = true;
    bool removeSpaces_ = false;
    bool syncingLink_ = false;
    std::vector<int> editorOffsetToCell_;
    std::vector<int> cellToEditorOffset_;
    std::pair<int, int> linkedEditorSpan_{-1, -1};
    std::vector<std::pair<int, int>> findSpans_;
    int activeFindIdx_ = -1;

    QSplitter* splitter_ = nullptr;
    QWidget* sourcePane_ = nullptr;
    OcrImagePane* imagePane_ = nullptr;
    QFrame* referenceCard_ = nullptr;
    QLabel* referenceLabel_ = nullptr;
    QString activeReferencePayload_;

    QComboBox* layoutCombo_ = nullptr;
    QComboBox* punctuationCombo_ = nullptr;
    QComboBox* verticalCombo_ = nullptr;
    QComboBox* fontSizeCombo_ = nullptr;
    QCheckBox* highlightCheck_ = nullptr;
    QCheckBox* closeAfterAllCheck_ = nullptr;
    QCheckBox* closeAfterSelectionCheck_ = nullptr;
    QCheckBox* copyOnCloseCheck_ = nullptr;
    contracts::ISettingsStore* windowPreferencesStore_ = nullptr;
    QCheckBox* removeSpacesCheck_ = nullptr;
    QCheckBox* showOriginalCheck_ = nullptr;
    QPushButton* topmostButton_ = nullptr;

    QWidget* findBar_ = nullptr;
    QLineEdit* findInput_ = nullptr;
    QLabel* findCountLabel_ = nullptr;
    QStackedWidget* rightStack_ = nullptr;
    QPlainTextEdit* editor_ = nullptr;
    QLabel* statusLabel_ = nullptr;
    QPushButton* copyButton_ = nullptr;
    ToggleSwitchWidget* directCopySwitch_ = nullptr;
    QComboBox* languageCombo_ = nullptr;
    QLabel* languageLabel_ = nullptr;
    QCheckBox* closeSourceCheck_ = nullptr;
    contracts::ISettingsStore* confirmationStore_ = nullptr;
    int confirmationFlag_ = 0;
    bool copyOnClose_ = false, closeAfterAll_ = true, closeAfterSelection_ = false;
    bool confirmationClosing_ = false, copiedBeforeClosing_ = false;
};

}  // namespace swooframe::ui
