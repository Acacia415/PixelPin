#include "ui/foundation/watermark.hpp"

#include <cmath>

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFontInfo>
#include <QFontMetricsF>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPainter>
#include <QPainterPath>
#include <QPainterPathStroker>
#include <QSaveFile>

#include "pixelpin/contracts/i_settings_store.hpp"

namespace pixelpin::ui {
namespace {

QString pathFor(const contracts::ISettingsStore& store) {
    const auto path = store.storagePolicy().dataDirectory / "watermark_state.json";
    return store.isStoragePathAllowed(path, true) ? QString::fromStdWString(path.wstring()) : QString();
}

QJsonObject readState(const QString& path) {
    if (path.isEmpty()) return {};
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly) || file.size() > 32768) return {};
    return QJsonDocument::fromJson(file.read(32768)).object();
}

QImage buildTile(const QJsonObject& state, int position) {
    const auto expanded = expandWatermarkTemplate(state.value("text").toString().left(2048));
    if (expanded.trimmed().isEmpty()) return {};
    const auto family = state.value("font_family").toString().trimmed().left(128);
    QFont font = family.isEmpty() ? QFont() : QFont(family);
    font.setPointSize(qBound(8, qRound(state.value("font_size").toDouble(18)), 80));
    const QFontMetricsF metrics(font);
    const auto lines = expanded.split(u'\n');
    const double lineHeight = qMax(1.0, metrics.height());
    double width = 0;
    for (const auto& line : lines) width = qMax(width, metrics.horizontalAdvance(line));
    const int gap = qBound(0, qRound(state.value("gap").toDouble(20)), 100);
    const bool outline = state.value("outline").toBool(false);
    const double outlineRadius = outline ? qMax(8, QFontInfo(font).pixelSize()) * 0.1 : 0;
    const double margin = (position == 0 ? 2.0 * gap * lineHeight / 100.0 : 0.1 * lineHeight) + outlineRadius;

    const int tileWidth = qMax(1, int(std::ceil(width + 2 * margin)));
    const int tileHeight = qMax(1, int(std::ceil(lineHeight * lines.size() + 2 * margin)));
    if (int64_t(tileWidth) * tileHeight > 8'000'000) return {};
    QImage image(tileWidth, tileHeight, QImage::Format_ARGB32_Premultiplied);
    if (image.isNull()) return {};
    image.fill(Qt::transparent);

    QColor textColor(state.value("color").toString(QStringLiteral("#ff0f00")));
    if (!textColor.isValid()) textColor = QColor("#ff0f00");
    textColor.setAlphaF(qBound(10, qRound(state.value("opacity").toDouble(30)), 100) / 100.0);
    QPainter painter(&image);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setRenderHint(QPainter::TextAntialiasing);
    painter.translate(margin, margin);
    if (outline) {
        QPainterPath glyphs;
        double baseline = metrics.ascent();
        for (const auto& line : lines) {
            glyphs.addText(0, baseline, font, line);
            baseline += lineHeight;
        }
        QPainterPathStroker stroker;
        stroker.setWidth(qMax(1.2, outlineRadius * 2));
        stroker.setCapStyle(Qt::RoundCap);
        stroker.setJoinStyle(Qt::RoundJoin);
        const double luma = 0.299 * textColor.red() + 0.587 * textColor.green() + 0.114 * textColor.blue();
        QColor border(luma > 160 ? Qt::black : Qt::white);
        border.setAlpha(textColor.alpha());
        painter.fillPath(stroker.createStroke(glyphs), border);
    }
    painter.setFont(font);
    painter.setPen(textColor);
    double baseline = metrics.ascent();
    for (const auto& line : lines) {
        painter.drawText(QPointF(0, baseline), line);
        baseline += lineHeight;
    }
    painter.end();
    return image;
}

}  // namespace

QString watermarkTemplate(const contracts::ISettingsStore& store) {
    return readState(pathFor(store)).value("text").toString().left(2048);
}

bool saveWatermarkTemplate(const contracts::ISettingsStore& store, const QString& text) {
    const auto path = pathFor(store);
    if (path.isEmpty() || !QDir().mkpath(QFileInfo(path).absolutePath())) return false;
    auto state = readState(path);
    state.insert("text", text.left(2048));
    QSaveFile file(path);
    const auto data = QJsonDocument(state).toJson(QJsonDocument::Compact);
    return file.open(QIODevice::WriteOnly) && file.write(data) == data.size() && file.commit();
}

QString expandWatermarkTemplate(const QString& text, const QDateTime& time) {
    QString output;
    qsizetype offset = 0;
    while (offset < text.size()) {
        const auto begin = text.indexOf(u'$', offset);
        if (begin < 0) return output + text.mid(offset);
        output += text.mid(offset, begin - offset);
        const auto end = text.indexOf(u'$', begin + 1);
        if (end < 0) return text;
        if (end == begin + 1) output += u'$';
        else output += time.toString(text.mid(begin + 1, end - begin - 1));
        offset = end + 1;
    }
    return output;
}

WatermarkStamp WatermarkStamp::load(const contracts::ISettingsStore& store) {
    const auto state = readState(pathFor(store));
    WatermarkStamp stamp;
    const int position = state.value("position").toInt();
    stamp.position_ = position >= 0 && position <= 7 ? position : 0;
    stamp.angle_ = std::fmod(state.value("angle").toDouble(315), 360.0);
    stamp.tile_ = buildTile(state, stamp.position_);
    return stamp;
}

void WatermarkStamp::paint(QPainter& painter, const QRectF& area) const {
    if (tile_.isNull() || area.isEmpty()) return;
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setRenderHint(QPainter::SmoothPixmapTransform);
    painter.setClipRect(area, Qt::IntersectClip);
    if (position_ == 0) {
        QBrush brush(tile_);
        brush.setTransform(QTransform().rotate(angle_));
        painter.translate(area.topLeft());
        painter.fillRect(QRectF(QPointF(), area.size()), brush);
    } else {
        constexpr qreal horizontal[]{0, 1, 0, 1, 0, .5, .5, .5};
        constexpr qreal vertical[]{0, 1, 1, 0, 0, 0, 1, .5};
        painter.drawImage(area.topLeft() + QPointF((area.width() - tile_.width()) * horizontal[position_],
                                                   (area.height() - tile_.height()) * vertical[position_]), tile_);
    }
    painter.restore();
}

}  // namespace pixelpin::ui
