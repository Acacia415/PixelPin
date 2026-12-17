#include "translation_cache.hpp"

#include <QCryptographicHash>
#include <QJsonArray>
#include <QJsonDocument>

namespace swooframe::core::translation {
namespace {

QByteArray digest(const QJsonArray& values) {
    return QCryptographicHash::hash(QJsonDocument(values).toJson(QJsonDocument::Compact), QCryptographicHash::Sha256);
}

QString secretDigest(const std::string& secret) {
    return QString::fromLatin1(QCryptographicHash::hash(QByteArray::fromStdString(secret), QCryptographicHash::Sha256).toHex());
}

}  // namespace

QByteArray fingerprint(const TranslateRequest& request, const QUrl& endpoint, const QString& model,
                       const QString& source, const QString& target) {
    return digest({static_cast<int>(request.provider), endpoint.toString(QUrl::FullyEncoded), model, source, target,
                   request.useVisionDirect, secretDigest(request.apiKey), secretDigest(request.appIdOrKey),
                   secretDigest(request.appSecret), static_cast<int>(request.proxy.mode), secretDigest(request.proxy.address)});
}

QByteArray imageFingerprint(const ImageBuffer& image, std::stop_token stop) {
    checkStop(stop);
    QCryptographicHash hash(QCryptographicHash::Sha256);
    hash.addData(QByteArray::number(image.width()) + 'x' + QByteArray::number(image.height()) + ':');
    for (int y = 0; y < image.height(); ++y) {
        if ((y & 63) == 0) checkStop(stop);
        hash.addData(QByteArrayView(reinterpret_cast<const char*>(image.rowPtr(y)), qsizetype(image.width()) * 4));
    }
    return hash.result();
}

QByteArray textsKey(const QByteArray& scope, std::span<const OcrParagraph> paragraphs) {
    QJsonArray values{QString::fromLatin1(scope.toHex())};
    for (const auto& paragraph : paragraphs) values.append(QString::fromStdString(paragraph.text));
    return digest(values);
}

QByteArray pictureKey(const QByteArray& scope, const QByteArray& image, std::span<const OcrParagraph> paragraphs) {
    QJsonArray values{QString::fromLatin1(scope.toHex()), QString::fromLatin1(image.toHex())};
    for (const auto& paragraph : paragraphs) {
        const auto rect = paragraph.bounds;
        values.append(QJsonArray{QString::fromStdString(paragraph.text), rect.x, rect.y, rect.width, rect.height});
    }
    return digest(values);
}

QByteArray ocrKey(const QByteArray& image, const QString& language) {
    return digest({QString::fromLatin1(image.toHex()), language.toLower()});
}

qsizetype cacheCost(const Rows& rows) {
    qsizetype cost = sizeof(rows);
    for (const auto& row : rows) cost += sizeof(row) + 2 * (row.source.size() + row.translation.size());
    return cost;
}

qsizetype cacheCost(const Paragraphs& paragraphs) {
    qsizetype cost = sizeof(paragraphs);
    for (const auto& para : paragraphs) cost += sizeof(para) + static_cast<qsizetype>(para.text.size());
    return cost;
}

qsizetype cacheCost(const TranslationOutcome& result) {
    qsizetype cost = sizeof(result) + static_cast<qsizetype>(result.fullTranslatedText.size());
    if (result.renderedImage) cost += static_cast<qsizetype>(result.renderedImage->byteCount());
    for (const auto& block : result.blocks)
        cost += sizeof(block) + static_cast<qsizetype>(block.sourceText.size() + block.translatedText.size());
    return cost;
}

uint64_t TranslationCache::generation() const {
    const std::scoped_lock lock(mutex_);
    return generation_;
}

void TranslationCache::clear() {
    const std::scoped_lock lock(mutex_);
    ++generation_;
    text_.clear();
    ocr_.clear();
    pictures_.clear();
}

}  // namespace swooframe::core::translation
