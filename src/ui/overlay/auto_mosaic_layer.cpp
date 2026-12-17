#include "auto_mosaic_layer.hpp"

#include <algorithm>
#include <tuple>

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFontMetricsF>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLockFile>
#include <QPainter>
#include <QSaveFile>

#include "swooframe/contracts/i_annotation_engine.hpp"
#include "swooframe/contracts/i_settings_store.hpp"
#include "ui/foundation/ocr_application_language.hpp"
#include "ui/foundation/theme_manager.hpp"

namespace swooframe::ui {
namespace {

using namespace contracts;

QString preferencePath(const ISettingsStore* store) {
    if (!store) return {};
    const auto path = store->storagePolicy().dataDirectory / "auto_mosaic_state.json";
    const auto filename = QString::fromStdWString(path.wstring());
    if (!store->isStoragePathAllowed(path, true) || QFileInfo(filename).isSymLink()) return {};
    return filename;
}

QJsonObject readOptions(const QString& path) {
    QFile file(path);
    if (path.isEmpty() || !file.open(QIODevice::ReadOnly) || file.size() > 8192) return {};
    return QJsonDocument::fromJson(file.read(8193)).object();
}

const AnnotationPrimitive* group(const IAnnotationEngine& engine) {
    const auto items = engine.primitives();
    const auto found = std::ranges::find_if(items, [](const auto& item) { return !item.mosaicRegions.empty(); });
    return found == items.end() ? nullptr : &*found;
}

bool applyRegions(std::vector<PixelRect> regions, const AutomaticMosaicStyle& style, IAnnotationEngine& engine) {
    const auto* existing = group(engine);
    if (regions.empty()) return existing && engine.removePrimitive(existing->id);
    AnnotationPrimitive primitive;
    primitive.kind = style.kind;
    primitive.style.effectStrength = style.kind == AnnotationKind::GaussianBlur ? style.blurStrength : style.pixelateStrength;
    primitive.bounds = PixelRect::unionOf(regions).value_or(PixelRect{});
    primitive.mosaicRegions = std::move(regions);
    if (existing) {
        primitive.id = existing->id;
        return *existing != primitive && engine.updatePrimitive(existing->id, primitive);
    }
    return engine.addPrimitive(primitive) != 0;
}

std::span<const PixelRect> masked(const IAnnotationEngine& engine) {
    if (const auto* current = group(engine)) return current->mosaicRegions;
    return {};
}

}  // namespace

AutomaticMosaicStyle AutoMosaicLayer::bind(IOcrEngine* ocr, ISettingsStore* store) {
    ocr_ = ocr;
    store_ = store;
    reset();
    AutomaticMosaicStyle style;
    const auto options = readOptions(preferencePath(store_));
    const auto mode = options.value("mode").toString();
    if (mode == QStringLiteral("blur")) style.kind = AnnotationKind::GaussianBlur;
    else if (mode == QStringLiteral("smart_erase")) style.kind = AnnotationKind::SmartErase;
    style.pixelateStrength = std::clamp(options.value("pixelate_strength").toInt(14), 2, 28);
    style.blurStrength = std::clamp(options.value("blur_strength").toInt(18), 3, 50);
    style.syncSameText = options.value("sync_enabled").toBool(true);
    return style;
}

void AutoMosaicLayer::save(const AutomaticMosaicStyle& style) const {
    const auto path = preferencePath(store_);
    if (path.isEmpty() || !QDir().mkpath(QFileInfo(path).absolutePath())) return;
    auto lockPath = QFileInfo(path).filesystemFilePath();
    lockPath += ".lock";
    if (!store_->isStoragePathAllowed(lockPath, true) || QFileInfo(lockPath).isSymLink()) return;
    QLockFile lock(QString::fromStdWString(lockPath.wstring()));
    if (!lock.tryLock(1000)) return;
    auto options = readOptions(path);
    options["mode"] = style.kind == AnnotationKind::GaussianBlur ? QStringLiteral("blur") :
                      style.kind == AnnotationKind::SmartErase ? QStringLiteral("smart_erase") : QStringLiteral("pixelate");
    options["pixelate_strength"] = style.pixelateStrength;
    options["blur_strength"] = style.blurStrength;
    options["sync_enabled"] = style.syncSameText;
    const auto json = QJsonDocument(options).toJson();
    if (json.size() > 8192) return;
    QSaveFile file(path);
    file.setDirectWriteFallback(false);
    if (file.open(QIODevice::WriteOnly) && file.write(json) == json.size()) file.commit();
}

void AutoMosaicLayer::reset() {
    imageKey_ = 0;
    hovered_.reset();
    candidates_.clear();
}

bool AutoMosaicLayer::prepare(const QImage& source, PixelPoint cropOffset, const SettingsData& settings,
                              const AutomaticMosaicStyle& style, IAnnotationEngine& engine) {
    if (!ocr_ || source.isNull() || imageKey_ == source.cacheKey()) return false;
    imageKey_ = source.cacheKey();
    hovered_.reset();
    const auto rgba = source.convertToFormat(QImage::Format_RGBA8888);
    const auto pixels = ImageBuffer::fromRaw(rgba.constBits(), rgba.width(), rgba.height(), rgba.bytesPerLine());
    OcrOptions options;
    options.language = settings.ocr_language;
    options.applicationLanguage = ocrApplicationLanguage(settings.app_language);
    options.mergeParagraphs = false;
    const auto result = ocr_->recognize(pixels, options);
    candidates_ = makeAutoMosaicCandidates(result, {0, 0, rgba.width(), rgba.height()});
    for (auto& candidate : candidates_) {
        candidate.bounds.x += cropOffset.x;
        candidate.bounds.y += cropOffset.y;
    }
    if (!settings.auto_process_privacy_mosaic || group(engine)) return false;
    std::vector<PixelRect> initial;
    for (const auto& candidate : candidates_) if (candidate.privacy) initial.push_back(candidate.bounds);
    return applyRegions(std::move(initial), style, engine);
}

bool AutoMosaicLayer::updateStyle(const AutomaticMosaicStyle& style, IAnnotationEngine& engine) {
    const auto regions = masked(engine);
    return !regions.empty() && applyRegions({regions.begin(), regions.end()}, style, engine);
}

std::optional<std::size_t> AutoMosaicLayer::hit(PixelPoint point) const {
    std::optional<std::size_t> index;
    const auto rank = [](const AutoMosaicCandidate& item) {
        return std::tuple(!item.privacy, int64_t(item.bounds.width) * item.bounds.height);
    };
    for (std::size_t i = 0; i < candidates_.size(); ++i) {
        if (!candidates_[i].bounds.contains(point)) continue;
        if (!index || rank(candidates_[i]) < rank(candidates_[*index])) index = i;
    }
    return index;
}

bool AutoMosaicLayer::toggle(PixelPoint point, const AutomaticMosaicStyle& style, IAnnotationEngine& engine) {
    const auto current = hit(point);
    if (!current) return false;
    const auto& selected = candidates_[*current];
    const auto regions = masked(engine);
    std::vector<PixelRect> next(regions.begin(), regions.end());
    const bool add = std::ranges::find(next, selected.bounds) == next.end();
    for (const auto& candidate : candidates_) {
        if (&candidate != &selected && (!style.syncSameText || selected.group.isEmpty() || selected.group != candidate.group))
            continue;
        if (!add) std::erase(next, candidate.bounds);
        else if (std::ranges::find(next, candidate.bounds) == next.end()) next.push_back(candidate.bounds);
    }
    return applyRegions(std::move(next), style, engine);
}

bool AutoMosaicLayer::hover(PixelPoint point) {
    const auto next = hit(point);
    if (next == hovered_) return false;
    hovered_ = next;
    return true;
}

void AutoMosaicLayer::paint(QPainter& painter, PixelPoint origin, int32_t cropTop, const IAnnotationEngine& engine) const {
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.translate(origin.x, origin.y);
    const auto regions = masked(engine);
    for (std::size_t i = 0; i < candidates_.size(); ++i) {
        const auto& item = candidates_[i];
        const auto rect = item.bounds;
        const bool underCursor = hovered_ == i;
        const bool applied = std::ranges::find(regions, rect) != regions.end();
        QColor color(item.privacy ? QStringLiteral("#f97316") : QStringLiteral("#1677ff"));
        painter.setPen(QPen(color, underCursor ? 1.8 : 1.2, applied || underCursor ? Qt::SolidLine : Qt::DashLine));
        color.setAlpha(42);
        painter.setBrush(underCursor ? QBrush(color) : QBrush(Qt::NoBrush));
        painter.drawRoundedRect(QRectF(rect.x, rect.y, rect.width, rect.height), 2.5, 2.5);
    }
    if (hovered_) {
        const auto& rect = candidates_[*hovered_].bounds;
        constexpr auto tooltipText = "点击添加/移除马赛克";
        const auto text = QString::fromUtf8(tooltipText);
        const auto font = labelFont(9.0);
        const QFontMetricsF metrics(font);
        const auto height = std::max(20.0, metrics.height() + 6.0);
        const auto y = rect.y - cropTop >= height + 4 ? rect.y - height - 4 : rect.bottom() + 4;
        const QRectF tip(rect.x, y, metrics.horizontalAdvance(text) + 14, height);
        painter.setPen(Qt::NoPen);
        painter.setBrush(QColor(24, 24, 27, 216));
        painter.drawRoundedRect(tip, 4, 4);
        painter.setFont(font);
        painter.setPen(Qt::white);
        painter.drawText(tip, Qt::AlignCenter, text);
    }
    painter.restore();
}

}  // namespace swooframe::ui
