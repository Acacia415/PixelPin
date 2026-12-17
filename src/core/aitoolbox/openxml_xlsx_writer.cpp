#include "toolbox_internal.hpp"
#include "zip_package.hpp"

#include <map>
#include <tuple>

#include <QRegularExpression>
#include <QXmlStreamWriter>

namespace swooframe::core::toolbox {
namespace {

constexpr auto spreadsheetNs = "http://schemas.openxmlformats.org/spreadsheetml/2006/main";

QString address(int row, int col) {
    QString label;
    for (int n = col + 1; n > 0; n = (n - 1) / 26) label.prepend(QChar(u'A' + (n - 1) % 26));
    return label + QString::number(row + 1);
}

bool valid(const TableRecognitionResult& table) {
    if (!table.ok || table.rows < 1 || table.cols < 1 || table.rows > 1048576 || table.cols > 16384) return false;
    struct Event { int row, left, right; bool start; };
    std::vector<Event> events;
    events.reserve(table.cells.size() * 2);
    for (const auto& cell : table.cells) {
        if (cell.row < 0 || cell.col < 0 || cell.rowSpan < 1 || cell.colSpan < 1 ||
            int64_t(cell.row) + cell.rowSpan > table.rows || int64_t(cell.col) + cell.colSpan > table.cols) return false;
        events.push_back({cell.row, cell.col, cell.col + cell.colSpan, true});
        events.push_back({cell.row + cell.rowSpan, cell.col, cell.col + cell.colSpan, false});
    }
    std::ranges::sort(events, {}, [](const auto& e) { return std::tuple(e.row, e.start, e.left); });
    std::map<int, int> active;
    for (const auto& event : events) {
        if (!event.start) {
            active.erase(event.left);
            continue;
        }
        const auto next = active.lower_bound(event.left);
        if ((next != active.end() && next->first < event.right) ||
            (next != active.begin() && std::prev(next)->second > event.left)) return false;
        active.emplace_hint(next, event.left, event.right);
    }
    return true;
}

QString cellText(const std::string& value) {
    static const QRegularExpression escaped(QStringLiteral(R"(_x(?=[a-fA-F0-9]{4}_))"));
    auto text = xmlSafe(fromUtf8(value));
    text.replace(escaped, QStringLiteral("_x005F_x"));
    return text;
}

int displayWidth(QStringView text) {
    int width = 0, longest = 0;
    for (const auto c : text) {
        if (c == u'\n' || c == u'\r') width = 0;
        else width += c.unicode() >= 0x2e80 ? 2 : 1;
        longest = std::max(width, longest);
        if (longest >= 58) return 60;
    }
    return std::clamp(longest + 2, 8, 60);
}

QByteArray sheet(const TableRecognitionResult& table) {
    std::vector<const TableCell*> ordered;
    std::map<int, int> widths;
    std::vector<QString> merges;
    ordered.reserve(table.cells.size());
    for (const auto& cell : table.cells) {
        ordered.push_back(&cell);
        const auto width = displayWidth(fromUtf8(cell.text)) / cell.colSpan;
        widths[cell.col] = std::max(widths[cell.col], std::max(8, width));
        if (cell.rowSpan > 1 || cell.colSpan > 1)
            merges.push_back(address(cell.row, cell.col) + u':' + address(cell.row + cell.rowSpan - 1, cell.col + cell.colSpan - 1));
    }
    std::ranges::sort(ordered, {}, [](const auto* cell) { return std::pair(cell->row, cell->col); });

    QByteArray out;
    QXmlStreamWriter xml(&out);
    xml.writeStartDocument();
    xml.writeStartElement("worksheet");
    xml.writeDefaultNamespace(spreadsheetNs);
    xml.writeEmptyElement("dimension");
    xml.writeAttribute("ref", QStringLiteral("A1:") + address(table.rows - 1, table.cols - 1));
    if (!widths.empty()) {
        xml.writeStartElement("cols");
        for (const auto& [column, width] : widths) {
            const auto c = QString::number(column + 1);
            xml.writeEmptyElement("col");
            xml.writeAttribute("min", c);
            xml.writeAttribute("max", c);
            xml.writeAttribute("width", QString::number(width));
            xml.writeAttribute("customWidth", "1");
        }
        xml.writeEndElement();
    }
    xml.writeStartElement("sheetData");
    int row = -1;
    for (const auto* cell : ordered) {
        if (cell->row != row) {
            if (row >= 0) xml.writeEndElement();
            row = cell->row;
            xml.writeStartElement("row");
            xml.writeAttribute("r", QString::number(row + 1));
        }
        xml.writeStartElement("c");
        xml.writeAttribute("r", address(row, cell->col));
        xml.writeAttribute("t", "inlineStr");
        if (!row) xml.writeAttribute("s", "1");
        xml.writeStartElement("is");
        xml.writeStartElement("t");
        xml.writeAttribute("xml:space", "preserve");
        xml.writeCharacters(cellText(cell->text));
        xml.writeEndElement();
        xml.writeEndElement();
        xml.writeEndElement();
    }
    if (row >= 0) xml.writeEndElement();
    xml.writeEndElement();
    if (!merges.empty()) {
        xml.writeStartElement("mergeCells");
        xml.writeAttribute("count", QString::number(merges.size()));
        for (const auto& range : merges) {
            xml.writeEmptyElement("mergeCell");
            xml.writeAttribute("ref", range);
        }
        xml.writeEndElement();
    }
    xml.writeEndDocument();
    return xml.hasError() ? QByteArray{} : out;
}

}  // namespace

bool writeXlsx(const TableRecognitionResult& table, const QString& path) {
    if (!valid(table)) return false;
    const auto xml = sheet(table);
    if (xml.isEmpty()) return false;
    ZipPackage file(path);
    file.add("[Content_Types].xml", R"(<Types xmlns="http://schemas.openxmlformats.org/package/2006/content-types">
<Default Extension="rels" ContentType="application/vnd.openxmlformats-package.relationships+xml"/>
<Default Extension="xml" ContentType="application/xml"/>
<Override PartName="/xl/workbook.xml" ContentType="application/vnd.openxmlformats-officedocument.spreadsheetml.sheet.main+xml"/>
<Override PartName="/xl/worksheets/sheet1.xml" ContentType="application/vnd.openxmlformats-officedocument.spreadsheetml.worksheet+xml"/>
<Override PartName="/xl/styles.xml" ContentType="application/vnd.openxmlformats-officedocument.spreadsheetml.styles+xml"/></Types>)");
    file.add("_rels/.rels", R"(<Relationships xmlns="http://schemas.openxmlformats.org/package/2006/relationships">
<Relationship Id="rId1" Type="http://schemas.openxmlformats.org/officeDocument/2006/relationships/officeDocument" Target="xl/workbook.xml"/>
</Relationships>)");
    file.add("xl/workbook.xml", R"(<workbook xmlns="http://schemas.openxmlformats.org/spreadsheetml/2006/main"
xmlns:r="http://schemas.openxmlformats.org/officeDocument/2006/relationships"><sheets>
<sheet name="Sheet1" sheetId="1" r:id="rId1"/></sheets></workbook>)");
    file.add("xl/_rels/workbook.xml.rels", R"(<Relationships xmlns="http://schemas.openxmlformats.org/package/2006/relationships">
<Relationship Id="rId1" Type="http://schemas.openxmlformats.org/officeDocument/2006/relationships/worksheet" Target="worksheets/sheet1.xml"/>
<Relationship Id="rId2" Type="http://schemas.openxmlformats.org/officeDocument/2006/relationships/styles" Target="styles.xml"/></Relationships>)");
    file.add("xl/styles.xml", R"(<styleSheet xmlns="http://schemas.openxmlformats.org/spreadsheetml/2006/main">
<fonts count="2"><font><sz val="11"/><name val="Calibri"/></font><font><b/><sz val="11"/><name val="Calibri"/></font></fonts>
<fills count="3"><fill><patternFill patternType="none"/></fill><fill><patternFill patternType="gray125"/></fill>
<fill><patternFill patternType="solid"><fgColor rgb="FFECEFF3"/><bgColor indexed="64"/></patternFill></fill></fills>
<borders count="1"><border><left/><right/><top/><bottom/><diagonal/></border></borders>
<cellStyleXfs count="1"><xf numFmtId="0" fontId="0" fillId="0" borderId="0"/></cellStyleXfs>
<cellXfs count="2"><xf numFmtId="0" fontId="0" fillId="0" borderId="0" xfId="0"/>
<xf numFmtId="0" fontId="1" fillId="2" borderId="0" xfId="0" applyFont="1" applyFill="1"/></cellXfs>
<cellStyles count="1"><cellStyle name="Normal" xfId="0" builtinId="0"/></cellStyles></styleSheet>)");
    file.add("xl/worksheets/sheet1.xml", xml);
    return file.finish();
}

}  // namespace swooframe::core::toolbox
