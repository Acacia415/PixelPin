#include "translation_cache.hpp"

#include <QDateTime>
#include <QJsonArray>
#include <QRandomGenerator>
#include <QUuid>

#include "swooframe/contracts/core_factories.hpp"

namespace swooframe::core::translation {
namespace {

using Clock = std::chrono::steady_clock;
using namespace std::chrono_literals;
using Update = ITranslatorService::StreamCallback;

bool pictureProvider(TranslateProviderKind provider) {
    return provider == TranslateProviderKind::BaiduImage || provider == TranslateProviderKind::YoudaoImage;
}

QString sourceLanguage(const TranslateRequest& request) {
    auto lang = QString::fromStdString(request.sourceLang).trimmed();
    return lang.isEmpty() ? QStringLiteral("auto") : lang;
}

Paragraphs compactParagraphs(std::span<const OcrParagraph> paragraphs) {
    Paragraphs result;
    for (const auto& paragraph : paragraphs) {
        auto text = QString::fromStdString(paragraph.text).trimmed();
        if (text.isEmpty()) continue;
        auto bounds = paragraph.bounds;
        if (!bounds.isValid() && !paragraph.lines.empty()) {
            int64_t left = INT32_MAX, top = INT32_MAX, right = INT32_MIN, bottom = INT32_MIN;
            for (const auto& line : paragraph.lines) {
                const auto b = line.bounds;
                if (!b.isValid() || int64_t(b.x) + b.width > INT32_MAX || int64_t(b.y) + b.height > INT32_MAX) continue;
                left = std::min<int64_t>(left, b.x);
                top = std::min<int64_t>(top, b.y);
                right = std::max<int64_t>(right, b.right());
                bottom = std::max<int64_t>(bottom, b.bottom());
            }
            if (right > left && bottom > top && right - left <= INT32_MAX && bottom - top <= INT32_MAX)
                bounds = {int(left), int(top), int(right - left), int(bottom - top)};
        }
        result.push_back({text.toStdString(), bounds, {}});
    }
    return result;
}

void publish(const Update& update, const TranslatedBlock& block, std::stop_token stop) {
    checkStop(stop);
    if (update) update(block);
    checkStop(stop);
}

TranslationOutcome replay(TranslationOutcome outcome, const Update& update, std::stop_token stop) {
    outcome.fromCache = true;
    checkStop(stop);
    if (update) for (const auto& block : outcome.blocks) publish(update, block, stop);
    return outcome;
}

TranslatedBlock makeBlock(std::span<const OcrParagraph> sources, std::size_t index, const TextRow& row, bool done) {
    if (sources.empty()) return {index, {}, row.source.toStdString(), row.translation.toStdString(), done};
    return {index, sources[index].bounds, sources[index].text, row.translation.toStdString(), done};
}

void append(TranslationOutcome& outcome, TranslatedBlock block, const Update& update, std::stop_token stop) {
    publish(update, block, stop);
    if (!outcome.fullTranslatedText.empty()) outcome.fullTranslatedText += '\n';
    outcome.fullTranslatedText += block.translatedText;
    outcome.blocks.push_back(std::move(block));
}

QByteArray saltFor(TranslateProviderKind provider) {
    if (provider == TranslateProviderKind::BaiduImage)
        return QByteArray::number(QRandomGenerator::global()->bounded(1000000000));
    return QUuid::createUuid().toByteArray(QUuid::Id128);
}

std::vector<std::size_t> textCosts(std::span<const OcrParagraph> sources) {
    std::vector<std::size_t> result;
    result.reserve(sources.size());
    for (const auto& source : sources)
        result.push_back(static_cast<std::size_t>(QString::fromStdString(source.text).toUcs4().size()));
    return result;
}

std::size_t nextEnd(std::span<const std::size_t> costs, std::size_t start) {
    if (!start && costs.size() <= 12) {
        std::size_t total = 0;
        for (auto cost : costs) total += cost;
        if (total <= 3000) return costs.size();
    }
    const auto maxRows = start == 0 ? 4u : 28u;
    const auto maxChars = start == 0 ? 900u : 4600u;
    auto end = start + 1;
    auto total = costs[start];
    while (end < costs.size() && end - start < maxRows && total + costs[end] <= maxChars) total += costs[end++];
    return end;
}

class TranslatorService final : public ITranslatorService {
public:
    TranslationOutcome translate(const TranslateRequest& request, StreamCallback update,
                                  std::stop_token stop) override {
        try {
            checkStop(stop);
            if (request.image.empty() && request.precomputedOcr.empty())
                throw ServiceError("Provide a screenshot or OCR paragraphs");
            const auto epoch = cache_.generation();
            if (pictureProvider(request.provider)) return translatePicture(request, update, stop, epoch);
            if (request.provider != TranslateProviderKind::LocalOllama && request.provider != TranslateProviderKind::OpenAiCompatible)
                throw ServiceError("Unknown translation provider");
            return translateAi(request, update, stop, epoch);
        } catch (const ServiceError& error) {
            return {false, false, stop.stop_requested() ? "Translation cancelled" : error.what(), {}, {}};
        } catch (const std::exception&) {
            return {false, false, stop.stop_requested() ? "Translation cancelled" : "Translation could not complete", {}, {}};
        }
    }

    ConnectivityReport verifyConnectivity(const TranslateRequest& config, std::stop_token stop) override {
        const auto start = Clock::now();
        ConnectivityReport report;
        try {
            checkStop(stop);
            HttpClient client(config.proxy);
            TranslateRequest sample;
            sample.provider = config.provider;
            sample.apiBaseUrl = config.apiBaseUrl;
            sample.apiKey = config.apiKey;
            sample.appIdOrKey = config.appIdOrKey;
            sample.appSecret = config.appSecret;
            sample.modelName = config.modelName;
            sample.sourceLang = "en";
            sample.targetLang = "zh-CHS";
            sample.enableFallback = false;

            QString translated;
            if (pictureProvider(sample.provider)) {
                const auto upload = preparePicture(probePicture(), sample.provider, false, stop);
                const auto post = pictureRequest(sample, upload, "zh-CHS", saltFor(sample.provider),
                                                 QByteArray::number(QDateTime::currentSecsSinceEpoch()));
                const auto response = client.post(post, 12s, 24 * 1024 * 1024, stop);
                report.httpStatus = response.status;
                const auto result = parsePicture(response, sample.provider, upload);
                for (const auto& block : result.blocks) {
                    if (block.translatedText.empty()) continue;
                    translated = QString::fromStdString(block.translatedText);
                    break;
                }
                if (translated.isEmpty() && result.renderedImage) translated = QStringLiteral("图片服务已返回译图");
            } else {
                if (sample.provider != TranslateProviderKind::LocalOllama && sample.provider != TranslateProviderKind::OpenAiCompatible)
                    throw ServiceError("Unknown translation provider");
                auto ai = chatConfig(sample);
                const Paragraphs greeting{{"Hello, Swooframe!", {}, {}}};
                const auto messages = chatMessages(sample, "en", "zh-CHS", greeting, false, stop);
                const auto rows = translateChat(client, ai, messages, false, greeting, 18s, stop, report.httpStatus, {});
                if (!rows.empty()) translated = rows.front().translation.trimmed();
            }
            checkStop(stop);
            if (translated.isEmpty()) throw ServiceError("接口返回了空译文，请检查模型或服务状态");
            for (const auto* secret : {&sample.apiKey, &sample.appSecret, &sample.appIdOrKey}) {
                if (!secret->empty()) translated.replace(QString::fromStdString(*secret), QStringLiteral("[已隐藏]"));
            }
            report.message = translated.toStdString();
            report.ok = true;
        } catch (const ServiceError& error) {
            if (error.httpStatus) report.httpStatus = error.httpStatus;
            report.message = stop.stop_requested() ? "Translation cancelled" : error.what();
        } catch (const std::exception&) {
            report.message = "Translation connectivity check could not complete";
        }
        report.latencyMs = std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - start).count();
        return report;
    }

    void clearCache() override { cache_.clear(); }

private:
    TranslationOutcome translatePicture(const TranslateRequest& request, const Update& update,
                                        std::stop_token stop, uint64_t epoch) {
        if (request.image.empty()) throw ServiceError("Picture translation requires a screenshot");
        const auto target = effectiveTarget(request, request.precomputedOcr);
        const auto scope = fingerprint(request, {}, {}, sourceLanguage(request), target);
        const auto key = pictureKey(scope, imageFingerprint(request.image, stop), {});
        if (auto cached = cache_.get<TranslationOutcome>(key, epoch)) return replay(std::move(*cached), update, stop);
        const auto upload = preparePicture(request.image, request.provider, false, stop);
        const auto post = pictureRequest(request, upload, target, saltFor(request.provider),
                                         QByteArray::number(QDateTime::currentSecsSinceEpoch()));
        HttpClient client(request.proxy);
        const auto response = client.post(post, 12s, 24 * 1024 * 1024, stop);
        auto outcome = parsePicture(response, request.provider, upload);
        if (update) for (const auto& block : outcome.blocks) publish(update, block, stop);
        checkStop(stop);
        cache_.put(key, outcome, epoch);
        return outcome;
    }

    Paragraphs readSources(const TranslateRequest& request, const QByteArray& imageKey, const QString& source,
                           std::stop_token stop, uint64_t epoch) {
        if (!request.precomputedOcr.empty()) return compactParagraphs(request.precomputedOcr);
        if (request.image.empty()) return {};
        const auto key = ocrKey(imageKey, source);
        if (auto cached = cache_.get<Paragraphs>(key, epoch)) return std::move(*cached);
        const auto result = ocr_->recognize(request.image, {.language = source.toStdString(), .detectQrCodes = false}, stop);
        checkStop(stop);
        if (!result.ok && !request.useVisionDirect) throw ServiceError(result.errorMessage);
        auto paragraphs = compactParagraphs(result.paragraphs);
        if (result.ok) cache_.put(key, paragraphs, epoch);
        return paragraphs;
    }

    TranslationOutcome translateAi(const TranslateRequest& request, const Update& update,
                                   std::stop_token stop, uint64_t epoch) {
        auto ai = chatConfig(request);
        const bool vision = request.useVisionDirect;
        if (vision && request.image.empty()) throw ServiceError("Vision translation requires a screenshot");
        const auto source = sourceLanguage(request);
        const auto imageKey = vision || request.precomputedOcr.empty() ? imageFingerprint(request.image, stop) : QByteArray{};
        const auto paragraphs = readSources(request, imageKey, source, stop, epoch);
        if (paragraphs.empty() && !vision) throw ServiceError("The screenshot has no text to translate");
        const auto target = effectiveTarget(request, paragraphs);
        const auto scope = fingerprint(request, ai.endpoint, ai.model, source, target);
        HttpClient client(request.proxy);
        int status = 0;
        TranslationOutcome outcome;

        if (vision) {
            const auto key = pictureKey(scope, imageKey, paragraphs);
            if (auto cached = cache_.get<TranslationOutcome>(key, epoch)) return replay(std::move(*cached), update, stop);
            const auto messages = chatMessages(request, source, target, paragraphs, true, stop);
            const auto rows = translateChat(client, ai, messages, paragraphs.empty(), paragraphs, 35s, stop, status,
                [&](std::size_t index, const TextRow& row) {
                    if (update && (paragraphs.empty() || index < paragraphs.size()))
                        publish(update, makeBlock(paragraphs, index, row, false), stop);
                });
            for (std::size_t i = 0; i < rows.size(); ++i) append(outcome, makeBlock(paragraphs, i, rows[i], true), update, stop);
            cache_.put(key, outcome, epoch);
            return outcome;
        }

        const auto costs = textCosts(paragraphs);
        outcome.fromCache = true;
        for (std::size_t start = 0; start < paragraphs.size();) {
            checkStop(stop);
            const auto end = nextEnd(costs, start);
            const auto batch = std::span(paragraphs).subspan(start, end - start);
            const auto key = textsKey(scope, batch);
            auto rows = cache_.get<Rows>(key, epoch);
            const bool fetched = !rows;
            if (fetched) {
                outcome.fromCache = false;
                const auto messages = chatMessages(request, source, target, batch, false, stop);
                rows = translateChat(client, ai, messages, false, batch, 35s, stop, status,
                    [&](std::size_t index, const TextRow& row) {
                        if (update && index < batch.size())
                            publish(update, makeBlock(paragraphs, start + index, row, false), stop);
                    });
            }
            for (std::size_t i = 0; i < rows->size(); ++i)
                append(outcome, makeBlock(paragraphs, start + i, (*rows)[i], true), update, stop);
            if (fetched) cache_.put(key, *rows, epoch);
            start = end;
        }
        return outcome;
    }

    TranslationCache cache_;
    std::unique_ptr<IOcrEngine> ocr_ = createOcrEngine();
};

}  // namespace
}  // namespace swooframe::core::translation

namespace swooframe::core {
std::unique_ptr<contracts::ITranslatorService> createTranslatorService() {
    return std::make_unique<translation::TranslatorService>();
}
}  // namespace swooframe::core
