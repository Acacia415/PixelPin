#include "toolbox_internal.hpp"

#include <utility>

namespace swooframe::core::toolbox {
namespace {

QString normalized(QStringView source, int depth = 0) {
    if (depth > 48 || source.size() > 8192) return {};
    const QString sup = QStringLiteral("⁰¹²³⁴⁵⁶⁷⁸⁹⁺⁻⁼ⁿⁱ"), supPlain = QStringLiteral("0123456789+-=ni");
    const QString sub = QStringLiteral("₀₁₂₃₄₅₆₇₈₉₊₋₌ᵢⱼₖₙₘ"), subPlain = QStringLiteral("0123456789+-=ijknm");
    constexpr std::pair<char16_t, const char*> symbols[] = {
        {u'α', "alpha"}, {u'β', "beta"}, {u'γ', "gamma"}, {u'δ', "delta"}, {u'ε', "epsilon"},
        {u'θ', "theta"}, {u'λ', "lambda"}, {u'μ', "mu"}, {u'π', "pi"}, {u'ρ', "rho"}, {u'σ', "sigma"},
        {u'φ', "phi"}, {u'ω', "omega"}, {u'Δ', "Delta"}, {u'Σ', "Sigma"}, {u'Ω', "Omega"},
        {u'×', "times"}, {u'÷', "div"}, {u'·', "cdot"}, {u'±', "pm"}, {u'∓', "mp"}, {u'≤', "le"},
        {u'≥', "ge"}, {u'≠', "neq"}, {u'∞', "infty"}, {u'∑', "sum"}, {u'∏', "prod"}, {u'∫', "int"},
        {u'∂', "partial"}, {u'∇', "nabla"}, {u'≈', "approx"}, {u'→', "to"}, {u'∈', "in"},
    };
    QString latex;
    for (qsizetype i = 0; i < source.size();) {
        const QChar ch = source[i];
        const bool upper = sup.contains(ch), lower = sub.contains(ch);
        if (upper || lower) {
            const auto& alphabet = upper ? sup : sub;
            const auto& plain = upper ? supPlain : subPlain;
            latex += upper ? QStringLiteral("^{") : QStringLiteral("_{");
            do { latex += plain.at(alphabet.indexOf(source[i++])); }
            while (i < source.size() && alphabet.contains(source[i]));
            latex += u'}';
            continue;
        }
        ++i;
        if (ch == u'√') {
            auto end = i;
            if (i < source.size() && source[i] == u'(') {
                int depth = 1;
                end = ++i;
                while (end < source.size() && depth) {
                    if (source[end] == u'(') ++depth;
                    if (source[end] == u')') --depth;
                    if (depth) ++end;
                }
            } else {
                while (end < source.size() && (source[end].isLetterOrNumber() || source[end] == u'.')) ++end;
            }
            const auto body = end > i ? normalized(source.sliced(i, end - i), depth + 1) : QStringLiteral("{}");
            latex += QStringLiteral("\\sqrt{") + body + u'}';
            i = end + (end < source.size() && source[end] == u')');
            continue;
        }
        const auto mapped = std::ranges::find(symbols, ch.unicode(), &std::pair<char16_t, const char*>::first);
        if (mapped != std::end(symbols)) latex += u'\\' + QString::fromLatin1(mapped->second) + u' ';
        else latex += ch == u'−' ? u'-' : ch;
    }
    return latex.simplified();
}

int middleX(const PixelRect& box) { return box.x + box.width / 2; }
int middleY(const PixelRect& box) { return box.y + box.height / 2; }

QString withScripts(std::vector<TextToken> tokens) {
    if (tokens.empty()) return {};
    std::ranges::sort(tokens, {}, [](const auto& token) { return token.box.x; });
    QString out;
    for (std::size_t i = 0; i < tokens.size();) {
        const auto& base = tokens[i++];
        out += normalized(base.text);
        QString lower, upper;
        while (i < tokens.size()) {
            const auto& token = tokens[i];
            const auto offset = middleY(token.box) - middleY(base.box);
            if (token.box.height >= base.box.height * 0.83 || std::abs(offset) < base.box.height * 0.22 ||
                token.box.x - base.box.right() > base.box.height) break;
            (offset < 0 ? upper : lower) += normalized(token.text) + u' ';
            ++i;
        }
        if (!lower.isEmpty()) out += QStringLiteral("_{") + lower.trimmed() + u'}';
        if (!upper.isEmpty()) out += QStringLiteral("^{") + upper.trimmed() + u'}';
        if (i < tokens.size()) out += u' ';
    }
    return out.trimmed();
}

struct Bar { int left = 0, right = 0, y = 0; };

Bar fractionBar(const ImageBuffer& image, const std::vector<TextToken>& tokens, std::stop_token stop) {
    if (tokens.size() < 2) return {};
    int left = image.width(), right = 0, top = image.height(), bottom = 0;
    for (const auto& word : tokens) {
        left = std::min(left, word.box.x);
        right = std::max(right, word.box.right());
        top = std::min(top, word.box.y);
        bottom = std::max(bottom, word.box.bottom());
    }
    left = std::clamp(left - 8, 0, image.width());
    right = std::clamp(right + 8, left, image.width());
    top = std::clamp(top, 0, image.height());
    bottom = std::clamp(bottom, top, image.height());
    const auto* corner = image.rowPtr(0);
    const bool light = corner[3] < 100 || (int(corner[0]) + corner[1] + corner[2]) >= 384;
    Bar best;
    for (int y = top; y < bottom; ++y) {
        if (stop.stop_requested()) return {};
        const auto* row = image.rowPtr(y);
        int start = -1;
        for (int x = left; x <= right; ++x) {
            const auto* pixel = row + std::size_t(x) * 4;
            const bool ink = x < right && pixel[3] > 100 && (light ? int(pixel[0]) + pixel[1] + pixel[2] < 325 :
                                                                      int(pixel[0]) + pixel[1] + pixel[2] > 456);
            if (ink) {
                if (start < 0) start = x;
                continue;
            }
            if (start < 0) continue;
            const auto from = std::exchange(start, -1);
            if (x - from < 12 || x - from <= best.right - best.left) continue;
            bool termsAbove = false, termsBelow = false;
            for (const auto& token : tokens) {
                if (middleX(token.box) < from - 3 || middleX(token.box) > x + 3) continue;
                termsAbove |= token.box.bottom() <= y + 2;
                termsBelow |= token.box.y >= y - 2;
            }
            if (termsAbove && termsBelow) best = {from, x, y};
        }
    }
    return best;
}

}  // namespace

QString inferLatex(const ImageBuffer& image, const OcrResult& ocr, std::stop_token stop) {
    auto tokens = readTokens(ocr);
    if (tokens.empty() || stop.stop_requested()) return {};
    const auto bar = fractionBar(image, tokens, stop);
    if (stop.stop_requested()) return {};
    if (bar.right <= bar.left) return withScripts(std::move(tokens));
    std::vector<TextToken> numerator, denominator, left, right;
    for (auto& token : tokens) {
        const auto center = middleX(token.box);
        if (center < bar.left - 3) left.push_back(std::move(token));
        else if (center > bar.right + 3) right.push_back(std::move(token));
        else if (token.box.bottom() <= bar.y + 2) numerator.push_back(std::move(token));
        else if (token.box.y >= bar.y - 2) denominator.push_back(std::move(token));
    }
    const auto fraction = QStringLiteral("\\frac{") + withScripts(std::move(numerator)) + QStringLiteral("}{") +
                          withScripts(std::move(denominator)) + u'}';
    return (withScripts(std::move(left)) + u' ' + fraction + u' ' + withScripts(std::move(right))).trimmed();
}

}  // namespace swooframe::core::toolbox
