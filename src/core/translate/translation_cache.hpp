#pragma once

#include "translation_internal.hpp"

#include <mutex>
#include <optional>
#include <type_traits>

#include <QCache>

namespace swooframe::core::translation {

using Paragraphs = std::vector<OcrParagraph>;

QByteArray fingerprint(const TranslateRequest& request, const QUrl& endpoint, const QString& model,
                       const QString& source, const QString& target);
QByteArray imageFingerprint(const ImageBuffer& image, std::stop_token stop);
QByteArray textsKey(const QByteArray& scope, std::span<const OcrParagraph> paragraphs);
QByteArray pictureKey(const QByteArray& scope, const QByteArray& image, std::span<const OcrParagraph> paragraphs);
QByteArray ocrKey(const QByteArray& image, const QString& language);
qsizetype cacheCost(const Rows& rows);
qsizetype cacheCost(const Paragraphs& paragraphs);
qsizetype cacheCost(const TranslationOutcome& result);

class TranslationCache {
public:
    uint64_t generation() const;
    void clear();

    template <class T>
    std::optional<T> get(const QByteArray& key, uint64_t generation) {
        const std::scoped_lock lock(mutex_);
        if (generation != generation_) return {};
        const auto* value = cache<T>().object(key);
        return value ? std::optional<T>(*value) : std::nullopt;
    }

    template <class T>
    void put(const QByteArray& key, const T& value, uint64_t generation) {
        const auto cost = std::max<qsizetype>(cacheCost(value), 16 * 1024);
        const std::scoped_lock lock(mutex_);
        if (generation == generation_ && cost <= cache<T>().maxCost())
            cache<T>().insert(key, new T(value), cost);
    }

private:
    template <class T>
    auto& cache() {
        if constexpr (std::is_same_v<T, Rows>) return text_;
        else if constexpr (std::is_same_v<T, Paragraphs>) return ocr_;
        else return pictures_;
    }

    mutable std::mutex mutex_;
    uint64_t generation_ = 0;
    QCache<QByteArray, Rows> text_{8 * 1024 * 1024};
    QCache<QByteArray, Paragraphs> ocr_{8 * 1024 * 1024};
    QCache<QByteArray, TranslationOutcome> pictures_{8 * 1024 * 1024};
};

}  // namespace swooframe::core::translation
