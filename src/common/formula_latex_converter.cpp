#include "formula_latex.hpp"
#include "math_expression.hpp"
#include "xml_text.hpp"

#include <QXmlStreamWriter>

namespace swooframe::formula {
namespace {

bool present(const MathNode& node) { return !node.text.isEmpty() || !node.children.empty(); }

MathNode symbol(MathKind kind, QString value) { return {kind, std::move(value), {}}; }

MathNode glyph(const QString& command) {
    struct Mapping { const char* cmd; char16_t ch; MathKind kind; };
    using enum MathKind;
    constexpr Mapping values[] = {
        {"alpha", u'α', Identifier}, {"beta", u'β', Identifier}, {"gamma", u'γ', Identifier},
        {"delta", u'δ', Identifier}, {"epsilon", u'ε', Identifier}, {"varepsilon", u'ϵ', Identifier},
        {"theta", u'θ', Identifier}, {"lambda", u'λ', Identifier}, {"mu", u'μ', Identifier}, {"pi", u'π', Identifier},
        {"rho", u'ρ', Identifier}, {"sigma", u'σ', Identifier}, {"phi", u'φ', Identifier}, {"omega", u'ω', Identifier},
        {"Gamma", u'Γ', Identifier}, {"Delta", u'Δ', Identifier}, {"Theta", u'Θ', Identifier}, {"Lambda", u'Λ', Identifier},
        {"Pi", u'Π', Identifier}, {"Sigma", u'Σ', Identifier}, {"Phi", u'Φ', Identifier}, {"Omega", u'Ω', Identifier},
        {"times", u'×', Operator}, {"cdot", u'·', Operator}, {"div", u'÷', Operator}, {"pm", u'±', Operator},
        {"mp", u'∓', Operator}, {"le", u'≤', Operator}, {"leq", u'≤', Operator}, {"ge", u'≥', Operator},
        {"geq", u'≥', Operator}, {"ne", u'≠', Operator}, {"neq", u'≠', Operator}, {"approx", u'≈', Operator},
        {"equiv", u'≡', Operator}, {"infty", u'∞', Operator}, {"sum", u'∑', Operator}, {"prod", u'∏', Operator},
        {"int", u'∫', Operator}, {"partial", u'∂', Operator}, {"nabla", u'∇', Operator}, {"to", u'→', Operator},
        {"rightarrow", u'→', Operator}, {"leftarrow", u'←', Operator}, {"in", u'∈', Operator}, {"notin", u'∉', Operator},
        {"cup", u'∪', Operator}, {"cap", u'∩', Operator}, {"ldots", u'…', Operator}, {"cdots", u'⋯', Operator},
        {"langle", u'⟨', Operator}, {"rangle", u'⟩', Operator},
    };
    for (const auto& value : values)
        if (command == QLatin1StringView(value.cmd)) return symbol(value.kind, QString(QChar(value.ch)));
    if (command == "quad" || command == "qquad" || command == "," || command == ";" || command == "\\")
        return symbol(Text, QStringLiteral(" "));
    if (command.size() == 1 && !command.front().isLetter()) return symbol(Operator, command);
    return symbol(Identifier, command);
}

class Parser {
public:
    explicit Parser(QStringView input) : input_(input) {}

    MathNode sequence(int depth = 0, QChar closing = {}) {
        MathNode result;
        if (depth > 64) {
            position_ = input_.size();
            return result;
        }
        skipSpace();
        while (position_ < input_.size()) {
            if (input_[position_] == closing && !closing.isNull()) {
                ++position_;
                break;
            }
            auto base = atom(depth);
            MathNode sub, sup;
            skipSpace();
            while (position_ < input_.size() && (input_[position_] == u'_' || input_[position_] == u'^')) {
                const auto script = input_[position_++];
                (script == u'_' ? sub : sup) = operand(depth);
                skipSpace();
            }
            if (present(sub) || present(sup)) {
                MathNode scripted{MathKind::Script, {}, {}};
                scripted.children.push_back(std::move(base));
                scripted.children.push_back(std::move(sub));
                scripted.children.push_back(std::move(sup));
                base = std::move(scripted);
            }
            if (present(base)) result.children.push_back(std::move(base));
            skipSpace();
        }
        return result;
    }

private:
    void skipSpace() { while (position_ < input_.size() && input_[position_].isSpace()) ++position_; }

    MathNode operand(int depth) {
        skipSpace();
        if (position_ == input_.size() || depth >= 64) return {};
        return atom(depth + 1);
    }

    QString rawGroup() {
        skipSpace();
        if (position_ == input_.size() || input_[position_] != u'{') return {};
        const auto start = ++position_;
        int nesting = 1;
        while (position_ < input_.size()) {
            const auto ch = input_[position_++];
            if (ch == u'{') ++nesting;
            if (ch == u'}' && --nesting == 0) return input_.sliced(start, position_ - start - 1).toString();
        }
        return input_.sliced(start).toString();
    }

    MathNode directive(int depth) {
        const auto from = position_;
        while (position_ < input_.size() && input_[position_].isLetter()) ++position_;
        if (from == position_ && position_ < input_.size()) ++position_;
        const auto name = input_.sliced(from, position_ - from).toString();
        if (name == "frac" || name == "dfrac" || name == "tfrac") {
            MathNode fraction{MathKind::Fraction, {}, {}};
            fraction.children.push_back(operand(depth));
            fraction.children.push_back(operand(depth));
            return fraction;
        }
        if (name == "sqrt") {
            skipSpace();
            MathNode index;
            if (position_ < input_.size() && input_[position_] == u'[') {
                ++position_;
                index = sequence(depth + 1, u']');
            }
            MathNode root{present(index) ? MathKind::IndexedRoot : MathKind::Root, {}, {}};
            root.children.push_back(operand(depth));
            if (present(index)) root.children.push_back(std::move(index));
            return root;
        }
        if (name == "left" || name == "right" || name == "big" || name == "Big") {
            skipSpace();
            if (position_ < input_.size() && input_[position_] == u'.') { ++position_; return {}; }
            return operand(depth);
        }
        if (name == "text" || name == "mathrm" || name == "operatorname") return symbol(MathKind::Text, rawGroup());
        if (name == "begin" || name == "end") { rawGroup(); return {}; }
        return glyph(name);
    }

    MathNode atom(int depth) {
        const QChar ch = input_[position_++];
        if (ch == u'{') return sequence(depth + 1, u'}');
        if (ch == u'\\') return directive(depth);
        if (ch == u'&') return symbol(MathKind::Text, QStringLiteral(" "));
        if (ch.isDigit()) {
            const auto first = position_ - 1;
            while (position_ < input_.size() && (input_[position_].isDigit() || input_[position_] == u'.')) ++position_;
            return symbol(MathKind::Number, input_.sliced(first, position_ - first).toString());
        }
        if (ch.isHighSurrogate() && position_ < input_.size() && input_[position_].isLowSurrogate())
            return symbol(MathKind::Identifier, QString(ch) + input_[position_++]);
        return symbol(ch.isLetter() ? MathKind::Identifier : MathKind::Operator, QString(ch));
    }

    QStringView input_;
    qsizetype position_ = 0;
};

void writeMath(QXmlStreamWriter& xml, const MathNode& node) {
    using enum MathKind;
    switch (node.kind) {
    case Identifier: xml.writeTextElement("mi", xmlSafe(node.text)); return;
    case Number: xml.writeTextElement("mn", xmlSafe(node.text)); return;
    case Operator: xml.writeTextElement("mo", xmlSafe(node.text)); return;
    case Text: xml.writeTextElement("mtext", xmlSafe(node.text)); return;
    case Row: xml.writeStartElement("mrow"); break;
    case Fraction: xml.writeStartElement("mfrac"); break;
    case Root: xml.writeStartElement("msqrt"); break;
    case IndexedRoot: xml.writeStartElement("mroot"); break;
    case Script: {
        const bool sub = present(node.children[1]), sup = present(node.children[2]);
        xml.writeStartElement(sub && sup ? "msubsup" : sub ? "msub" : "msup");
        writeMath(xml, node.children[0]);
        if (sub) writeMath(xml, node.children[1]);
        if (sup) writeMath(xml, node.children[2]);
        xml.writeEndElement();
        return;
    }
    }
    for (const auto& child : node.children) writeMath(xml, child);
    xml.writeEndElement();
}

QString unwrap(QString latex) {
    latex = latex.trimmed();
    for (const auto& [start, end] : {std::pair{"$$", "$$"}, std::pair{"\\(", "\\)"}, std::pair{"\\[", "\\]"}, std::pair{"$", "$"}}) {
        const QLatin1StringView a(start), b(end);
        if (latex.size() >= a.size() + b.size() && latex.startsWith(a) && latex.endsWith(b))
            return latex.sliced(a.size(), latex.size() - a.size() - b.size()).trimmed();
    }
    return latex;
}

}  // namespace

contracts::FormulaRecognitionResult formatLatex(QString latex) {
    latex = unwrap(std::move(latex));
    if (latex.isEmpty() || latex.size() > 8192) return {false, "Formula text is empty or exceeds the size limit", {}, {}, {}};
    auto root = Parser(latex).sequence();
    if (!present(root)) return {false, "No formula symbols found", {}, {}, {}};

    QString mathml;
    QXmlStreamWriter xml(&mathml);
    xml.writeStartElement("math");
    xml.writeDefaultNamespace("http://www.w3.org/1998/Math/MathML");
    xml.writeAttribute("display", "block");
    writeMath(xml, root);
    xml.writeEndElement();
    return {true, {}, latex.toStdString(), mathml.toStdString(), formulaSvg(root).toStdString()};
}

}  // namespace swooframe::formula
