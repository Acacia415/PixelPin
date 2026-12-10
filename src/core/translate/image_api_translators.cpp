#include "translation_internal.hpp"

#include <QBuffer>
#include <QCryptographicHash>
#include <QGuiApplication>
#include <QImage>
#include <QImageWriter>
#include <QJsonArray>
#include <QJsonDocument>
#include <QPainter>

#include <array>
#include <cmath>

namespace pixelpin::core::translation {
namespace {

QByteArray formBody(std::initializer_list<std::pair<QByteArray, QByteArray>> fields) {
    QByteArray body;
    for (const auto& [name, value] : fields) {
        if (!body.isEmpty()) body += '&';
        body += name + '=' + QUrl::toPercentEncoding(QString::fromUtf8(value));
    }
    return body;
}

QByteArray baiduLanguage(QString language) {
    constexpr std::pair<QLatin1StringView, const char*> map[]{
        {QLatin1StringView("zh-CHS"), "zh"}, {QLatin1StringView("zh-CHT"), "cht"},
        {QLatin1StringView("ja"), "jp"}, {QLatin1StringView("ko"), "kor"},
        {QLatin1StringView("fr"), "fra"}, {QLatin1StringView("es"), "spa"},
    };
    for (const auto& [id, code] : map) if (language.compare(id, Qt::CaseInsensitive) == 0) return code;
    return language.toUtf8();
}

QByteArray jpeg(const QImage& image, int quality) {
    QByteArray bytes;
    QBuffer buffer(&bytes);
    if (!buffer.open(QIODevice::WriteOnly)) throw ServiceError("Cannot create translation image buffer");
    QImageWriter writer(&buffer, "jpeg");
    writer.setQuality(quality);
    if (!writer.write(image)) throw ServiceError("Cannot encode the screenshot for translation");
    return bytes;
}

QImage scaledPicture(const QImage& image, QSize size, bool baidu) {
    const auto content = size;
    if (baidu) {
        size = QSize(std::max({30, content.width(), (content.height() + 2) / 3}),
                     std::max({30, content.height(), (content.width() + 2) / 3}));
    }
    QImage canvas(size, QImage::Format_RGB32);
    if (canvas.isNull()) throw ServiceError("Cannot allocate the translation image");
    canvas.fill(Qt::white);
    QPainter painter(&canvas);
    painter.setRenderHint(QPainter::SmoothPixmapTransform);
    painter.drawImage(QRect(QPoint(0, 0), content), image);
    painter.end();
    return canvas;
}

PixelRect mappedBounds(const QJsonValue& value, const PictureUpload& upload) {
    if (upload.original.isEmpty() || upload.content.isEmpty()) return {};
    auto parts = value.toArray();
    if (value.isString()) {
        for (const auto& part : value.toString().split(u',')) parts.append(part);
    }
    if (parts.size() != 4) return {};
    std::array<double, 4> numbers;
    for (qsizetype i = 0; i < 4; ++i) {
        bool ok = true;
        const auto part = parts.at(i);
        numbers[i] = part.isString() ? part.toString().toDouble(&ok) : part.toDouble(NAN);
        if (!ok || !std::isfinite(numbers[i]) || std::abs(numbers[i]) > 1000000) return {};
    }
    if (numbers[2] <= 0 || numbers[3] <= 0) return {};
    const auto w = double(upload.content.width()), h = double(upload.content.height());
    const auto scaleX = upload.original.width() / w, scaleY = upload.original.height() / h;
    const int x = static_cast<int>(std::floor(std::clamp(numbers[0], 0.0, w) * scaleX));
    const int y = static_cast<int>(std::floor(std::clamp(numbers[1], 0.0, h) * scaleY));
    const int right = std::min(upload.original.width(), static_cast<int>(std::ceil(std::clamp(numbers[0] + numbers[2], 0.0, w) * scaleX)));
    const int bottom = std::min(upload.original.height(), static_cast<int>(std::ceil(std::clamp(numbers[1] + numbers[3], 0.0, h) * scaleY)));
    return right > x && bottom > y ? PixelRect{x, y, right - x, bottom - y} : PixelRect{};
}

QString firstText(const QJsonObject& object, const char* first, const char* second) {
    auto value = object.value(first).toString().trimmed();
    return value.isEmpty() ? object.value(second).toString().trimmed() : value;
}

std::string cloudError(const QString& code, bool baidu) {
    const std::string label = baidu ? "Baidu picture translation" : "Youdao picture translation";
    if (code == (baidu ? "54001" : "202")) return label + " rejected the signature";
    if (code == (baidu ? "52003" : "108")) return label + " rejected the application ID";
    if (code == (baidu ? "54003" : "411")) return label + " rate limit reached";
    if (code == (baidu ? "58002" : "110")) return label + " is unavailable for this application";
    if (code == (baidu ? "54004" : "401")) return label + " quota or balance is insufficient";
    if (code.size() <= 8 && std::all_of(code.begin(), code.end(), [](QChar ch) { return ch >= u'0' && ch <= u'9'; }))
        return label + " failed with code " + code.toStdString();
    return label + " returned an invalid error code";
}

}  // namespace

PictureUpload preparePicture(const ImageBuffer& image, TranslateProviderKind provider, bool vision,
                             std::stop_token stop, int visionLongEdge, int visionQuality) {
    if (image.empty()) throw ServiceError("Translation requires a screenshot");
    const bool baidu = !vision && provider == TranslateProviderKind::BaiduImage;
    const QSize original(image.width(), image.height());
    const QImage rgba(image.data(), image.width(), image.height(), image.stride(), QImage::Format_RGBA8888);
    const auto longest = std::max(original.width(), original.height());
    const auto factor = std::min(1.0, double(vision ? visionLongEdge : 4096) / longest);
    QSize size(std::max(1, static_cast<int>(original.width() * factor)),
               std::max(1, static_cast<int>(original.height() * factor)));
    for (;;) {
        checkStop(stop);
        auto encoded = jpeg(scaledPicture(rgba, size, baidu), vision ? visionQuality : 80);
        if (vision || encoded.size() <= 3000000) return {std::move(encoded), original, size};
        if (size.width() == 1 && size.height() == 1) throw ServiceError("Translation image exceeds the upload limit");
        size = QSize(std::max(1, size.width() * 3 / 4), std::max(1, size.height() * 3 / 4));
    }
}

Post pictureRequest(const TranslateRequest& request, const PictureUpload& upload, const QString& target,
                    QByteArray salt, QByteArray timestamp) {
    const auto key = QByteArray::fromStdString(request.appIdOrKey).trimmed();
    const auto secret = QByteArray::fromStdString(request.appSecret).trimmed();
    if (key.isEmpty() || secret.isEmpty()) throw ServiceError("Picture translation requires an application ID and secret");
    if (upload.jpeg.isEmpty()) throw ServiceError("Picture translation requires a JPEG upload");
    auto source = QString::fromStdString(request.sourceLang).trimmed();
    if (source.isEmpty()) source = QStringLiteral("auto");
    const bool baidu = request.provider == TranslateProviderKind::BaiduImage;
    if (baidu) {
        const QByteArray cuid("APICUID"), mac("mac");
        const auto digest = QCryptographicHash::hash(upload.jpeg, QCryptographicHash::Md5).toHex();
        const auto signature = QCryptographicHash::hash(key + digest + salt + cuid + mac + secret, QCryptographicHash::Md5).toHex();
        const auto query = formBody({{"appid", key}, {"salt", salt}, {"cuid", cuid}, {"mac", mac}, {"sign", signature},
            {"from", baiduLanguage(source)}, {"to", baiduLanguage(target)}, {"paste", "1"}, {"version", "3"}});
        QUrl url(QStringLiteral("https://fanyi-api.baidu.com/api/trans/sdk/picture"));
        url.setQuery(QString::fromLatin1(query), QUrl::StrictMode);
        const auto boundary = "PixelPin-" + salt + '-' + timestamp;
        const auto body = "--" + boundary + "\r\nContent-Disposition: form-data; name=\"image\"; filename=\"image.jpg\"\r\n"
                          "Content-Type: image/jpeg\r\n\r\n" + upload.jpeg + "\r\n--" + boundary + "--\r\n";
        return {url, body, "multipart/form-data; boundary=" + boundary, {}, false};
    }

    const auto encoded = upload.jpeg.toBase64();
    const auto input = encoded.size() <= 20 ? encoded : encoded.first(10) + QByteArray::number(encoded.size()) + encoded.last(10);
    const auto signature = QCryptographicHash::hash(key + input + salt + timestamp + secret, QCryptographicHash::Sha256).toHex();
    const auto body = formBody({{"q", encoded}, {"from", source.toUtf8()}, {"to", target.toUtf8()}, {"appKey", key},
        {"salt", salt}, {"sign", signature}, {"signType", "v3"}, {"curtime", timestamp}, {"type", "1"},
        {"docType", "json"}, {"render", "1"}});
    return {QUrl(QStringLiteral("https://openapi.youdao.com/ocrtransapi/v2")),
            body, "application/x-www-form-urlencoded; charset=utf-8", {}, false};
}

TranslationOutcome parsePicture(const Response& response, TranslateProviderKind provider, const PictureUpload& upload,
                                bool verifying) {
    if (response.status < 200 || response.status >= 300)
        throw ServiceError("Picture translation request failed (HTTP " + std::to_string(response.status) + ")", response.status);
    const auto document = QJsonDocument::fromJson(response.body);
    if (!document.isObject()) throw ServiceError("Picture translation response is invalid", response.status);
    auto object = document.object();
    const bool baidu = provider == TranslateProviderKind::BaiduImage;
    const auto status = object.value(baidu ? "error_code" : "errorCode");
    const auto code = status.toVariant().toString().trimmed();
    if (!code.isEmpty() && code != "0" && !(baidu && code == "52000"))
        throw ServiceError(cloudError(code, baidu), response.status);
    if (baidu && object.contains("data")) {
        const auto data = object.value("data");
        object = data.isObject() ? data.toObject() : QJsonDocument::fromJson(data.toString().toUtf8()).object();
    }

    auto entries = object.value(baidu ? "content" : "resRegions").toArray();
    if (entries.isEmpty() && baidu) entries = object.value("resRegions").toArray();
    TranslationOutcome outcome;
    for (const auto value : entries) {
        const auto entry = value.toObject();
        auto translated = firstText(entry, "tranContent", "dst");
        if (translated.isEmpty()) continue;
        const auto source = firstText(entry, "context", "src");
        auto bounds = mappedBounds(entry.value("boundingBox"), upload);
        if (!bounds.isValid()) bounds = mappedBounds(entry.value("rect"), upload);
        if (!outcome.fullTranslatedText.empty()) outcome.fullTranslatedText += '\n';
        outcome.fullTranslatedText += translated.toStdString();
        outcome.blocks.push_back({outcome.blocks.size(), bounds, source.toStdString(), translated.toStdString(), true});
    }
    auto render = object.value("pasteImg").toString().toLatin1();
    if (render.startsWith("data:image/") && render.contains(',')) render = render.mid(render.indexOf(',') + 1);
    if (outcome.blocks.empty() && !render.isEmpty()) {
        if (verifying && !QImage::fromData(QByteArray::fromBase64(render, QByteArray::AbortOnBase64DecodingErrors)).isNull()) {
            outcome.fullTranslatedText = "Picture translation service returned a rendered image";
            return outcome;
        }
        throw ServiceError("Picture translation returned an image without translated text regions", response.status);
    }
    if (outcome.blocks.empty()) throw ServiceError("Picture translation returned no translated text", response.status);
    return outcome;
}

ImageBuffer probePicture() {
    if (!qobject_cast<QGuiApplication*>(QCoreApplication::instance()))
        throw ServiceError("Picture connectivity check requires a GUI application for text rendering");
    QImage image(240, 96, QImage::Format_RGBA8888);
    image.fill(Qt::white);
    {
        QPainter painter(&image);
        QFont font("Segoe UI");
        font.setPixelSize(26);
        painter.setFont(font);
        painter.setPen(Qt::black);
        painter.drawText(image.rect(), Qt::AlignCenter, QStringLiteral("Hello, PixelPin!"));
    }
    return ImageBuffer::fromRaw(image.constBits(), image.width(), image.height(), image.bytesPerLine());
}

}  // namespace pixelpin::core::translation
