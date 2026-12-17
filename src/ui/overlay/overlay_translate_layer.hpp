#pragma once

#include <memory>
#include <stop_token>
#include <vector>

#include <QImage>
#include <QObject>
#include <QString>

#include "swooframe/contracts/geometry.hpp"
#include "swooframe/contracts/i_ocr_engine.hpp"
#include "swooframe/contracts/i_translator_service.hpp"
#include "swooframe/contracts/image_buffer.hpp"
#include "swooframe/contracts/settings_data.hpp"
#include "swooframe/fakes/fake_ocr_engine.hpp"
#include "swooframe/fakes/fake_translator_service.hpp"

class QPainter;

namespace swooframe::ui {

[[nodiscard]] contracts::TranslateProviderKind parseTranslateProviderKind(const std::string& rawProvider) noexcept;
[[nodiscard]] contracts::ProxyConfig parseNetworkProxyConfig(const std::string& rawProxy);

[[nodiscard]] contracts::TranslateRequest makeTranslateRequest(const contracts::SettingsData& settings);

[[nodiscard]] contracts::TranslationOutcome translateScreenshot(
    contracts::ITranslatorService& translator, contracts::IOcrEngine* ocr,
    const contracts::ImageBuffer& image, const contracts::SettingsData& settings,
    contracts::ITranslatorService::StreamCallback stream, std::stop_token stop);

[[nodiscard]] QImage renderInPlaceTranslatedImage(
    const QImage& cleanSelectionImage,
    const std::vector<contracts::TranslatedBlock>& blocks,
    const QString& fontFamily = QStringLiteral("Microsoft YaHei UI"));

[[nodiscard]] bool hasRenderedTranslation(const QSize& source, const contracts::TranslationOutcome& outcome);
[[nodiscard]] QImage renderTranslationOverlay(const QImage& source, const contracts::TranslationOutcome& outcome);

class OverlayTranslateLayer final : public QObject {
    Q_OBJECT

public:
    explicit OverlayTranslateLayer(
        contracts::ITranslatorService* translatorService = nullptr,
        contracts::IOcrEngine* ocrEngine = nullptr,
        QObject* parent = nullptr);
    ~OverlayTranslateLayer() override;

    void setServices(
        contracts::ITranslatorService* translatorService,
        contracts::IOcrEngine* ocrEngine = nullptr);

    void clear();
    void setVisibleOverlay(bool visible);
    [[nodiscard]] bool isVisibleOverlay() const noexcept { return visible_ && (!blocks_.empty() || translating_ || !statusMessage_.isEmpty()); }
    [[nodiscard]] bool hasTranslatedBlocks() const noexcept { return rendered_ || !blocks_.empty(); }
    [[nodiscard]] bool isTranslating() const noexcept { return translating_; }
    [[nodiscard]] bool lastFromCache() const noexcept { return fromCache_; }
    [[nodiscard]] int streamedUpdateCount() const noexcept { return streamedUpdateCount_; }
    [[nodiscard]] const QString& statusMessage() const noexcept { return statusMessage_; }
    [[nodiscard]] const std::vector<contracts::TranslatedBlock>& blocks() const noexcept { return blocks_; }

    bool startInPlaceTranslation(
        const contracts::ImageBuffer& selectionBuffer,
        const contracts::SettingsData& settings);

    void beginSimulatedStream(const QString& fontFamily = QStringLiteral("Microsoft YaHei UI"));
    void applyStreamBlock(const contracts::TranslatedBlock& block);
    void finishSimulatedStream(bool ok = true, const QString& errorText = {});

    void paintInPlaceBlocks(
        QPainter& worldPainter,
        const contracts::PixelRect& selection) const;

    [[nodiscard]] contracts::ImageBuffer composeTranslatedSelection(
        const contracts::ImageBuffer& cleanSelectionBuffer,
        const contracts::PixelRect& selection) const;

signals:
    void blockStreamed(const contracts::TranslatedBlock& block);
    void translationCompleted(bool fromCache);
    void translationFailed(const QString& reason);
    void translationUpdated();

private:
    std::unique_ptr<fakes::FakeTranslatorService> fallbackTranslator_;
    std::unique_ptr<fakes::FakeOcrEngine> fallbackOcr_;
    contracts::ITranslatorService* translator_ = nullptr;
    contracts::IOcrEngine* ocrEngine_ = nullptr;
    std::stop_source stopSource_;

    std::vector<contracts::TranslatedBlock> blocks_;
    std::shared_ptr<const contracts::ImageBuffer> rendered_;
    QString fontFamily_ = QStringLiteral("Microsoft YaHei UI");
    QString statusMessage_;
    int streamedUpdateCount_ = 0;
    bool visible_ = false;
    bool translating_ = false;
    bool fromCache_ = false;
};

}  // namespace swooframe::ui
