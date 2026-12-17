#pragma once

#include <cstdint>
#include <memory>
#include <optional>
#include <span>

#include "swooframe/contracts/annotation_types.hpp"
#include "swooframe/contracts/image_buffer.hpp"

namespace swooframe::contracts {

struct AnnotationLayer {
    PixelRect bounds;
    ImageBuffer pixels;
};

class IAnnotationEngine {
public:
    virtual ~IAnnotationEngine() = default;
    [[nodiscard]] virtual std::unique_ptr<IAnnotationEngine> createEmptyDocument() const = 0;

    [[nodiscard]] virtual std::span<const AnnotationPrimitive> primitives() const = 0;
    [[nodiscard]] virtual const AnnotationPrimitive* findById(uint64_t id) const = 0;

    virtual uint64_t addPrimitive(const AnnotationPrimitive& primitive) = 0;
    virtual bool updatePrimitive(uint64_t id, const AnnotationPrimitive& updated) = 0;
    virtual bool removePrimitive(uint64_t id, bool renumberSerials = false) = 0;
    virtual void clear() = 0;
    [[nodiscard]] virtual std::vector<AnnotationPrimitive> eraseAt(
        std::span<const AnnotationPrimitive> items, PixelPoint point, int32_t radius, bool renumberSerials) const = 0;
    virtual bool commitErase(std::span<const AnnotationPrimitive> expected, std::vector<AnnotationPrimitive> items) = 0;

    // Removes accidental single-click dot created immediately prior to a double-click copy gesture.
    virtual bool discardTransientSinglePointStroke(int32_t maxSpanPx = 3) = 0;

    [[nodiscard]] virtual bool canUndo() const noexcept = 0;
    [[nodiscard]] virtual bool canRedo() const noexcept = 0;
    virtual bool undo() = 0;
    virtual bool redo() = 0;

    [[nodiscard]] virtual HitTestResult hitTest(
        PixelPoint canvasPoint, int32_t tolerancePx = 6, std::optional<AnnotationKind> kind = {}) const = 0;

    [[nodiscard]] virtual std::optional<uint64_t> probeEndpointContinuation(
        PixelPoint canvasPoint, AnnotationKind toolKind, int32_t tolerancePx = 8) const = 0;

    [[nodiscard]] virtual ImageBuffer rasterize(const ImageBuffer& baseImage) const = 0;
    [[nodiscard]] virtual ImageBuffer rasterizePrimitive(const ImageBuffer& baseImage, const AnnotationPrimitive&) const {
        return baseImage;
    }
    // An empty optional leaves canvas-dependent effects and fake rendering to the caller.
    [[nodiscard]] virtual std::optional<AnnotationLayer> rasterizeOverlay(
        const AnnotationPrimitive&, PixelRect) const { return {}; }
    [[nodiscard]] virtual ImageBuffer rasterizeItems(const ImageBuffer& base, std::span<const AnnotationPrimitive>) const { return base; }
    [[nodiscard]] virtual ImageBuffer prepareMosaicBackdrop(const ImageBuffer&, AnnotationKind, int32_t) const { return {}; }
    [[nodiscard]] virtual std::optional<AnnotationLayer> rasterizeBackdropEffect(
        const AnnotationPrimitive&, const ImageBuffer&, PixelRect) const { return {}; }
    [[nodiscard]] virtual bool supportsSmartErase() const noexcept { return false; }
};

}  // namespace swooframe::contracts
