#pragma once

#include "translation_internal.hpp"

namespace swooframe::core::translation {

QString assistantContent(const QJsonValue& content);
Rows parseChatRows(const QString& content, bool vision, std::size_t expected);

class SseResponse {
public:
    SseResponse(bool vision, const RowUpdate& onRow, const ContentUpdate& onContent = {});
    void feed(QByteArrayView chunk);
    QString finish();
    bool hasEvents() const { return seenEvent_; }

private:
    void line(QByteArrayView value);
    void dispatch();
    void updateRows();

    QByteArray pending_, event_;
    QString content_;
    RowUpdate onRow_;
    ContentUpdate onContent_;
    qsizetype cursor_ = -1, start_ = -1;
    std::size_t nextRow_ = 0;
    int depth_ = 0;
    bool vision_, seenEvent_ = false, finished_ = false, done_ = false;
    bool quoted_ = false, escaped_ = false, arrayEnd_ = false;
};

}  // namespace swooframe::core::translation
