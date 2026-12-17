#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

#include "swooframe/annotation_eraser.hpp"
#include "swooframe/contracts/i_annotation_engine.hpp"

namespace swooframe::fakes {

class FakeAnnotationEngine final : public contracts::IAnnotationEngine {
public:
    std::unique_ptr<contracts::IAnnotationEngine> createEmptyDocument() const override {
        return std::make_unique<FakeAnnotationEngine>();
    }

    [[nodiscard]] std::span<const contracts::AnnotationPrimitive> primitives() const override {
        return items_;
    }

    [[nodiscard]] const contracts::AnnotationPrimitive* findById(uint64_t id) const override {
        for (const auto& item : items_) {
            if (item.id == id) {
                return &item;
            }
        }
        return nullptr;
    }

    uint64_t addPrimitive(const contracts::AnnotationPrimitive& primitive) override {
        pushUndoSnapshot();
        contracts::AnnotationPrimitive copy = primitive;
        copy.id = (copy.id == 0) ? nextId_++ : copy.id;
        nextId_ = std::max(nextId_, copy.id + 1);
        items_.push_back(copy);
        return copy.id;
    }

    bool updatePrimitive(uint64_t id, const contracts::AnnotationPrimitive& updated) override {
        for (auto& item : items_) {
            if (item.id == id) {
                pushUndoSnapshot();
                item = updated;
                item.id = id;
                return true;
            }
        }
        return false;
    }

    bool removePrimitive(uint64_t id, bool renumberSerials = false) override {
        const auto it = std::find_if(items_.begin(), items_.end(), [id](const auto& p) { return p.id == id; });
        if (it == items_.end()) {
            return false;
        }
        pushUndoSnapshot();
        const auto number = it->serialNumber;
        const bool renumber = renumberSerials && it->kind == contracts::AnnotationKind::SerialNumber;
        items_.erase(it);
        if (renumber) {
            for (auto& item : items_)
                if (item.kind == contracts::AnnotationKind::SerialNumber && item.serialNumber > number) --item.serialNumber;
        }
        return true;
    }

    std::vector<contracts::AnnotationPrimitive> eraseAt(
        std::span<const contracts::AnnotationPrimitive> items, contracts::PixelPoint point, int32_t radius,
        bool renumberSerials) const override {
        return eraseAnnotationsAt(items, point, radius, renumberSerials,
            [](const auto& item, auto position, int tolerance) {
                return containsPaddedAnnotationRegion(item.bounds, position, tolerance);
            });
    }

    bool commitErase(std::span<const contracts::AnnotationPrimitive> expected,
                     std::vector<contracts::AnnotationPrimitive> items) override {
        if (!std::ranges::equal(items_, expected) || items_ == items) return false;
        pushUndoSnapshot();
        items_ = std::move(items);
        return true;
    }

    void clear() override {
        if (!items_.empty()) {
            pushUndoSnapshot();
            items_.clear();
        }
    }

    bool discardTransientSinglePointStroke(int32_t maxSpanPx = 3) override {
        if (items_.empty()) {
            return false;
        }
        const auto& last = items_.back();
        if (last.bounds.width <= maxSpanPx && last.bounds.height <= maxSpanPx && last.points.size() <= 2) {
            items_.pop_back();
            if (!undoStack_.empty()) {
                undoStack_.pop_back();
            }
            return true;
        }
        return false;
    }

    [[nodiscard]] bool canUndo() const noexcept override { return !undoStack_.empty(); }
    [[nodiscard]] bool canRedo() const noexcept override { return !redoStack_.empty(); }

    bool undo() override {
        if (undoStack_.empty()) {
            return false;
        }
        redoStack_.push_back(items_);
        items_ = std::move(undoStack_.back());
        undoStack_.pop_back();
        return true;
    }

    bool redo() override {
        if (redoStack_.empty()) {
            return false;
        }
        undoStack_.push_back(items_);
        items_ = std::move(redoStack_.back());
        redoStack_.pop_back();
        return true;
    }

    [[nodiscard]] contracts::HitTestResult hitTest(
        contracts::PixelPoint pt, int32_t tol = 6, std::optional<contracts::AnnotationKind> kind = {}) const override {
        for (auto it = items_.rbegin(); it != items_.rend(); ++it) {
            if (!it->visible || (kind && it->kind != *kind)) continue;
            if (it->kind == contracts::AnnotationKind::Arrow && it->points.size() >= 2) {
                const auto a = it->points.front(), b = it->points.back();
                const auto midpoint = it->curveControl.value_or(contracts::PixelPoint{
                    int32_t((int64_t(a.x) + b.x) / 2), int32_t((int64_t(a.y) + b.y) / 2)});
                if (std::hypot(double(pt.x) - midpoint.x, double(pt.y) - midpoint.y) <= tol)
                    return {it->id, contracts::HandleRole::CurveControl};
            }
            const auto& r = it->bounds;
            if (!r.isValid()) {
                continue;
            }
            if (std::abs(pt.x - r.x) <= tol && std::abs(pt.y - r.y) <= tol) {
                return {it->id, contracts::HandleRole::TopLeft, -1, false};
            }
            if (std::abs(pt.x - r.right()) <= tol && std::abs(pt.y - r.bottom()) <= tol) {
                return {it->id, contracts::HandleRole::BottomRight, -1, false};
            }
            if (r.contains(pt)) {
                return {it->id, contracts::HandleRole::Body, -1, false};
            }
        }
        return {};
    }

    [[nodiscard]] std::optional<uint64_t> probeEndpointContinuation(
        contracts::PixelPoint pt, contracts::AnnotationKind kind, int32_t tol = 8) const override {
        if (items_.empty() || items_.back().kind != kind || items_.back().points.empty()) {
            return std::nullopt;
        }
        const auto endPt = items_.back().points.back();
        if (std::abs(pt.x - endPt.x) <= tol && std::abs(pt.y - endPt.y) <= tol) {
            return items_.back().id;
        }
        return std::nullopt;
    }

    [[nodiscard]] contracts::ImageBuffer rasterize(const contracts::ImageBuffer& baseImage) const override {
        return rasterizeItems(baseImage, items_);
    }

    [[nodiscard]] contracts::ImageBuffer rasterizeItems(
        const contracts::ImageBuffer& baseImage,
        std::span<const contracts::AnnotationPrimitive> items) const override {
        contracts::ImageBuffer out = baseImage;
        if (out.empty()) {
            return out;
        }
        for (const auto& item : items) {
            if (!item.visible || !item.bounds.isValid()) {
                continue;
            }
            const auto clipped = contracts::PixelRect{0, 0, out.width(), out.height()}.intersection(item.bounds);
            if (!clipped.has_value()) {
                continue;
            }
            for (int32_t x = clipped->x; x < clipped->right(); ++x) {
                uint8_t* top = out.rowPtr(clipped->y) + x * 4;
                uint8_t* bot = out.rowPtr(clipped->bottom() - 1) + x * 4;
                top[0] = bot[0] = item.style.strokeColor.r;
                top[1] = bot[1] = item.style.strokeColor.g;
                top[2] = bot[2] = item.style.strokeColor.b;
                top[3] = bot[3] = item.style.strokeColor.a;
            }
        }
        return out;
    }

private:
    void pushUndoSnapshot() {
        undoStack_.push_back(items_);
        redoStack_.clear();
    }

    uint64_t nextId_ = 1;
    std::vector<contracts::AnnotationPrimitive> items_;
    std::vector<std::vector<contracts::AnnotationPrimitive>> undoStack_;
    std::vector<std::vector<contracts::AnnotationPrimitive>> redoStack_;
};

}  // namespace swooframe::fakes
