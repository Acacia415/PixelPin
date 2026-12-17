#include "translation_internal.hpp"

#include <QBuffer>
#include <QCryptographicHash>
#include <QGuiApplication>
#include <QImage>
#include <QImageReader>
#include <QImageWriter>
#include <QJsonArray>
#include <QJsonDocument>
#include <QPainter>

#include <array>
#include <cmath>

namespace swooframe::core::translation {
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

QSize canvasSize(QSize content, bool baidu) {
    if (!baidu) return content;
    return {std::max({30, content.width(), (content.height() + 2) / 3}),
            std::max({30, content.height(), (content.width() + 2) / 3})};
}

QImage paddedPicture(const QImage& image, bool baidu) {
    QImage canvas(canvasSize(image.size(), baidu), QImage::Format_RGB32);
    if (canvas.isNull()) throw ServiceError("Cannot allocate the translation image");
    canvas.fill(Qt::white);
    QPainter painter(&canvas);
    painter.drawImage(image.rect(), image, image.rect());
    painter.end();
    return canvas;
}

std::shared_ptr<const ImageBuffer> mappedPicture(QByteArray encoded, const PictureUpload& upload, bool baidu) {
    if (encoded.isEmpty() || upload.content.isEmpty() || upload.original.isEmpty()) return {};
    if (encoded.startsWith("data:image/jpeg;base64,") || encoded.startsWith("data:image/png;base64,"))
        encoded.remove(0, encoded.indexOf(',') + 1);
    auto decoded = QByteArray::fromBase64Encoding(std::move(encoded), QByteArray::AbortOnBase64DecodingErrors);
    if (!decoded || decoded.decoded.isEmpty()) return {};
    QBuffer bytes(&decoded.decoded);
    if (!bytes.open(QIODevice::ReadOnly)) return {};
    QImageReader reader(&bytes);
    const QSize expected = canvasSize(upload.content, baidu);
    if (reader.size() != expected) return {};
    auto image = reader.read();
    if (image.isNull() || image.size() != expected) return {};
    if (image.size() != upload.content) image = image.copy(QRect(QPoint(), upload.content));
    if (image.size() != upload.original)
        image = image.scaled(upload.original, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    image.convertTo(QImage::Format_RGBA8888);
    if (image.isNull()) return {};
    return std::make_shared<ImageBuffer>(ImageBuffer::fromRaw(image.constBits(), image.width(), image.height(),
                                                             static_cast<int>(image.bytesPerLine())));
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
        // Python rounds each component to the nearest even integer before clipping.
        numbers[i] = std::nearbyint(numbers[i]);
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
    const std::string label = baidu ? "百度图片翻译接口返回错误：" : "有道图片翻译接口返回错误：";
    using Message = std::pair<const char*, const char*>;
    static constexpr Message baiduMessages[] = {
        {"52001", "请求超时，请稍后重试"},
        {"52002", "百度翻译系统内部错误，请重试"},
        {"52003", "百度翻译 APP ID 未授权或填写有误，请核对控制台信息"},
        {"54000", "必填参数为空"},
        {"54001", "百度翻译签名校验失败，请检查密钥 (Secret Key) 是否填写正确"},
        {"54003", "访问频率受限，请降低调用频率或在百度翻译控制台升级为高级版"},
        {"54004", "百度翻译账户余额或当月免费字符额度不足"},
        {"58000", "客户端 IP 非法：请在百度翻译开放平台后台清空「服务器地址」IP 白名单"},
        {"58001", "百度翻译不支持当前目标语言方向"},
        {"58002", "图片翻译服务不可用，请在百度翻译开放平台确认已开通"},
        {"90107", "百度翻译实名认证尚未通过或未生效"},
    };
    static constexpr Message youdaoMessages[] = {
        {"101", "缺少必填参数"},
        {"102", "不支持的语言类型"},
        {"103", "提交的图片过大"},
        {"108", "有道智云应用 ID (APP ID) 无效，请核对设置"},
        {"110", "当前应用未绑定有道图片翻译服务实例"},
        {"111", "开发者账号无效"},
        {"113", "待翻译内容不能为空"},
        {"202", "有道签名校验失败，请检查应用密钥 (Secret Key) 是否填写正确"},
        {"206", "时间戳无效，请检查系统时间"},
        {"401", "有道智云账户已经欠费或额度不足"},
        {"411", "有道接口访问频率受限，请稍后重试"},
    };
    const std::span<const Message> messages = baidu ? std::span(baiduMessages) : std::span(youdaoMessages);
    for (const auto& [key, reason] : messages)
        if (code == QLatin1StringView(key)) return label + reason;
    if (code.size() <= 8 && std::all_of(code.begin(), code.end(), [](QChar ch) { return ch >= u'0' && ch <= u'9'; }))
        return label + "错误码 " + code.toStdString();
    return label + "服务错误";
}

}  // namespace

PictureUpload preparePicture(const ImageBuffer& image, TranslateProviderKind provider, bool vision,
                             std::stop_token stop, int visionLongEdge, int visionQuality) {
    if (image.empty()) throw ServiceError("Translation requires a screenshot");
    const bool baidu = !vision && provider == TranslateProviderKind::BaiduImage;
    const QSize original(image.width(), image.height());
    const QImage rgba(image.data(), image.width(), image.height(), image.stride(), QImage::Format_RGBA8888);
    const auto longest = std::max(original.width(), original.height());
    QImage source = rgba;
    if (vision) {
        checkStop(stop);
        if (longest > visionLongEdge)
            source = source.scaled(visionLongEdge, visionLongEdge, Qt::KeepAspectRatio, Qt::SmoothTransformation);
        return {jpeg(source, visionQuality), original, source.size()};
    }
    if (longest > 4096) {
        const auto edge = [longest](int value) { return std::max(1, int(qint64(value) * 4096 / longest)); };
        source = rgba.scaled(edge(rgba.width()), edge(rgba.height()), Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    }
    for (;;) {
        checkStop(stop);
        const auto size = source.size();
        auto encoded = jpeg(paddedPicture(source, baidu), 80);
        if (encoded.size() <= 3000000) return {std::move(encoded), original, size};
        if (size.width() == 1 && size.height() == 1) throw ServiceError("Translation image exceeds the upload limit");
        source = source.scaled(std::max(1, size.width() * 3 / 4), std::max(1, size.height() * 3 / 4),
                               Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    }
}

Post pictureRequest(const TranslateRequest& request, const PictureUpload& upload, const QString& target,
                    QByteArray salt, QByteArray timestamp) {
    const auto key = QByteArray::fromStdString(request.appIdOrKey).trimmed();
    const auto secret = QByteArray::fromStdString(request.appSecret).trimmed();
    if (key.isEmpty() || secret.isEmpty())
        throw ServiceError(request.provider == TranslateProviderKind::BaiduImage
            ? "百度图片翻译需要配置已开通图片翻译的 APP ID 与密钥" : "有道图片翻译需要配置已开通图片翻译的 APP ID 与密钥");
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
        const auto boundary = "Swooframe-" + salt + '-' + timestamp;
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

TranslationOutcome parsePicture(const Response& response, TranslateProviderKind provider, const PictureUpload& upload) {
    const bool baidu = provider == TranslateProviderKind::BaiduImage;
    const std::string label = baidu ? "百度图片翻译" : "有道图片翻译";
    if (response.status < 200 || response.status >= 300)
        throw ServiceError(label + "请求失败 (HTTP " + std::to_string(response.status) + ")", response.status);
    const auto document = QJsonDocument::fromJson(response.body);
    if (document.isNull()) throw ServiceError(label + "返回了无法读取的响应", response.status);
    if (!document.isObject()) throw ServiceError(label + "返回了无效的图片结果", response.status);
    auto object = document.object();
    const auto status = object.value(baidu ? "error_code" : "errorCode");
    const auto code = status.toVariant().toString().trimmed();
    if (!code.isEmpty() && code != "0" && !(baidu && code == "52000"))
        throw ServiceError(cloudError(code, baidu), response.status);
    if (baidu && object.contains("data")) {
        const auto data = object.value("data");
        const auto nested = data.isObject() ? QJsonDocument(data.toObject()) : QJsonDocument::fromJson(data.toString().toUtf8());
        if (!nested.isObject()) throw ServiceError(label + "返回了无效的图片结果", response.status);
        object = nested.object();
    }

    auto entries = object.value(baidu ? "content" : "resRegions");
    if (baidu && (entries.isUndefined() || entries.isNull() || (entries.isArray() && entries.toArray().isEmpty())))
        entries = object.value("resRegions");
    if (!entries.isUndefined() && !entries.isNull() && !entries.isArray())
        throw ServiceError(label + "返回了无效的译文区域", response.status);
    TranslationOutcome outcome;
    for (const auto value : entries.toArray()) {
        const auto entry = value.toObject();
        const auto translated = firstText(entry, "tranContent", "dst");
        const auto source = firstText(entry, "context", "src");
        if (source.isEmpty() && translated.isEmpty()) continue;
        const auto box = entry.value("boundingBox");
        const auto bounds = mappedBounds(box.isUndefined() || box.isNull() || (box.isString() && box.toString().isEmpty())
                                         ? entry.value("rect") : box, upload);
        if (!translated.isEmpty()) {
            if (!outcome.fullTranslatedText.empty()) outcome.fullTranslatedText += '\n';
            outcome.fullTranslatedText += translated.toStdString();
        }
        outcome.blocks.push_back({outcome.blocks.size(), bounds, source.toStdString(), translated.toStdString(), true});
    }
    outcome.renderedImage = mappedPicture(object.value("pasteImg").toString().toLatin1(), upload, baidu);
    if (!outcome.renderedImage && outcome.fullTranslatedText.empty())
        throw ServiceError(label + "未返回可用的译图或译文", response.status);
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
        painter.drawText(image.rect(), Qt::AlignCenter, QStringLiteral("Hello, Swooframe!"));
    }
    return ImageBuffer::fromRaw(image.constBits(), image.width(), image.height(), image.bytesPerLine());
}

}  // namespace swooframe::core::translation
