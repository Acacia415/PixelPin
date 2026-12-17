#include "toolbox_internal.hpp"
#include "markdown_document.hpp"
#include "zip_package.hpp"

#include <QCoreApplication>
#include <QGuiApplication>
#include <QPdfWriter>
#include <QXmlStreamWriter>

namespace swooframe::core::toolbox {
namespace {

constexpr auto wordNs = "http://schemas.openxmlformats.org/wordprocessingml/2006/main";

void attribute(QXmlStreamWriter& xml, QLatin1StringView name, const QString& value) {
    xml.writeEmptyElement(name);
    xml.writeAttribute("w:val", value);
}

void wordRun(QXmlStreamWriter& xml, const QTextFragment& fragment) {
    const auto format = fragment.charFormat();
    if (format.isImageFormat()) return;
    xml.writeStartElement("w:r");
    xml.writeStartElement("w:rPr");
    if (format.fontWeight() >= QFont::Bold) xml.writeEmptyElement("w:b");
    if (format.fontItalic()) xml.writeEmptyElement("w:i");
    if (format.fontStrikeOut()) xml.writeEmptyElement("w:strike");
    if (format.fontUnderline()) attribute(xml, QLatin1StringView("w:u"), QStringLiteral("single"));
    xml.writeEndElement();

    auto text = xmlSafe(fragment.text());
    text.replace(u'\r', u'\n').replace(QChar::LineSeparator, u'\n');
    for (const auto line : QStringView(text).split(u'\n')) {
        if (line.data() != text.constData()) xml.writeEmptyElement("w:br");
        for (const auto item : line.split(u'\t')) {
            if (item.data() != line.data()) xml.writeEmptyElement("w:tab");
            if (item.isEmpty()) continue;
            xml.writeStartElement("w:t");
            xml.writeAttribute("xml:space", "preserve");
            xml.writeCharacters(item);
            xml.writeEndElement();
        }
    }
    xml.writeEndElement();
}

struct ListIds {
    std::vector<const QTextList*> lists;

    int id(const QTextList* list) {
        const auto it = std::find(lists.begin(), lists.end(), list);
        if (it != lists.end()) return static_cast<int>(it - lists.begin()) + 1;
        lists.push_back(list);
        return static_cast<int>(lists.size());
    }
};

void wordBlock(QXmlStreamWriter& xml, const QTextBlock& block, ListIds& lists) {
    xml.writeStartElement("w:p");
    const auto level = block.blockFormat().headingLevel();
    const auto* list = block.textList();
    if (level || list) {
        xml.writeStartElement("w:pPr");
        if (level) attribute(xml, QLatin1StringView("w:pStyle"), headingId(level));
        if (list) {
            xml.writeStartElement("w:numPr");
            attribute(xml, QLatin1StringView("w:ilvl"), QString::number(std::clamp(list->format().indent() - 1, 0, 8)));
            attribute(xml, QLatin1StringView("w:numId"), QString::number(lists.id(list)));
            xml.writeEndElement();
        }
        xml.writeEndElement();
    }
    for (auto it = block.begin(); !it.atEnd(); ++it)
        if (it.fragment().isValid()) wordRun(xml, it.fragment());
    xml.writeEndElement();
}

void wordTable(QXmlStreamWriter& xml, const QTextTable& table, ListIds& lists) {
    xml.writeStartElement("w:tbl");
    xml.writeStartElement("w:tblPr");
    xml.writeEmptyElement("w:tblW");
    xml.writeAttribute("w:w", "0");
    xml.writeAttribute("w:type", "auto");
    xml.writeStartElement("w:tblBorders");
    for (const auto border : {"w:top", "w:left", "w:bottom", "w:right", "w:insideH", "w:insideV"})
        attribute(xml, QLatin1StringView(border), QStringLiteral("single"));
    xml.writeEndElement();
    xml.writeEndElement();
    xml.writeStartElement("w:tblGrid");
    for (int c = 0; c < table.columns(); ++c) {
        xml.writeEmptyElement("w:gridCol");
        xml.writeAttribute("w:w", QString::number(9000 / table.columns()));
    }
    xml.writeEndElement();
    for (int r = 0; r < table.rows(); ++r) {
        xml.writeStartElement("w:tr");
        if (r < table.format().headerRowCount()) {
            xml.writeStartElement("w:trPr");
            xml.writeEmptyElement("w:tblHeader");
            xml.writeEndElement();
        }
        for (int c = 0; c < table.columns();) {
            const auto cell = table.cellAt(r, c);
            xml.writeStartElement("w:tc");
            if (cell.columnSpan() > 1 || cell.rowSpan() > 1) {
                xml.writeStartElement("w:tcPr");
                if (cell.columnSpan() > 1)
                    attribute(xml, QLatin1StringView("w:gridSpan"), QString::number(cell.columnSpan()));
                if (cell.rowSpan() > 1)
                    attribute(xml, QLatin1StringView("w:vMerge"), r == cell.row() ? QStringLiteral("restart") : QStringLiteral("continue"));
                xml.writeEndElement();
            }
            bool hasBlock = false;
            if (r == cell.row()) {
                for (auto it = cell.begin(); !it.atEnd(); ++it) {
                    if (it.currentBlock().isValid()) {
                        wordBlock(xml, it.currentBlock(), lists);
                        hasBlock = true;
                    }
                }
            }
            if (!hasBlock) xml.writeEmptyElement("w:p");
            xml.writeEndElement();
            c += cell.columnSpan();
        }
        xml.writeEndElement();
    }
    xml.writeEndElement();
}

QByteArray documentXml(const QTextDocument& doc, ListIds& ids) {
    QByteArray out;
    QXmlStreamWriter xml(&out);
    xml.writeStartDocument();
    xml.writeStartElement("w:document");
    xml.writeNamespace(wordNs, "w");
    xml.writeStartElement("w:body");
    for (auto it = doc.rootFrame()->begin(); !it.atEnd(); ++it) {
        if (const auto* table = qobject_cast<QTextTable*>(it.currentFrame())) wordTable(xml, *table, ids);
        else if (it.currentBlock().isValid()) wordBlock(xml, it.currentBlock(), ids);
    }
    xml.writeStartElement("w:sectPr");
    xml.writeEmptyElement("w:pgSz");
    xml.writeAttribute("w:w", "11906");
    xml.writeAttribute("w:h", "16838");
    xml.writeEndDocument();
    return xml.hasError() ? QByteArray{} : out;
}

QByteArray stylesXml() {
    QByteArray out;
    QXmlStreamWriter xml(&out);
    xml.writeStartDocument();
    xml.writeStartElement("w:styles");
    xml.writeNamespace(wordNs, "w");
    xml.writeStartElement("w:style");
    xml.writeAttribute("w:type", "paragraph");
    xml.writeAttribute("w:default", "1");
    xml.writeAttribute("w:styleId", "Normal");
    attribute(xml, QLatin1StringView("w:name"), QStringLiteral("Normal"));
    xml.writeEndElement();
    for (int level = 1; level <= 6; ++level) {
        xml.writeStartElement("w:style");
        xml.writeAttribute("w:type", "paragraph");
        xml.writeAttribute("w:styleId", headingId(level));
        attribute(xml, QLatin1StringView("w:name"), QStringLiteral("heading %1").arg(level));
        attribute(xml, QLatin1StringView("w:basedOn"), QStringLiteral("Normal"));
        xml.writeStartElement("w:pPr");
        attribute(xml, QLatin1StringView("w:outlineLvl"), QString::number(level - 1));
        xml.writeEndElement();
        xml.writeStartElement("w:rPr");
        xml.writeEmptyElement("w:b");
        attribute(xml, QLatin1StringView("w:sz"), QString::number(std::max(22, 38 - level * 4)));
        xml.writeEndElement();
        xml.writeEndElement();
    }
    xml.writeEndDocument();
    return out;
}

QByteArray numberingXml(const ListIds& ids) {
    QByteArray out;
    QXmlStreamWriter xml(&out);
    xml.writeStartDocument();
    xml.writeStartElement("w:numbering");
    xml.writeNamespace(wordNs, "w");
    for (int ordered = 0; ordered <= 1; ++ordered) {
        xml.writeStartElement("w:abstractNum");
        xml.writeAttribute("w:abstractNumId", QString::number(ordered));
        attribute(xml, QLatin1StringView("w:multiLevelType"), QStringLiteral("multilevel"));
        for (int level = 0; level < 9; ++level) {
            xml.writeStartElement("w:lvl");
            xml.writeAttribute("w:ilvl", QString::number(level));
            attribute(xml, QLatin1StringView("w:start"), QStringLiteral("1"));
            attribute(xml, QLatin1StringView("w:numFmt"), ordered ? QStringLiteral("decimal") : QStringLiteral("bullet"));
            attribute(xml, QLatin1StringView("w:lvlText"), ordered ? u'%' + QString::number(level + 1) + u'.' : QStringLiteral("•"));
            attribute(xml, QLatin1StringView("w:lvlJc"), QStringLiteral("left"));
            xml.writeStartElement("w:pPr");
            xml.writeEmptyElement("w:ind");
            xml.writeAttribute("w:left", QString::number((level + 1) * 480));
            xml.writeAttribute("w:hanging", "240");
            xml.writeEndElement();
            xml.writeEndElement();
        }
        xml.writeEndElement();
    }
    for (std::size_t i = 0; i < ids.lists.size(); ++i) {
        xml.writeStartElement("w:num");
        xml.writeAttribute("w:numId", QString::number(i + 1));
        const auto& list = *ids.lists[i];
        attribute(xml, QLatin1StringView("w:abstractNumId"), QString::number(orderedList(list)));
        if (list.format().start() != 1) {
            xml.writeStartElement("w:lvlOverride");
            xml.writeAttribute("w:ilvl", QString::number(std::clamp(list.format().indent() - 1, 0, 8)));
            attribute(xml, QLatin1StringView("w:startOverride"), QString::number(list.format().start()));
            xml.writeEndElement();
        }
        xml.writeEndElement();
    }
    xml.writeEndDocument();
    return out;
}

bool docx(const QString& markdown, const QString& path) {
    const MarkdownDocument doc(markdown);
    ListIds lists;
    const auto body = documentXml(doc, lists);
    if (body.isEmpty()) return false;
    ZipPackage package(path);
    package.add("[Content_Types].xml", R"(<Types xmlns="http://schemas.openxmlformats.org/package/2006/content-types">
<Default Extension="rels" ContentType="application/vnd.openxmlformats-package.relationships+xml"/>
<Default Extension="xml" ContentType="application/xml"/>
<Override PartName="/word/document.xml" ContentType="application/vnd.openxmlformats-officedocument.wordprocessingml.document.main+xml"/>
<Override PartName="/word/styles.xml" ContentType="application/vnd.openxmlformats-officedocument.wordprocessingml.styles+xml"/>
<Override PartName="/word/numbering.xml" ContentType="application/vnd.openxmlformats-officedocument.wordprocessingml.numbering+xml"/></Types>)");
    package.add("_rels/.rels", R"(<Relationships xmlns="http://schemas.openxmlformats.org/package/2006/relationships">
<Relationship Id="rId1" Type="http://schemas.openxmlformats.org/officeDocument/2006/relationships/officeDocument" Target="word/document.xml"/>
</Relationships>)");
    package.add("word/_rels/document.xml.rels", R"(<Relationships xmlns="http://schemas.openxmlformats.org/package/2006/relationships">
<Relationship Id="rId1" Type="http://schemas.openxmlformats.org/officeDocument/2006/relationships/styles" Target="styles.xml"/>
<Relationship Id="rId2" Type="http://schemas.openxmlformats.org/officeDocument/2006/relationships/numbering" Target="numbering.xml"/>
</Relationships>)");
    package.add("word/document.xml", body);
    package.add("word/styles.xml", stylesXml());
    package.add("word/numbering.xml", numberingXml(lists));
    return package.finish();
}

bool pdf(const QString& markdown, const QString& path) {
    if (!qobject_cast<QGuiApplication*>(QCoreApplication::instance())) return false;
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly)) return false;
    {
        const MarkdownDocument doc(markdown);
        QPdfWriter writer(&file);
        writer.setResolution(144);
        writer.setPageSize(QPageSize(QPageSize::A4));
        writer.setPageMargins(QMarginsF(18, 18, 18, 18), QPageLayout::Millimeter);
        doc.print(&writer);
    }
    return file.pos() > 0 && file.error() == QFileDevice::NoError && file.commit();
}

bool writeText(const QString& path, const QByteArray& content) {
    QSaveFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(content) == content.size() && file.commit();
}

}  // namespace

bool writeDocument(const DocumentRecognitionResult& doc, DocumentExportFormat format, const QString& path) {
    if (!doc.ok) return false;
    const auto markdown = fromUtf8(doc.markdown);
    switch (format) {
    case DocumentExportFormat::Docx: return docx(markdown, path);
    case DocumentExportFormat::Markdown: return writeText(path, QByteArray::fromStdString(doc.markdown));
    case DocumentExportFormat::LaTeX:
        return writeText(path, markdown.isEmpty() && !doc.latex.empty() ? QByteArray::fromStdString(doc.latex) :
                         documentLatex(markdown).toUtf8());
    case DocumentExportFormat::Pdf: return pdf(markdown, path);
    default: return false;
    }
}

}  // namespace swooframe::core::toolbox
