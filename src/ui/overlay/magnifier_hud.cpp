#include "ui/overlay/magnifier_hud.hpp"

#include <algorithm>
#include <cmath>

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPainter>
#include <QPen>

#include "ui/foundation/theme_manager.hpp"
#include "ui/overlay/capture_session.hpp"
#include "ui/overlay/overlay_frame_painter.hpp"
#include "ui/overlay/overlay_screen_widget.hpp"

namespace swooframe::ui {

namespace {

constexpr int kZoomWidthPx = 15 * 11;
constexpr int kZoomHeightPx = 7 * 11;

int halfUpRound(double v) noexcept { return static_cast<int>(std::floor(v + 0.5)); }

std::tuple<int, int, int> rgbToHsvDeg(int red, int green, int blue) noexcept {
    const double r = red / 255.0, g = green / 255.0, b = blue / 255.0;
    const double maxV = std::max({r, g, b}), minV = std::min({r, g, b});
    const double delta = maxV - minV;
    double hue = 0.0;
    if (delta > 0.0) {
        if (maxV == r) hue = 60.0 * std::fmod(((g - b) / delta) + 6.0, 6.0);
        else if (maxV == g) hue = 60.0 * (((b - r) / delta) + 2.0);
        else hue = 60.0 * (((r - g) / delta) + 4.0);
    }
    const double sat = (maxV == 0.0) ? 0.0 : (delta / maxV) * 100.0;
    return {halfUpRound(hue) % 360, halfUpRound(sat), halfUpRound(maxV * 100.0)};
}

std::tuple<int, int, int> rgbToHslDeg(int red, int green, int blue) noexcept {
    const double r = red / 255.0, g = green / 255.0, b = blue / 255.0;
    const double maxV = std::max({r, g, b}), minV = std::min({r, g, b});
    const double delta = maxV - minV;
    const double light = (maxV + minV) * 0.5;
    double sat = 0.0;
    if (delta > 0.0) sat = delta / (1.0 - std::abs(2.0 * light - 1.0));
    const auto [h, _s, _v] = rgbToHsvDeg(red, green, blue);
    return {h, halfUpRound(sat * 100.0), halfUpRound(light * 100.0)};
}

QString formatChannel(int value, QChar mod) {
    if (mod == QLatin1Char('x')) return QStringLiteral("%1").arg(value, 2, 16, QLatin1Char('0')).toLower();
    if (mod == QLatin1Char('X')) return QStringLiteral("%1").arg(value, 2, 16, QLatin1Char('0')).toUpper();
    if (mod == QLatin1Char('h')) return QString::number(value >> 4, 16).toLower();
    if (mod == QLatin1Char('H')) return QString::number(value >> 4, 16).toUpper();
    return QString::number(value);
}

void drawDoubleBorder(QPainter& painter, qreal x, qreal y, qreal w, qreal h) {
    if (w < 4.0 || h < 4.0) return;
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing, false);
    painter.setBrush(Qt::NoBrush);
    painter.setPen(QPen(Qt::black, 1.0));
    painter.drawRect(QRectF(x, y, w - 1.0, h - 1.0));
    painter.setPen(QPen(Qt::white, 1.0));
    painter.drawRect(QRectF(x + 1.0, y + 1.0, w - 3.0, h - 3.0));
    painter.restore();
}

}  // namespace

const std::vector<ColorFormatSpec>& defaultMagnifierColorFormats() {
    static const std::vector<ColorFormatSpec> kDefaults{
        {QStringLiteral("RGB"), QStringLiteral("rgb(%Re, %Gr, %Bl)"), true},
        {QStringLiteral("BGR"), QStringLiteral("bgr(%Bl, %Gr, %Re)"), false},
        {QStringLiteral("HEX"), QStringLiteral("%Rex%Grx%Blx"), false},
        {QStringLiteral("#HEX"), QStringLiteral("#%Rex%Grx%Blx"), true},
        {QStringLiteral("HSV"), QStringLiteral("hsv(%Hu, %Sb%, %Va%)"), false},
        {QStringLiteral("HSL"), QStringLiteral("hsl(%Hu, %Sl%, %Ll%)"), false},
    };
    return kDefaults;
}

std::vector<ColorFormatSpec> parseMagnifierColorFormats(const QString& jsonValue) {
    if (jsonValue.trimmed().isEmpty() || jsonValue.size() > 8192) {
        return defaultMagnifierColorFormats();
    }
    const QJsonDocument doc = QJsonDocument::fromJson(jsonValue.toUtf8());
    if (!doc.isArray()) return defaultMagnifierColorFormats();
    const QJsonArray arr = doc.array();
    if (arr.isEmpty() || arr.size() > 32) return defaultMagnifierColorFormats();
    std::vector<ColorFormatSpec> out;
    for (const QJsonValue& val : arr) {
        if (!val.isObject()) continue;
        const QJsonObject obj = val.toObject();
        const QString name = obj.value(QStringLiteral("name")).toString().trimmed();
        const QString tmpl = obj.value(QStringLiteral("template")).toString();
        if (!name.isEmpty() && !tmpl.isEmpty()) {
            out.push_back(ColorFormatSpec{name, tmpl, obj.value(QStringLiteral("enabled")).toBool(false)});
        }
    }
    return out.empty() ? defaultMagnifierColorFormats() : out;
}

MagnifierOptions MagnifierOptions::fromSettings(const contracts::SettingsData& settings) {
    MagnifierOptions opt;
    opt.formats = parseMagnifierColorFormats(QString::fromStdString(settings.magnifier_color_formats));
    opt.colorFormat = QString::fromStdString(settings.magnifier_color_format);
    opt.relativeCoordinates = settings.magnifier_relative_coords;
    opt.content = std::clamp(settings.magnifier_content, 0, 255);
    opt.power = std::clamp(settings.magnifier_power, 1, 100);
    opt.showShortcutTips = settings.magnifier_shortcut_tips;
    opt.gridColor = QString::fromStdString(settings.magnifier_grid_color);
    opt.smoothZoom = settings.magnifier_smooth_zoom;
    return opt;
}

ColorFormatSpec nextEnabledColorFormat(const QString& currentName, const std::vector<ColorFormatSpec>& formats) {
    std::vector<ColorFormatSpec> enabled;
    for (const auto& f : formats) {
        if (f.enabled) enabled.push_back(f);
    }
    if (enabled.empty()) return defaultMagnifierColorFormats().front();
    for (std::size_t i = 0; i < enabled.size(); ++i) {
        if (enabled[i].name == currentName) {
            return enabled[(i + 1) % enabled.size()];
        }
    }
    return enabled.front();
}

QString formatMagnifierColorValue(
    const QColor& rgb, const QString& formatOrTemplate, contracts::PixelPoint cursor,
    const std::optional<contracts::PixelRect>& selection, const std::vector<ColorFormatSpec>& formats) {
    const int red = std::clamp(rgb.red(), 0, 255);
    const int green = std::clamp(rgb.green(), 0, 255);
    const int blue = std::clamp(rgb.blue(), 0, 255);

    QString tmpl;
    for (const auto& f : formats) {
        if (f.name == formatOrTemplate) { tmpl = f.formatTemplate; break; }
    }
    if (tmpl.isEmpty()) {
        if (formatOrTemplate.contains(QLatin1Char('%'))) {
            tmpl = formatOrTemplate;
        } else {
            for (const auto& f : defaultMagnifierColorFormats()) {
                if (f.name == formatOrTemplate) { tmpl = f.formatTemplate; break; }
            }
            if (tmpl.isEmpty()) tmpl = QStringLiteral("rgb(%Re, %Gr, %Bl)");
        }
    }

    const auto [hu, sb, va] = rgbToHsvDeg(red, green, blue);
    const auto [_hl, sl, ll] = rgbToHslDeg(red, green, blue);
    const contracts::PixelRect sel = selection.value_or(contracts::PixelRect{0, 0, 0, 0});

    QString out;
    for (int i = 0; i < tmpl.size();) {
        if (tmpl[i] != QLatin1Char('%') || i + 2 >= tmpl.size()) {
            out.append(tmpl[i++]);
            continue;
        }
        const QString tok = tmpl.mid(i + 1, 2);
        const QChar mod = (i + 3 < tmpl.size() && QStringLiteral("xXhH").contains(tmpl[i + 3])) ? tmpl[i + 3] : QChar();
        const int step = mod.isNull() ? 3 : 4;
        if (tok == QStringLiteral("Re")) { out.append(formatChannel(red, mod)); i += step; }
        else if (tok == QStringLiteral("Gr")) { out.append(formatChannel(green, mod)); i += step; }
        else if (tok == QStringLiteral("Bl")) { out.append(formatChannel(blue, mod)); i += step; }
        else if (tok == QStringLiteral("Hu")) { out.append(QString::number(hu)); i += 3; }
        else if (tok == QStringLiteral("Sb")) { out.append(QString::number(sb)); i += 3; }
        else if (tok == QStringLiteral("Va")) { out.append(QString::number(va)); i += 3; }
        else if (tok == QStringLiteral("Sl")) { out.append(QString::number(sl)); i += 3; }
        else if (tok == QStringLiteral("Ll")) { out.append(QString::number(ll)); i += 3; }
        else if (tok == QStringLiteral("Mx")) { out.append(QString::number(cursor.x)); i += 3; }
        else if (tok == QStringLiteral("My")) { out.append(QString::number(cursor.y)); i += 3; }
        else if (tok == QStringLiteral("Rx")) { out.append(QString::number(sel.x)); i += 3; }
        else if (tok == QStringLiteral("Ry")) { out.append(QString::number(sel.y)); i += 3; }
        else if (tok == QStringLiteral("Rw")) { out.append(QString::number(sel.width)); i += 3; }
        else if (tok == QStringLiteral("Rh")) { out.append(QString::number(sel.height)); i += 3; }
        else { out.append(QLatin1Char('%')); ++i; }
    }
    return out;
}

bool canUseRelativeCoordinates(
    const std::optional<contracts::PixelRect>& selection,
    const std::optional<contracts::PixelRect>& screenPhysical) noexcept {
    if (!selection.has_value() || !selection->isValid()) return false;
    if (screenPhysical.has_value() && *selection == *screenPhysical) return false;
    return !(selection->x == 0 && selection->y == 0);
}

MagnifierCoordinateInfo computeMagnifierCoordinates(
    contracts::PixelPoint cursor, const std::optional<contracts::PixelRect>& selection,
    const std::optional<contracts::PixelRect>& screenPhysical, bool relativeEnabled) noexcept {
    const bool avail = canUseRelativeCoordinates(selection, screenPhysical);
    const bool useRel = relativeEnabled && avail;
    const contracts::PixelPoint pt = useRel
        ? contracts::PixelPoint{cursor.x - selection->x, cursor.y - selection->y}
        : cursor;
    return MagnifierCoordinateInfo{pt, useRel, avail};
}

QString formatMagnifierCoordinateText(contracts::PixelPoint pt) {
    return QStringLiteral("(%1 , %2)").arg(pt.x, 4).arg(pt.y, 4);
}

std::pair<int, int> magnifierGridDimensions(int power) noexcept {
    const int p = std::max(1, power);
    return {std::max(1, halfUpRound(static_cast<double>(kZoomWidthPx) / p)),
            std::max(1, halfUpRound(static_cast<double>(kZoomHeightPx) / p))};
}

QStringList magnifierShortcutHints(const MagnifierOptions& options, bool relativeAvailable) {
    if (!options.showShortcutTips) return {};
    QStringList hints;
    int enabledCount = 0;
    for (const auto& f : options.formats) if (f.enabled) ++enabledCount;
    if (enabledCount > 1) hints.push_back(QStringLiteral("Shift: 切换颜色格式"));
    if (!options.colorFormat.isEmpty()) hints.push_back(QStringLiteral("C: 复制颜色值"));
    if (relativeAvailable) hints.push_back(QStringLiteral("P: 切换全局/相对坐标"));
    return hints;
}

QSize magnifierPanelDimensions(bool relativeAvailable, const MagnifierOptions& options) {
    const auto [cols, rows] = magnifierGridDimensions(options.power);
    int rowsHeight = (options.content & MagnifierContent::Coordinates) ? 24 : 0;
    if (!options.colorFormat.isEmpty()) rowsHeight += 21;
    rowsHeight += 20 * static_cast<int>(magnifierShortcutHints(options, relativeAvailable).size());
    const int infoHeight = rowsHeight + (rowsHeight > 0 ? 5 : 0);
    return QSize(cols * options.power, rows * options.power + infoHeight);
}

QPoint computeMagnifierLocalPosition(
    const QPointF& cursorLocal, const QSize& panelSize, const QSize& screenSize,
    const std::optional<contracts::PixelRect>& avoidRect) noexcept {
    const int cx = static_cast<int>(std::lround(cursorLocal.x()));
    const int cy = static_cast<int>(std::lround(cursorLocal.y()));
    const int w = panelSize.width(), h = panelSize.height();
    const int sw = std::max(1, screenSize.width()), sh = std::max(1, screenSize.height());
    constexpr int kOx = 10, kOy = 20;

    int x = cx + kOx;
    int y = cy + kOy;
    if (y + h > sh) y = cy - kOy - h;
    if (x + w > sw) x = cx - kOx - w;
    x = std::clamp(x, 0, std::max(0, sw - w));
    y = std::clamp(y, 0, std::max(0, sh - h));

    if (avoidRect.has_value() && contracts::PixelRect{x, y, w, h}.intersection(*avoidRect).has_value()) {
        y = std::clamp(avoidRect->y - 4 - h, 0, std::max(0, sh - h));
    }
    return QPoint(x, y);
}

MagnifierHud::MagnifierHud(OverlayScreenWidget* overlayOwner)
    : QWidget(overlayOwner),
      overlay_(overlayOwner),
      valueFont_(labelFont(9.0)),
      valueMetrics_(valueFont_),
      hintFont_(labelFont(8.5)) {
    setObjectName(QStringLiteral("magnifierWidget"));
    setAccessibleName(QStringLiteral("像素放大镜"));
    setFocusPolicy(Qt::NoFocus);
    setAttribute(Qt::WA_TransparentForMouseEvents, true);
    hide();
}

QImage MagnifierHud::samplePhysicalPatch(
    const contracts::CaptureSnapshot& snapshot, contracts::PixelPoint center, int columns, int rows) {
    const contracts::PixelRect area{center.x - columns / 2, center.y - rows / 2, columns, rows};
    QImage patch(columns, rows, QImage::Format_RGBA8888);
    patch.fill(QColor(QStringLiteral("#1e1e1e")));
    QPainter painter(&patch);
    for (const auto& frame : snapshot.frames) {
        const auto overlap = area.intersection(frame.display.physical);
        if (!overlap.has_value() || frame.image.empty()) continue;
        const QImage view(
            frame.image.data(), frame.image.width(), frame.image.height(),
            frame.image.stride(), QImage::Format_RGBA8888);
        const QRectF src(overlap->x - frame.display.physical.x, overlap->y - frame.display.physical.y, overlap->width, overlap->height);
        const QRectF dst(overlap->x - area.x, overlap->y - area.y, overlap->width, overlap->height);
        painter.drawImage(dst, view, src);
    }
    return patch;
}

QImage MagnifierHud::buildScenePatch(int columns, int rows) const {
    if (!overlay_ || !overlay_->session()) return {};
    const CaptureSession* session = overlay_->session();
    const contracts::PixelPoint cur = session->cursorPosition();
    QImage patch = samplePhysicalPatch(session->snapshot(), cur, columns | 1, rows | 1);
    if ((session->magnifierOptions().content & MagnifierContent::SceneLayers) && session->displaySelection().has_value()) {
        QPainter p(&patch);
        const int halfW = patch.width() / 2;
        const int halfH = patch.height() / 2;
        p.translate(halfW - cur.x, halfH - cur.y);
        p.setClipRect(QRectF(cur.x - halfW - 2, cur.y - halfH - 2, patch.width() + 4, patch.height() + 4));
        overlay_->paintMagnifierSceneLayers(p);
    }
    return patch;
}

QColor MagnifierHud::sampleCenterColor() const {
    if (!overlay_ || !overlay_->session()) return {};
    const auto [cols, rows] = magnifierGridDimensions(overlay_->session()->magnifierOptions().power);
    const QImage img = buildScenePatch(cols, rows);
    return img.isNull() ? QColor{} : img.pixelColor(img.width() / 2, img.height() / 2);
}

void MagnifierHud::paintEvent(QPaintEvent* /*event*/) {
    if (!overlay_ || !overlay_->session() || !overlay_->session()->isActive()) return;
    const CaptureSession* session = overlay_->session();
    const MagnifierOptions& opt = session->magnifierOptions();
    const int scale = opt.power;
    const auto [cols, rows] = magnifierGridDimensions(scale);
    const qreal zoomW = cols * scale, zoomH = rows * scale;
    const QImage patch = buildScenePatch(cols, rows);
    if (patch.isNull()) return;

    const qreal patchW = patch.width() * scale, patchH = patch.height() * scale;
    const qreal x0 = (zoomW - patchW) * 0.5, y0 = (zoomH - patchH) * 0.5;

    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing, false);
    painter.save();
    painter.setClipRect(QRectF(0.0, 0.0, zoomW, zoomH));
    painter.setRenderHint(QPainter::SmoothPixmapTransform, opt.smoothZoom);
    painter.drawImage(QRectF(x0, y0, patchW, patchH), patch);

    const qreal centerX = (zoomW - scale) * 0.5, centerY = (zoomH - scale) * 0.5;
    if (opt.content & MagnifierContent::Cross) {
        QColor cross{QLatin1StringView(kSelectionBlueHex)};
        cross.setAlpha(128);
        painter.fillRect(QRectF(0.0, centerY, centerX, scale), cross);
        painter.fillRect(QRectF(centerX + scale, centerY, centerX, scale), cross);
        painter.fillRect(QRectF(centerX, 0.0, scale, centerY), cross);
        painter.fillRect(QRectF(centerX, centerY + scale, scale, centerY), cross);
    }
    if (opt.content & MagnifierContent::Grid) {
        painter.setPen(QPen(QColor(opt.gridColor), 1.0));
        for (int c = 1; c < patch.width(); ++c) painter.drawLine(QPointF(x0 + c * scale, 0.0), QPointF(x0 + c * scale, zoomH - 1.0));
        for (int r = 1; r < patch.height(); ++r) painter.drawLine(QPointF(0.0, y0 + r * scale), QPointF(zoomW - 1.0, y0 + r * scale));
    }
    if (opt.content & MagnifierContent::Center) {
        drawDoubleBorder(painter, centerX - 1.0, centerY - 1.0, scale + 2.0, scale + 2.0);
        drawDoubleBorder(painter, 0.0, 0.0, zoomW, zoomH);
    }
    painter.restore();

    const qreal panelW = width(), panelH = height();
    painter.fillRect(QRectF(0.0, zoomH, panelW, panelH - zoomH), QColor(18, 18, 18, 232));
    painter.setRenderHint(QPainter::TextAntialiasing, true);

    const MagnifierCoordinateInfo coord = session->magnifierCoordinates();
    qreal top = zoomH + 4.0;
    painter.setFont(valueFont_);
    if (opt.content & MagnifierContent::Coordinates) {
        painter.setPen(QColor(coord.isRelative ? QStringLiteral("#6ae459") : QStringLiteral("#ffffff")));
        painter.drawText(QRectF(4.0, top, panelW - 8.0, 20.0), Qt::AlignCenter, formatMagnifierCoordinateText(coord.displayPoint));
        top += 24.0;
    }
    if (!opt.colorFormat.isEmpty()) {
        const QColor c = patch.pixelColor(patch.width() / 2, patch.height() / 2);
        const QString text = session->magnifierColorText(c);
        const qreal textW = std::min(panelW - 30.0, valueMetrics_.horizontalAdvance(text));
        const qreal startX = std::max(6.0, (panelW - (22.0 + textW)) * 0.5);
        painter.setPen(QPen(Qt::white, 1.0));
        painter.setBrush(c);
        painter.drawRect(static_cast<int>(std::lround(startX)), static_cast<int>(std::lround(top)), 15, 15);
        painter.setBrush(Qt::NoBrush);
        painter.drawText(QRectF(startX + 22.0, top - 2.0, std::max(10.0, panelW - startX - 26.0), 20.0), Qt::AlignVCenter | Qt::AlignLeft, text);
        top += 21.0;
    }
    painter.setFont(hintFont_);
    painter.setPen(QColor(QStringLiteral("#ebebeb")));
    const QStringList hints = magnifierShortcutHints(opt, coord.relativeAvailable);
    for (int i = 0; i < hints.size(); ++i) {
        painter.drawText(QRectF(4.0, top + i * 20.0, panelW - 8.0, 19.0), Qt::AlignCenter, hints[i]);
    }
}

}  // namespace swooframe::ui
