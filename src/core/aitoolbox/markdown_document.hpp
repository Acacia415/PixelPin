#pragma once

#include <algorithm>

#include <QTextDocument>
#include <QTextList>
#include <QTextTable>
#include <QVariant>

namespace swooframe::core::toolbox {

class MarkdownDocument final : public QTextDocument {
public:
    explicit MarkdownDocument(const QString& markdown) {
        setMarkdown(markdown, MarkdownFeatures{MarkdownDialectGitHub, MarkdownNoHTML});
    }

protected:
    QVariant loadResource(int, const QUrl&) override { return {}; }
};

inline bool orderedList(const QTextList& list) {
    const auto style = list.format().style();
    return style <= QTextListFormat::ListDecimal && style >= QTextListFormat::ListUpperRoman;
}

inline QString headingId(int level) { return QStringLiteral("Heading%1").arg(std::clamp(level, 1, 6)); }

}  // namespace swooframe::core::toolbox
