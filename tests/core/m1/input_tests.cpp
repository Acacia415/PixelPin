#include <gtest/gtest.h>

#include "../../../src/core/input/drag_sequence.hpp"
#include "../../../src/core/input/hotkey_chord.hpp"
#include "pixelpin/contracts/core_factories.hpp"

namespace {

using namespace pixelpin::contracts;
using namespace pixelpin::core::input;

TEST(InputTest, PixPinDefaultPunctuationAndPrintKeys) {
    ASSERT_TRUE(parseHotkey("Ctrl+`"));
    EXPECT_EQ(parseHotkey("Alt+`")->key, 0xc0u);
    EXPECT_EQ(parseHotkey("Print")->key, 0x2cu);
    EXPECT_EQ(parseHotkey("Meta+Shift+S")->modifiers, 12u);
    EXPECT_FALSE(parseHotkey("Esc"));
    ASSERT_TRUE(parseHotkey("Z"));
    EXPECT_EQ(parseHotkey("Z")->modifiers, 0u);
    EXPECT_EQ(parseHotkey("7")->key, 0x37u);
    EXPECT_FALSE(parseHotkey("F12"));
}

TEST(InputTest, ConflictingAndReservedHotkeysAreReported) {
    auto manager = pixelpin::core::createGlobalInputManager();
    manager->setGlobalShortcutsEnabled(false);
    const HotkeyBinding bindings[]{
        {GlobalActionId::Capture, "Control+Shift+A"},
        {GlobalActionId::PinClipboard, " shift + ctrl + a "},
        {GlobalActionId::OcrCapture, "F12"},
        {GlobalActionId::SaveCapture, "Escape"},
        {GlobalActionId::EditCapture, "F3", false},
    };
    EXPECT_EQ(manager->registerHotkeys(bindings), (std::vector{
        GlobalActionId::PinClipboard, GlobalActionId::OcrCapture, GlobalActionId::SaveCapture}));
    const auto key = parseHotkey("Ctrl+Alt+Del");
    ASSERT_TRUE(key);
    EXPECT_EQ(key->key, 0x2eu);
    EXPECT_EQ(key->modifiers, 3u);
}

TEST(InputTest, WinDragEmitsOneStartThenMoveAndReleaseAtPhysicalCoordinates) {
    DragSequence drag;
    drag.press(GlobalActionId::Capture, winModifier | 0x80, {-400, 20});
    EXPECT_FALSE(drag.move({-397, 20}));
    const auto start = drag.move({-394, 20});
    ASSERT_TRUE(start);
    EXPECT_EQ(start->phase, MouseGesturePhase::Started);
    EXPECT_EQ(start->startPoint, (PixelPoint{-400, 20}));
    EXPECT_TRUE(start->suppressStartMenu);
    EXPECT_FALSE(drag.move({-394, 20}));
    const auto move = drag.move({-360, 40});
    ASSERT_TRUE(move);
    EXPECT_EQ(move->phase, MouseGesturePhase::Dragging);
    const auto end = drag.release({-330, 45});
    ASSERT_TRUE(end);
    EXPECT_EQ(end->phase, MouseGesturePhase::Completed);
    EXPECT_EQ(end->currentPoint, (PixelPoint{-330, 45}));
    EXPECT_FALSE(drag.shouldReplayClick());
}

TEST(InputTest, CancelledDragCannotCompleteAndShortClickCanReplay) {
    DragSequence drag;
    drag.press(GlobalActionId::Capture, winModifier | 0x80, {0, 0});
    ASSERT_TRUE(drag.move({10, 0}));
    const auto cancel = drag.cancel();
    ASSERT_TRUE(cancel);
    EXPECT_EQ(cancel->phase, MouseGesturePhase::Cancelled);
    EXPECT_FALSE(drag.cancel());
    EXPECT_FALSE(drag.release({10, 0}));
    EXPECT_FALSE(drag.shouldReplayClick());

    drag.press(GlobalActionId::Capture, winModifier | 0x80, {0, 0});
    EXPECT_FALSE(drag.move({4, 4}));
    EXPECT_FALSE(drag.release({4, 4}));
    EXPECT_TRUE(drag.shouldReplayClick());
}

}  // namespace
