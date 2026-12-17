#include "annotation_internal.hpp"
#include "swooframe/annotation_eraser.hpp"

#include <limits>

#include "swooframe/contracts/core_factories.hpp"

namespace swooframe::core {
namespace {

using namespace annotations;

class AnnotationDocument final : public IAnnotationEngine {
public:
    std::unique_ptr<IAnnotationEngine> createEmptyDocument() const override {
        return std::make_unique<AnnotationDocument>();
    }

    std::span<const AnnotationPrimitive> primitives() const override { return items_; }

    const AnnotationPrimitive* findById(uint64_t id) const override {
        const auto it = find(id);
        return it == items_.end() ? nullptr : &*it;
    }

    uint64_t addPrimitive(const AnnotationPrimitive& primitive) override {
        auto item = primitive;
        if (item.id != 0) {
            if (findById(item.id)) return 0;
            if (item.id >= nextId_ && item.id < std::numeric_limits<uint64_t>::max())
                nextId_ = item.id + 1;
        } else {
            while (nextId_ == 0 || findById(nextId_)) ++nextId_;
            item.id = nextId_++;
        }
        if (item.kind == AnnotationKind::SerialNumber && item.serialNumber < 0) {
            int serial = 1;
            for (const auto& other : items_) {
                if (other.kind == AnnotationKind::SerialNumber && other.serialNumber >= serial)
                    serial = other.serialNumber == INT32_MAX ? INT32_MAX : other.serialNumber + 1;
            }
            item.serialNumber = serial;
        }
        const auto id = item.id;
        history_.insert(items_, std::move(item));
        return id;
    }

    bool updatePrimitive(uint64_t id, const AnnotationPrimitive& primitive) override {
        const auto it = find(id);
        if (it == items_.end()) return false;
        auto item = primitive;
        item.id = id;
        if (*it != item) history_.replace(items_, static_cast<std::size_t>(it - items_.begin()), std::move(item));
        return true;
    }

    bool removePrimitive(uint64_t id, bool renumberSerials) override {
        const auto it = find(id);
        if (it == items_.end()) return false;
        const auto index = static_cast<std::size_t>(it - items_.begin());
        if (renumberSerials && it->kind == AnnotationKind::SerialNumber) history_.eraseSerial(items_, index);
        else history_.erase(items_, index);
        return true;
    }

    std::vector<AnnotationPrimitive> eraseAt(
        std::span<const AnnotationPrimitive> items, PixelPoint point, int32_t radius, bool renumberSerials) const override {
        return eraseAnnotationsAt(items, point, radius, renumberSerials,
            [](const AnnotationPrimitive& item, PixelPoint position, int tolerance) {
                return hitPrimitive(item, position, tolerance).hit();
            });
    }

    bool commitErase(std::span<const AnnotationPrimitive> expected, std::vector<AnnotationPrimitive> items) override {
        if (!std::ranges::equal(items_, expected) || items_ == items) return false;
        history_.replaceAll(items_, std::move(items));
        return true;
    }

    void clear() override {
        if (!items_.empty()) history_.clear(items_);
    }

    bool discardTransientSinglePointStroke(int32_t maxSpanPx) override {
        if (items_.empty() || maxSpanPx < 0) return false;
        const auto& item = items_.back();
        if (!brushKind(item.kind) || item.points.empty()) return false;
        const auto start = item.points.front();
        // Mouse jitter from a single click can produce several copies of the same point.
        const auto limit = static_cast<double>(maxSpanPx);
        if (item.points.size() > 2 || std::any_of(item.points.begin(), item.points.end(), [&](PixelPoint point) {
                return std::hypot(double(point.x) - start.x, double(point.y) - start.y) > limit;
            })) return false;
        return history_.discardLastInsertion(items_);
    }

    bool canUndo() const noexcept override { return history_.canUndo(); }
    bool canRedo() const noexcept override { return history_.canRedo(); }
    bool undo() override { return history_.undo(items_); }
    bool redo() override { return history_.redo(items_); }

    HitTestResult hitTest(PixelPoint point, int32_t tolerance, std::optional<AnnotationKind> kind) const override {
        for (auto it = items_.rbegin(); it != items_.rend(); ++it) {
            if (!it->visible || (kind && it->kind != *kind)) continue;
            if (auto hit = hitPrimitive(*it, point, std::max(0, tolerance)); hit.hit()) return hit;
        }
        return {};
    }

    std::optional<uint64_t> probeEndpointContinuation(PixelPoint point, AnnotationKind kind,
                                                       int32_t tolerance) const override {
        const auto latest = std::find_if(items_.rbegin(), items_.rend(), [](const auto& item) { return item.visible; });
        if (latest == items_.rend() || latest->kind != kind || !nearContinuation(*latest, point, std::max(0, tolerance)))
            return {};
        return latest->id;
    }

    ImageBuffer rasterize(const ImageBuffer& base) const override { return render(items_, base); }
    ImageBuffer rasterizePrimitive(const ImageBuffer& base, const AnnotationPrimitive& item) const override {
        return render(std::span(&item, 1), base);
    }
    std::optional<AnnotationLayer> rasterizeOverlay(const AnnotationPrimitive& item, PixelRect viewport) const override {
        return renderOverlay(item, viewport);
    }
    ImageBuffer rasterizeItems(const ImageBuffer& base, std::span<const AnnotationPrimitive> items) const override {
        return render(items, base);
    }
    ImageBuffer prepareMosaicBackdrop(const ImageBuffer& source, AnnotationKind kind, int32_t strength) const override {
        if (source.empty()) return {};
        const QImage image(source.data(), source.width(), source.height(), source.stride(), QImage::Format_RGBA8888);
        const auto backdrop = prepareMosaicImage(image, kind, strength);
        return ImageBuffer::fromRaw(backdrop.constBits(), backdrop.width(), backdrop.height(), backdrop.bytesPerLine());
    }
    std::optional<AnnotationLayer> rasterizeBackdropEffect(
        const AnnotationPrimitive& item, const ImageBuffer& sample, PixelRect viewport) const override {
        if (auto lens = renderLensOverlay(item, sample, viewport)) return lens;
        return renderMosaicOverlay(item, sample, viewport);
    }
    bool supportsSmartErase() const noexcept override {
#ifdef SWOOFRAME_WITH_OPENCV
        return true;
#else
        return false;
#endif
    }

private:
    History::Items::const_iterator find(uint64_t id) const {
        return std::find_if(items_.begin(), items_.end(), [id](const auto& item) { return item.id == id; });
    }

    History::Items items_;
    History history_;
    uint64_t nextId_ = 1;
};

}  // namespace

std::unique_ptr<contracts::IAnnotationEngine> createAnnotationEngine() {
    return std::make_unique<AnnotationDocument>();
}

}  // namespace swooframe::core
