#include "ui/pin/pin_mime_cards.hpp"

#include <algorithm>
#include <utility>

#include <QDir>
#include <QFileInfo>
#include <QFontMetricsF>
#include <QPainter>
#include <QPainterPath>
#include <QRegularExpression>
#include <QTextLayout>

namespace swooframe::ui {
namespace {

QFont pinCardFont(int pixels, bool bold = false) {
    QFont font(QStringLiteral("Microsoft YaHei UI"));
    font.setPixelSize(pixels);
    font.setWeight(bold ? QFont::DemiBold : QFont::Normal);
    return font;
}

struct WrappedLines {
    QStringList lines;
    qreal width = 0;
    qreal height = 0;
};

WrappedLines wrapCardLines(const QString& text, const QFont& font, qreal maxWidth) {
    WrappedLines result;
    const QFontMetricsF metrics(font);
    QTextOption options;
    options.setWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
    static const QRegularExpression lineEnd(QStringLiteral(R"(\r\n|[\n\r\v\f\x{0085}\x{2028}\x{2029}])"));
    QStringList paragraphs = text.split(lineEnd);
    if (paragraphs.size() > 1 && paragraphs.back().isEmpty()) paragraphs.removeLast();
    for (const QString& paragraph : paragraphs) {
        if (paragraph.isEmpty()) {
            result.lines.append(QString{});
            result.height += metrics.height();
            continue;
        }
        QTextLayout layout(paragraph, font);
        layout.setTextOption(options);
        layout.beginLayout();
        for (QTextLine line = layout.createLine(); line.isValid(); line = layout.createLine()) {
            line.setLineWidth(maxWidth);
            result.lines.append(paragraph.mid(line.textStart(), line.textLength()));
            result.width = std::max(result.width, line.naturalTextWidth());
            result.height += line.height();
        }
        layout.endLayout();
    }
    result.height = std::max(result.height, metrics.height());
    return result;
}

void drawCardBorder(QPainter& painter, const QSize& size, const QColor& color, qreal width = 1.0) {
    painter.setPen(QPen(color, width));
    painter.setBrush(Qt::NoBrush);
    const qreal inset = width / 2.0;
    painter.drawRect(QRectF(inset, inset, size.width() - width, size.height() - width));
}

void drawLines(QPainter& painter, const QStringList& lines, const QFont& font, const QPointF& origin,
               qsizetype maxLines, const QColor& color) {
    const QFontMetricsF metrics(font);
    painter.setFont(font);
    painter.setPen(color);
    qreal y = origin.y() + metrics.ascent();
    for (qsizetype i = 0; i < std::min(maxLines, lines.size()); ++i) {
        painter.drawText(QPointF(origin.x(), y), lines[i]);
        y += metrics.height();
    }
}

}  // namespace

QString formatPinFormulaText(const QString& raw) {
    QString display = raw.trimmed();
    const std::pair<QLatin1StringView, QLatin1StringView> fences[]{
        {QLatin1StringView("$$"), QLatin1StringView("$$")},
        {QLatin1StringView("\\["), QLatin1StringView("\\]")},
        {QLatin1StringView("\\("), QLatin1StringView("\\)")},
        {QLatin1StringView("$"), QLatin1StringView("$")},
    };
    for (const auto& [left, right] : fences) {
        if (display.startsWith(left) && display.endsWith(right) && display.size() > left.size() + right.size()) {
            display = display.mid(left.size(), display.size() - left.size() - right.size()).trimmed();
            break;
        }
    }
    static const QRegularExpression fraction(QStringLiteral(R"(\\(?:d|t)?frac\{([^{}]+)\}\{([^{}]+)\})"));
    static const QRegularExpression root(QStringLiteral(R"(\\sqrt\{([^{}]+)\})"));
    display.replace(fraction, QStringLiteral(R"((\1) / (\2))"));
    display.replace(root, QStringLiteral(R"(√(\1))"));
    static constexpr std::pair<const char*, const char*> symbols[]{
        {"\\alpha","α"}, {"\\beta","β"}, {"\\gamma","γ"}, {"\\delta","δ"}, {"\\epsilon","ε"},
        {"\\theta","θ"}, {"\\lambda","λ"}, {"\\mu","μ"}, {"\\pi","π"}, {"\\sigma","σ"},
        {"\\tau","τ"}, {"\\phi","φ"}, {"\\omega","ω"}, {"\\Delta","Δ"}, {"\\Gamma","Γ"},
        {"\\Lambda","Λ"}, {"\\Omega","Ω"}, {"\\Phi","Φ"}, {"\\Pi","Π"}, {"\\Sigma","Σ"},
        {"\\Theta","Θ"}, {"\\infty","∞"}, {"\\partial","∂"}, {"\\nabla","∇"}, {"\\sum","∑"},
        {"\\prod","∏"}, {"\\int","∫"}, {"\\oint","∮"}, {"\\leq","≤"}, {"\\geq","≥"},
        {"\\neq","≠"}, {"\\approx","≈"}, {"\\equiv","≡"}, {"\\sim","∼"}, {"\\pm","±"},
        {"\\mp","∓"}, {"\\times","×"}, {"\\cdot","·"}, {"\\div","÷"}, {"\\rightarrow","→"},
        {"\\Rightarrow","⇒"}, {"\\leftarrow","←"}, {"\\Leftarrow","⇐"},
    };
    for (const auto& [command, symbol] : symbols)
        display.replace(QLatin1StringView(command), QString::fromUtf8(symbol));
    const auto script = [&display](const QRegularExpression& pattern, QStringView simple, QStringView mapped) {
        QList<QRegularExpressionMatch> matches;
        auto cursor = pattern.globalMatch(display);
        while (cursor.hasNext()) matches.append(cursor.next());
        for (auto it = matches.crbegin(); it != matches.crend(); ++it) {
            QString text = it->captured(it->capturedStart(1) >= 0 ? 1 : 2);
            for (QChar& digit : text) digit = mapped[simple.indexOf(digit)];
            display.replace(it->capturedStart(), it->capturedLength(), text);
        }
    };
    static const QRegularExpression superscript(QStringLiteral(R"(\^\{([0-9+\-=()ni]+)\}|\^([0-9ni]))"));
    static const QRegularExpression subscript(QStringLiteral(R"(_\{([0-9+\-=()ijknm]+)\}|_([0-9ijknm]))"));
    script(superscript, u"0123456789+-=()ni", u"⁰¹²³⁴⁵⁶⁷⁸⁹⁺⁻⁼⁽⁾ⁿⁱ");
    script(subscript, u"0123456789+-=()ijknm", u"₀₁₂₃₄₅₆₇₈₉₊₋₌₍₎ᵢⱼₖₙₘ");
    display.remove(QStringLiteral("\\left")).remove(QStringLiteral("\\right"));
    return display.trimmed().isEmpty() ? raw.trimmed() : display.trimmed();
}

namespace {

QString displayFileSize(qint64 bytes) {
    if (bytes < 1024) return QStringLiteral("%1 B").arg(bytes);
    if (bytes < 1'048'576) return QStringLiteral("%1 KB").arg(bytes / 1024.0, 0, 'f', 1);
    if (bytes < 1'073'741'824) return QStringLiteral("%1 MB").arg(bytes / 1'048'576.0, 0, 'f', 1);
    return QStringLiteral("%1 GB").arg(bytes / 1'073'741'824.0, 0, 'f', 2);
}

}  // namespace

QImage renderPinColor(const QColor& color) {
    constexpr int width = 236, height = 144, swatchHeight = 88, tile = 10;
    QImage card(width, height, QImage::Format_ARGB32);
    card.fill(Qt::white);
    QPainter painter(&card);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setRenderHint(QPainter::TextAntialiasing);
    for (int y = 0; y < swatchHeight; y += tile) {
        for (int x = 0; x < width; x += tile) {
            if ((x / tile + y / tile) % 2 == 0)
                painter.fillRect(x, y, std::min(tile, width - x), std::min(tile, swatchHeight - y), QColor("#e5e7eb"));
        }
    }
    painter.fillRect(0, 0, width, swatchHeight, color);
    const bool opaque = color.alpha() == 255;
    const QString hex = color.name(opaque ? QColor::HexRgb : QColor::HexArgb).toUpper();
    const QString rgb = (opaque ? QStringLiteral("RGB(%1, %2, %3)") : QStringLiteral("RGBA(%1, %2, %3, %4)"))
        .arg(color.red()).arg(color.green()).arg(color.blue());
    painter.setFont(pinCardFont(15, true));
    painter.setPen(QColor("#1f2329"));
    painter.drawText(QRectF(14, 95, width - 28, 22), Qt::AlignVCenter, hex);
    painter.setFont(pinCardFont(12));
    painter.setPen(QColor("#646a73"));
    painter.drawText(QRectF(14, 117, width - 28, 18), Qt::AlignVCenter, opaque ? rgb : rgb.arg(color.alpha()));
    drawCardBorder(painter, card.size(), QColor("#dcdfe6"));
    return card;
}

QImage renderPinText(const QString& text, contracts::OcrResult* layout) {
    static const QRegularExpression ends(QStringLiteral(R"(^[\r\n]+|[\r\n]+$)"));
    QString clipped = text;
    clipped.replace('\t', QStringLiteral("    ")).remove(ends);
    if (clipped.size() > 3200) clipped = clipped.left(3200) + QStringLiteral("\n…");
    const QFont font = pinCardFont(15);
    auto wrapped = wrapCardLines(clipped, font, 520);
    if (wrapped.lines.size() > 48) {
        wrapped.lines.resize(48);
        wrapped.lines.append(QStringLiteral("…"));
        wrapped.height = QFontMetricsF(font).height() * wrapped.lines.size();
    }
    QImage card(std::clamp(int(wrapped.width + 44), 140, 560), std::max(48, int(wrapped.height + 32)),
                QImage::Format_ARGB32);
    card.fill(Qt::white);
    QPainter painter(&card);
    painter.setRenderHint(QPainter::TextAntialiasing);
    if (layout) {
        const QFontMetricsF metrics(font);
        qreal y = 14;
        for (const auto& line : wrapped.lines) {
            layout->lines.push_back({line.toStdString(), {18, qRound(y), qRound(metrics.horizontalAdvance(line)), qRound(metrics.height())}, {}, 1.0f, {}});
            y += metrics.height();
        }
        layout->fullText = wrapped.lines.join(u'\n').toStdString();
    }
    drawLines(painter, wrapped.lines, font, QPointF(18, 14), 49, QColor("#1f2329"));
    drawCardBorder(painter, card.size(), QColor("#e5e6eb"));
    return card;
}

QImage renderPinFormula(const QString& raw) {
    QFont mathFont(QStringLiteral("Cambria Math"));
    mathFont.setPixelSize(22);
    mathFont.setItalic(true);
    const QFont subFont = pinCardFont(11);
    const auto wrapped = wrapCardLines(formatPinFormulaText(raw), mathFont, 540);
    QString preview = raw.simplified();
    if (preview.size() > 68) preview = preview.left(65) + QStringLiteral("...");
    const QFontMetricsF subMetrics(subFont);
    const int width = std::clamp(int(std::max(wrapped.width, subMetrics.horizontalAdvance(preview)) + 56), 200, 600);
    const int height = std::max(78, int(wrapped.height + subMetrics.height() + 44));
    QImage card(width, height, QImage::Format_ARGB32);
    card.fill(Qt::white);
    QPainter painter(&card);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setRenderHint(QPainter::TextAntialiasing);
    drawLines(painter, wrapped.lines, mathFont, QPointF(22, 16), 12, QColor("#111827"));
    painter.setFont(subFont);
    painter.setPen(QColor("#86909c"));
    painter.drawText(QPointF(22, height - 14), preview);
    drawCardBorder(painter, card.size(), QColor("#dbeafe"), 1.5);
    return card;
}

QImage renderPinFiles(const QStringList& paths) {
    if (paths.isEmpty()) return {};
    const QFileInfo first(paths.front());
    const QString title = first.fileName().isEmpty() ? paths.front() : first.fileName();
    const QDir parent = first.dir();
    QString subtitle = QDir::toNativeSeparators(parent.path());
    if (paths.size() > 1) {
        subtitle = QStringLiteral("共 %1 个项目 · %2").arg(paths.size()).arg(parent.dirName().isEmpty() ? subtitle : parent.dirName());
    } else if (first.isDir()) {
        subtitle = QStringLiteral("文件夹 · %1").arg(subtitle);
    } else if (first.exists()) {
        subtitle = QStringLiteral("%1 · %2").arg(displayFileSize(first.size()),
            first.suffix().isEmpty() ? QStringLiteral("文件") : first.suffix().toUpper());
    }
    const QFont titleFont = pinCardFont(15, true);
    const QFont subFont = pinCardFont(12);
    const QFontMetricsF titleMetrics(titleFont), subMetrics(subFont);
    const int width = std::clamp(int(std::max(titleMetrics.horizontalAdvance(title),
                                              subMetrics.horizontalAdvance(subtitle)) + 84), 240, 480);
    QImage card(width, 76, QImage::Format_ARGB32);
    card.fill(Qt::white);
    QPainter painter(&card);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setRenderHint(QPainter::TextAntialiasing);
    painter.setPen(Qt::NoPen);
    painter.setBrush(QColor("#eff6ff"));
    painter.drawRoundedRect(QRectF(16, 16, 42, 44), 8, 8);
    QPainterPath document;
    document.moveTo(28, 24);
    document.lineTo(41, 24);
    document.lineTo(46, 29);
    document.lineTo(46, 51);
    document.lineTo(28, 51);
    document.closeSubpath();
    painter.setPen(QPen(QColor("#2563eb"), 1.8));
    painter.setBrush(Qt::NoBrush);
    painter.drawPath(document);
    const int available = width - 74;
    painter.setFont(titleFont);
    painter.setPen(QColor("#1f2329"));
    painter.drawText(QRectF(68, 16, available, 24), Qt::AlignVCenter,
                     titleMetrics.elidedText(title, Qt::ElideMiddle, available));
    painter.setFont(subFont);
    painter.setPen(QColor("#646a73"));
    painter.drawText(QRectF(68, 40, available, 20), Qt::AlignVCenter,
                     subMetrics.elidedText(subtitle, Qt::ElideRight, available));
    drawCardBorder(painter, card.size(), QColor("#dcdfe6"));
    return card;
}

}  // namespace swooframe::ui
