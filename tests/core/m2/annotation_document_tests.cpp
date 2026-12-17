#include <gtest/gtest.h>

#include "swooframe/contracts/core_factories.hpp"

namespace {

using namespace swooframe::contracts;
using swooframe::core::createAnnotationEngine;

TEST(AnnotationDocumentTest, EditsPreserveIdentityOrderAndUndoableClear) {
    auto document = createAnnotationEngine();
    AnnotationPrimitive item;
    item.id = 42;
    item.bounds = {0, 0, 10, 10};
    const auto first = document->addPrimitive(item);
    ASSERT_EQ(first, 42u);
    EXPECT_EQ(document->addPrimitive(item), 0u);
    item.id = 0;
    const auto second = document->addPrimitive(item);
    EXPECT_GT(second, first);
    item.id = second;
    item.bounds.x = 80;
    ASSERT_TRUE(document->updatePrimitive(first, item));
    EXPECT_EQ(document->findById(first)->bounds.x, 80);
    ASSERT_TRUE(document->undo());
    EXPECT_EQ(document->findById(first)->bounds.x, 0);
    ASSERT_TRUE(document->redo());
    ASSERT_TRUE(document->removePrimitive(first));
    document->clear();
    EXPECT_TRUE(document->primitives().empty());
    ASSERT_TRUE(document->undo());
    ASSERT_TRUE(document->undo());
    ASSERT_EQ(document->primitives().size(), 2u);
    EXPECT_EQ(document->primitives()[0].id, first);
    EXPECT_EQ(document->primitives()[1].id, second);
    ASSERT_TRUE(document->removePrimitive(second));
    EXPECT_FALSE(document->canRedo());
}

TEST(AnnotationDocumentTest, DeletingSerialCanRenumberTheDocumentInOneEdit) {
    auto document = createAnnotationEngine();
    AnnotationPrimitive serial;
    serial.kind = AnnotationKind::SerialNumber;
    serial.serialNumber = 5;
    const auto earlierItem = document->addPrimitive(serial);
    AnnotationPrimitive rectangle;
    const auto unaffected = document->addPrimitive(rectangle);
    serial.serialNumber = 2;
    const auto remove = document->addPrimitive(serial);
    serial.serialNumber = 3;
    const auto laterItem = document->addPrimitive(serial);

    ASSERT_TRUE(document->removePrimitive(remove, true));
    EXPECT_FALSE(document->findById(remove));
    EXPECT_EQ(document->findById(earlierItem)->serialNumber, 4);
    EXPECT_EQ(document->findById(laterItem)->serialNumber, 2);
    EXPECT_EQ(document->primitives()[1].id, unaffected);
    ASSERT_TRUE(document->undo());
    EXPECT_EQ(document->findById(remove)->serialNumber, 2);
    EXPECT_EQ(document->findById(earlierItem)->serialNumber, 5);
    EXPECT_EQ(document->findById(laterItem)->serialNumber, 3);
    ASSERT_TRUE(document->redo());
    EXPECT_EQ(document->findById(laterItem)->serialNumber, 2);
    ASSERT_TRUE(document->removePrimitive(laterItem));
    EXPECT_EQ(document->findById(earlierItem)->serialNumber, 4);
}

TEST(AnnotationDocumentTest, TransientStrokeNeverBecomesRedoable) {
    auto document = createAnnotationEngine();
    AnnotationPrimitive rect;
    rect.bounds = {10, 10, 2, 2};
    const auto first = document->addPrimitive(rect);
    EXPECT_FALSE(document->discardTransientSinglePointStroke());
    AnnotationPrimitive stroke;
    stroke.kind = AnnotationKind::Brush;
    stroke.bounds = {20, 20, 30, 30}; // A thick brush can have a large painted footprint.
    stroke.points = {{20, 20}, {21, 20}};
    const auto dot = document->addPrimitive(stroke);
    stroke.points.back().x = 22;
    ASSERT_TRUE(document->updatePrimitive(dot, stroke));
    ASSERT_TRUE(document->discardTransientSinglePointStroke());
    EXPECT_EQ(document->findById(dot), nullptr);
    EXPECT_FALSE(document->canRedo());
    ASSERT_TRUE(document->undo());
    EXPECT_EQ(document->findById(first), nullptr);
    ASSERT_TRUE(document->redo());
    EXPECT_EQ(document->primitives().size(), 1u);
    stroke.points.push_back({40, 40});
    document->addPrimitive(stroke);
    EXPECT_FALSE(document->discardTransientSinglePointStroke());
}

TEST(AnnotationDocumentTest, MapsAllEightBoxHandlesAndOnlyContinuesAtEdge) {
    auto document = createAnnotationEngine();
    AnnotationPrimitive item;
    item.bounds = {10, 20, 50, 40};
    const auto id = document->addPrimitive(item);
    const std::pair<PixelPoint, HandleRole> checks[]{
        {{10, 20}, HandleRole::TopLeft}, {{35, 20}, HandleRole::Top}, {{60, 20}, HandleRole::TopRight},
        {{60, 40}, HandleRole::Right}, {{60, 60}, HandleRole::BottomRight}, {{35, 60}, HandleRole::Bottom},
        {{10, 60}, HandleRole::BottomLeft}, {{10, 40}, HandleRole::Left},
    };
    for (const auto& [point, role] : checks) {
        const auto hit = document->hitTest(point, 2);
        EXPECT_EQ(hit.primitiveId, id);
        EXPECT_EQ(hit.handle, role);
    }
    EXPECT_EQ(document->probeEndpointContinuation({20, 20}, AnnotationKind::Rectangle, 2), id);
    EXPECT_FALSE(document->probeEndpointContinuation({35, 40}, AnnotationKind::Rectangle, 2));
    EXPECT_FALSE(document->hitTest({35, 40}, 2).hit());
    item.style.filled = true;
    ASSERT_TRUE(document->updatePrimitive(id, item));
    EXPECT_EQ(document->hitTest({35, 40}, 2).handle, HandleRole::Body);
}

TEST(AnnotationDocumentTest, VertexRolesMatchTheEditedPrimitive) {
    auto document = createAnnotationEngine();
    AnnotationPrimitive item;
    item.kind = AnnotationKind::Polyline;
    item.points = {{5, 10}, {20, 45}, {80, 60}};
    const auto line = document->addPrimitive(item);
    const auto vertex = document->hitTest({20, 45}, 0);
    EXPECT_EQ(vertex.primitiveId, line);
    EXPECT_EQ(vertex.handle, HandleRole::PolylineVertex);
    EXPECT_EQ(vertex.vertexIndex, 1);
    EXPECT_FALSE(vertex.canContinueFromEndpoint);
    EXPECT_EQ(document->probeEndpointContinuation({80, 60}, item.kind, 0), line);

    AnnotationPrimitive arrow;
    arrow.kind = AnnotationKind::Arrow;
    arrow.points = {{8, 8}, {90, 8}};
    arrow.curveControl = PixelPoint{40, 30};
    const auto arrowId = document->addPrimitive(arrow);
    EXPECT_EQ(document->hitTest({90, 8}, 0).handle, HandleRole::EndVertex);
    const auto control = document->hitTest({40, 30}, 0);
    EXPECT_EQ(control.primitiveId, arrowId);
    EXPECT_EQ(control.handle, HandleRole::CurveControl);
    EXPECT_FALSE(document->probeEndpointContinuation({80, 60}, AnnotationKind::Polyline, 0));

    AnnotationPrimitive serial;
    serial.kind = AnnotationKind::SerialNumber;
    serial.bounds = {15, 50, 20, 20};
    serial.leaderTarget = PixelPoint{70, 70};
    serial.serialNumber = -1;
    const auto badge = document->addPrimitive(serial);
    EXPECT_EQ(document->findById(badge)->serialNumber, 1);
    const auto second = document->addPrimitive(serial);
    EXPECT_EQ(document->findById(second)->serialNumber, 2);
    EXPECT_EQ(document->hitTest({70, 70}, 0).handle, HandleRole::SerialArrowTip);
}

}  // namespace
