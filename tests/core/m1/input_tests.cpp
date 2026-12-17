#include <gtest/gtest.h>

#include "../../../src/core/input/drag_sequence.hpp"
#include "../../../src/core/input/hotkey_chord.hpp"
#include "../../../src/core/input/process_exclusions.hpp"
#include "swooframe/contracts/core_factories.hpp"

namespace {

using namespace swooframe::contracts;
using namespace swooframe::core::input;

TEST(InputTest, SwooframeDefaultPunctuationAndPrintKeys) {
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
    auto manager = swooframe::core::createGlobalInputManager();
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

TEST(InputTest, ProcessExclusionKeepsWhitelistedActionsWithoutFlapping) {
    struct TestBinding {
        GlobalActionId action;
        HotkeyChord chord;
    };
    EXPECT_EQ(normalizeExclusionProcess(QStringLiteral("  \"C:\\Program Files\\Autodesk\\ACAD.EXE\" ")),
              QStringLiteral("acad"));

    ProcessExclusionMatcher matcher;
    const ShortcutExclusionRule rules[]{
        {"acad.exe", {GlobalActionId::Capture}},
        {"ACAD", {GlobalActionId::ToggleShortcuts}},
        {"photoshop.exe", {}},
    };
    matcher.setRules(rules);
    EXPECT_FALSE(matcher.empty());

    const auto excelState = matcher.evaluate(QStringLiteral("C:\\Office\\EXCEL.EXE"));
    EXPECT_FALSE(excelState.excluded);
    EXPECT_TRUE(excelState.allows(GlobalActionId::Capture));
    EXPECT_TRUE(excelState.allows(GlobalActionId::PinClipboard));

    const auto cadState = matcher.evaluate(QStringLiteral("acad.exe"));
    EXPECT_TRUE(cadState.excluded);
    EXPECT_TRUE(cadState.allows(GlobalActionId::Capture));
    EXPECT_TRUE(cadState.allows(GlobalActionId::ToggleShortcuts));
    EXPECT_FALSE(cadState.allows(GlobalActionId::PinClipboard));

    const auto psState = matcher.evaluate(QStringLiteral("Photoshop.exe"));
    EXPECT_TRUE(psState.excluded);
    EXPECT_FALSE(psState.allows(GlobalActionId::Capture));

    const std::vector<TestBinding> desired{
        {GlobalActionId::Capture, *parseHotkey("F1")},
        {GlobalActionId::PinClipboard, *parseHotkey("F3")},
        {GlobalActionId::TranslateCapture, *parseHotkey("Ctrl+Alt+T")},
    };
    std::map<int, TestBinding> current{
        {1, desired[0]},
        {2, desired[1]},
        {3, desired[2]},
    };

    // Excel -> AutoCAD: F1 (id=1) stays registered without unregister/re-register flap; F3 & Translate unregister
    const auto toCad = planHotkeyRegistrations(desired, current, true, false, cadState);
    EXPECT_EQ(toCad.unregisterIds, (std::vector<int>{2, 3}));
    EXPECT_TRUE(toCad.registerBindings.empty());
    for (int id : toCad.unregisterIds) current.erase(id);
    EXPECT_EQ(current.size(), 1u);
    EXPECT_EQ(current.at(1).action, GlobalActionId::Capture);

    // AutoCAD -> Excel: F1 stays untouched; only F3 & Translate re-register
    const auto toExcel = planHotkeyRegistrations(desired, current, true, false, excelState);
    EXPECT_TRUE(toExcel.unregisterIds.empty());
    ASSERT_EQ(toExcel.registerBindings.size(), 2u);
    EXPECT_EQ(toExcel.registerBindings[0].action, GlobalActionId::PinClipboard);
    EXPECT_EQ(toExcel.registerBindings[1].action, GlobalActionId::TranslateCapture);

    // Fullscreen game DND unregisters even whitelisted actions
    const auto gamePlan = planHotkeyRegistrations(desired, current, true, true, cadState);
    EXPECT_EQ(gamePlan.unregisterIds, (std::vector<int>{1}));
    EXPECT_TRUE(gamePlan.registerBindings.empty());
}

}  // namespace
