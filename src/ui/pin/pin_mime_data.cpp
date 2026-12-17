#include "ui/pin/pin_mime_data.hpp"
#include "ui/pin/pin_mime_cards.hpp"

#include <QFileInfo>
#include <QMimeData>
#include <QPixmap>
#include <QRegularExpression>
#include <QUrl>

namespace swooframe::ui {
namespace {

enum PinMimeType { Image = 1, Text = 2, File = 4, Color = 8, Formula = 16 };

QStringList localFiles(const QMimeData& mime) {
    QStringList files;
    for (const QUrl& url : mime.urls()) {
        if (url.isLocalFile() && !url.toLocalFile().isEmpty()) files.append(url.toLocalFile());
    }
    return files;
}

int parseAlpha(QString token) {
    if (token.isEmpty()) return 255;
    if (token.endsWith('%')) {
        token.chop(1);
        bool ok = false;
        const double value = token.toDouble(&ok);
        return ok && value >= 0 && value <= 100 ? qRound(value * 2.55) : -1;
    }
    bool ok = false;
    const double value = token.toDouble(&ok);
    if (!ok || value < 0) return -1;
    if (token.contains('.') || value <= 1) return value <= 1 ? qRound(value * 255) : -1;
    return value <= 255 ? qRound(value) : -1;
}

QColor parseColor(const QString& text) {
    if (text.isEmpty() || text.size() > 64 || text.contains('\n') || text.contains('\r')) return {};
    static const QRegularExpression hex(QStringLiteral(R"(^#(?:[0-9A-Fa-f]{3}|[0-9A-Fa-f]{4}|[0-9A-Fa-f]{6}|[0-9A-Fa-f]{8})$)"));
    if (hex.match(text).hasMatch()) {
        if (text.size() == 5) {
            QString expanded = QStringLiteral("#");
            for (const QChar hexDigit : QStringView(text).mid(1)) expanded.append(hexDigit).append(hexDigit);
            return QColor(expanded);
        }
        return QColor(text);
    }
    static const QRegularExpression rgb(QStringLiteral(R"(^rgba?\(\s*(\d{1,3})\s*,\s*(\d{1,3})\s*,\s*(\d{1,3})(?:\s*,\s*([0-9]*\.?[0-9]+%?))?\s*\)$)"),
                                        QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression hsl(QStringLiteral(R"(^hsla?\(\s*(\d{1,3})\s*,\s*(\d{1,3})%\s*,\s*(\d{1,3})%(?:\s*,\s*([0-9]*\.?[0-9]+%?))?\s*\)$)"),
                                        QRegularExpression::CaseInsensitiveOption);
    const auto channels = rgb.match(text);
    if (channels.hasMatch()) {
        const int r = channels.captured(1).toInt(), g = channels.captured(2).toInt(), b = channels.captured(3).toInt();
        const int alpha = parseAlpha(channels.captured(4));
        if (r <= 255 && g <= 255 && b <= 255 && alpha >= 0) return QColor(r, g, b, alpha);
    }
    const auto hue = hsl.match(text);
    if (hue.hasMatch()) {
        const int h = hue.captured(1).toInt(), s = hue.captured(2).toInt(), l = hue.captured(3).toInt();
        const int alpha = parseAlpha(hue.captured(4));
        if (h <= 360 && s <= 100 && l <= 100 && alpha >= 0)
            return QColor::fromHsl(h % 360, qRound(s * 2.55), qRound(l * 2.55), alpha);
    }
    return {};
}

bool isFormula(const QString& text) {
    if (text.size() < 3 || text.size() > 4096) return false;
    if (text.size() > 4 && ((text.startsWith("$$") && text.endsWith("$$")) ||
        (text.startsWith("\\[") && text.endsWith("\\]")) ||
        (text.startsWith("\\(") && text.endsWith("\\)")))) return true;
    if (text.size() >= 4 && text.startsWith('$') && text.endsWith('$') && !text.contains('\n')) {
        static const QRegularExpression mathOperators(QStringLiteral(R"([\\^_=+/{-])"));
        if (mathOperators.match(text.mid(1, text.size() - 2)).hasMatch()) return true;
    }
    static const QRegularExpression commands(QStringLiteral(
        R"(\\begin\{(?:equation|align|aligned|gather|gathered|matrix|pmatrix|bmatrix|vmatrix|cases)\*?\}|\\(?:frac|dfrac|tfrac|sqrt|sum|prod|int|oint|lim|infty|partial|nabla|alpha|beta|gamma|delta|epsilon|theta|lambda|mu|pi|sigma|tau|phi|omega|Delta|Gamma|Lambda|Omega|Phi|Pi|Sigma|Theta|leq|geq|neq|approx|equiv|sim|pm|mp|times|cdot|div|rightarrow|Rightarrow|leftarrow|Leftarrow)\b)"));
    return commands.match(text).hasMatch();
}

}  // namespace

bool canAcceptPinMime(const QMimeData& mime, int mask) {
    return ((mask & Image) && mime.hasImage()) ||
           ((mask & File) && !localFiles(mime).isEmpty()) ||
           ((mask & (Text | Color | Formula)) && mime.hasText() && !mime.text().trimmed().isEmpty());
}

QImage resolvePinMime(const QMimeData* mime, int mask, const QImage& fallbackImage, PinShortcutSource* source) {
    if (source) *source = {};
    if (!mime) return (mask & Image) ? fallbackImage : QImage{};
    if (mime->hasImage() && (mask & Image)) {
        const QVariant raw = mime->imageData();
        const QImage image = qvariant_cast<QImage>(raw);
        if (!image.isNull()) return image;
        const QPixmap pixmap = qvariant_cast<QPixmap>(raw);
        if (!pixmap.isNull()) return pixmap.toImage();
    }
    const QStringList files = localFiles(*mime);
    if (!files.isEmpty() && (mask & File)) {
        if (files.size() == 1 && QFileInfo(files.front()).isFile()) {
            const QImage loaded(files.front());
            if (!loaded.isNull()) {
                if (source) source->animationPath = files.front();
                return loaded;
            }
        }
        return renderPinFiles(files);
    }
    const QString text = mime->text();
    const QString trimmed = text.trimmed();
    if (!trimmed.isEmpty()) {
        if (mask & Color) {
            if (const QColor color = parseColor(trimmed); color.isValid()) return renderPinColor(color);
        }
        if ((mask & Formula) && isFormula(trimmed)) return renderPinFormula(text);
        if (mask & Text) {
            if (!source) return renderPinText(text);
            source->text = text;
            if (mime->hasHtml()) source->html = mime->html();
            return renderPinText(text, &source->textLayout);
        }
        return {};
    }
    return !mime->hasImage() && files.isEmpty() && (mask & Image) ? fallbackImage : QImage{};
}

}  // namespace swooframe::ui
