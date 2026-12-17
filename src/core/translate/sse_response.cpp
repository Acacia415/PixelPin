#include "sse_response.hpp"

#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QStringList>

namespace swooframe::core::translation {
namespace {

constexpr qsizetype maxEvent = 1024 * 1024;

const QRegularExpression& rowPrefix(bool vision) {
    static const QRegularExpression rows(QStringLiteral(
        R"(^\s*(?:<think>[\s\S]*?</think>\s*)?(?:\x60{3}(?:json)?\s*)?(?:\{\s*"translations"\s*:\s*)?\[)"),
        QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression blocks(QStringLiteral(
        R"(^\s*(?:<think>[\s\S]*?</think>\s*)?(?:\x60{3}(?:json)?\s*)?\{\s*"blocks"\s*:\s*\[)"),
        QRegularExpression::CaseInsensitiveOption);
    return vision ? blocks : rows;
}

TextRow parseRow(const QJsonValue& value, bool vision) {
    if (!vision && value.isString()) return {{}, value.toString().trimmed()};
    const auto object = value.toObject();
    auto translation = assistantContent(object.value("translation")).trimmed();
    if (!vision && translation.isEmpty()) translation = assistantContent(object.value("text")).trimmed();
    return {assistantContent(object.value("source")).trimmed(), translation};
}

QString stripWrappers(QString text) {
    static const QRegularExpression thought(QStringLiteral(R"(<think>[\s\S]*?</think>|<think>[\s\S]*$)"),
                                            QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression fence(QStringLiteral(R"(^\x60{3}(?:json)?\s*|\s*\x60{3}$)"),
                                           QRegularExpression::CaseInsensitiveOption);
    return text.remove(thought).trimmed().remove(fence).trimmed();
}

}  // namespace

QString assistantContent(const QJsonValue& content) {
    if (content.isString()) return content.toString();
    QString text;
    for (const auto part : content.toArray()) {
        const auto object = part.toObject();
        if (object.value("type").toString() == "text" || object.value("type").toString() == "output_text")
            text += object.value("text").toString();
    }
    return text;
}

Rows parseChatRows(const QString& content, bool vision, std::size_t expected) {
    const auto text = stripWrappers(content);
    auto document = QJsonDocument::fromJson(text.toUtf8());
    if (document.isNull()) {
        // Some compatible services prepend a short label before the JSON array.
        const auto begin = text.indexOf(vision ? u'{' : u'[');
        const auto end = text.lastIndexOf(vision ? u'}' : u']');
        if (begin >= 0 && end > begin) document = QJsonDocument::fromJson(text.mid(begin, end - begin + 1).toUtf8());
    }
    if (document.isNull() && (text.startsWith(u'[') || text.startsWith(u'{')))
        throw ServiceError("Translation response contains incomplete structured text");
    Rows rows;
    if (document.isObject() || document.isArray()) {
        const auto values = document.isArray() && !vision ? document.array() :
                            document.object().value(vision ? "blocks" : "translations").toArray();
        for (const auto value : values) rows.push_back(parseRow(value, vision));
    } else if (!text.isEmpty()) {
        if (vision) rows.push_back({{}, text});
        else {
            for (const auto& line : text.split(u'\n'))
                if (!line.trimmed().isEmpty()) rows.push_back({{}, line.trimmed()});
        }
    }
    const bool hasText = std::any_of(rows.begin(), rows.end(), [](const auto& row) { return !row.translation.isEmpty(); });
    if (!hasText) throw ServiceError("Translation service returned empty text");
    if (vision) {
        std::erase_if(rows, [](const auto& row) { return row.translation.isEmpty(); });
    } else if (expected == 1 && rows.size() > 1) {
        QStringList parts;
        for (const auto& row : rows)
            if (!row.translation.isEmpty()) parts.push_back(row.translation);
        rows = {{{}, parts.join(u' ')}};
    } else if (rows.size() != expected ||
               std::any_of(rows.begin(), rows.end(), [](const auto& row) { return row.translation.isEmpty(); })) {
        throw ServiceError("Translation response row count does not match the source");
    }
    return rows;
}

SseResponse::SseResponse(bool vision, const RowUpdate& onRow, const ContentUpdate& onContent)
    : onRow_(onRow), onContent_(onContent), vision_(vision) {}

void SseResponse::feed(QByteArrayView chunk) {
    qsizetype cursor = 0;
    while (cursor < chunk.size() && !done_) {
        const auto end = chunk.indexOf('\n', cursor);
        const auto section = end >= 0 ? chunk.sliced(cursor, end - cursor) : chunk.sliced(cursor);
        if (pending_.size() + section.size() > maxEvent) throw ServiceError("Translation stream event exceeded the size limit");
        pending_.append(section.data(), section.size());
        if (end < 0) break;
        line(pending_);
        pending_.clear();
        cursor = end + 1;
    }
}

void SseResponse::line(QByteArrayView value) {
    if (value.startsWith("\xef\xbb\xbf")) value = value.sliced(3);
    if (value.endsWith('\r')) value.chop(1);
    if (value.isEmpty()) {
        dispatch();
        return;
    }
    if (!value.startsWith("data:")) return;
    value = value.sliced(5);
    if (value.startsWith(' ')) value = value.sliced(1);
    if (!event_.isEmpty()) event_ += '\n';
    if (event_.size() + value.size() > maxEvent) throw ServiceError("Translation stream event exceeded the size limit");
    event_.append(value.data(), value.size());
}

void SseResponse::dispatch() {
    if (event_.isEmpty() || done_) return;
    seenEvent_ = true;
    if (event_.trimmed() == "[DONE]") {
        done_ = true;
        event_.clear();
        return;
    }
    const auto doc = QJsonDocument::fromJson(event_);
    event_.clear();
    if (!doc.isObject() || doc.object().contains("error")) throw ServiceError("Translation stream returned an invalid event");
    const auto choices = doc.object().value("choices").toArray();
    if (choices.isEmpty()) return; // Usage can arrive as a separate event.
    const auto choice = choices.at(0).toObject();
    const auto reason = choice.value("finish_reason").toString();
    if (reason == "length" || reason == "content_filter") throw ServiceError("Translation stream ended before output was complete");
    if (!reason.isEmpty()) finished_ = true;
    const auto fragment = assistantContent(choice.value("delta").toObject().value("content"));
    if (fragment.isEmpty()) return;
    content_ += fragment;
    if (onContent_) onContent_(content_);
    updateRows();
}

void SseResponse::updateRows() {
    if (!onRow_ || arrayEnd_) return;
    if (cursor_ < 0) {
        const auto prefix = rowPrefix(vision_).match(content_);
        if (!prefix.hasMatch()) return;
        cursor_ = prefix.capturedEnd();
    }

    const QStringView view(content_);
    while (cursor_ < view.size()) {
        const auto at = cursor_++;
        const auto c = view[at];
        if (start_ < 0 && c.isSpace()) continue;
        if (!quoted_ && depth_ == 0 && (c == u',' || c == u']')) {
            if (start_ >= 0) {
                const auto rowJson = view.sliced(start_, at - start_).toUtf8();
                const auto values = QJsonDocument::fromJson("[" + rowJson + "]").array();
                if (values.size() == 1) {
                    const auto row = parseRow(values.at(0), vision_);
                    if (!row.translation.isEmpty()) onRow_(nextRow_, row);
                }
                ++nextRow_;
                start_ = -1;
            }
            if (c == u']') {
                arrayEnd_ = true;
                return;
            }
            continue;
        }
        if (start_ < 0) start_ = at;
        if (quoted_) {
            if (escaped_) escaped_ = false;
            else if (c == u'\\') escaped_ = true;
            else if (c == u'"') quoted_ = false;
        } else if (c == u'"') {
            quoted_ = true;
        } else if (c == u'{' || c == u'[') {
            ++depth_;
        } else if (c == u'}' || c == u']') {
            --depth_;
        }
    }
}

QString SseResponse::finish() {
    if (!pending_.isEmpty()) {
        line(pending_);
        pending_.clear();
    }
    dispatch();
    if (!done_ && !finished_) throw ServiceError("Translation stream closed before completion");
    return content_;
}

}  // namespace swooframe::core::translation
