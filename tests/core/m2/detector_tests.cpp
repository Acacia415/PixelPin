#include <gtest/gtest.h>

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QProcess>
#include <QThread>

#include "../../../src/core/detector/detector_internal.hpp"
#include "../../../src/core/windows/physical_dpi_context.hpp"
#include "swooframe/contracts/core_factories.hpp"

namespace {

using namespace swooframe::contracts;
using swooframe::core::createElementDetector;
using swooframe::core::detector::makeHitStack;

TEST(DetectorTest, GroupsPointHitsByClippedParentAndSkipsDuplicates) {
    const ElementHit window{{-230, 0, 200, 160}, "Window", "", "Window", 42};
    const ElementHit levels[]{
        {{-180, 15, 45, 38}, "Button", "", "Button"},
        {{-179, 14, 60, 50}, "Container", "", "Pane"},
        {{-179, 14, 60, 50}, "Duplicate", "", "Pane"},
        {{-25, 100, 8, 8}, "Outside", "", "Pane"}
    };
    auto stack = makeHitStack(window, levels, {-160, 30});
    ASSERT_EQ(stack.hierarchy.size(), 3u);
    EXPECT_EQ(stack.active()->title, "Button");
    EXPECT_EQ(stack.active()->bounds, (PixelRect{-179, 15, 44, 38}));
    EXPECT_EQ(stack.active()->depth, 2);
    EXPECT_EQ(stack.active()->nativeWindowId, 42u);
    ++stack.activeIndex;
    EXPECT_EQ(stack.active()->depth, 1);
    ++stack.activeIndex;
    EXPECT_EQ(*stack.active(), window);
    EXPECT_TRUE(makeHitStack(window, levels, {-30, 30}).empty());
}

TEST(DetectorTest, DisabledAndCancelledQueriesReturnEmpty) {
    auto detector = createElementDetector();
    detector->warmUpSnapshot(ElementDetectionLevel::Disabled);
    EXPECT_TRUE(detector->probeAt({0, 0}, ElementDetectionLevel::Disabled).empty());
    std::stop_source stop;
    stop.request_stop();
    EXPECT_TRUE(detector->probeAt({0, 0}, ElementDetectionLevel::UiAutomationSubControls, stop.get_token()).empty());
    detector->clearSnapshot();
}

#ifdef _WIN32
class FixtureProcess : public QProcess {
public:
    ~FixtureProcess() override {
        if (state() == NotRunning) return;
        terminate();
        if (!waitForFinished(400)) {
            kill();
            waitForFinished(1000);
        }
    }
};

TEST(DetectorTest, NativeWindowAndButtonAreDistinctWheelLevels) {
    FixtureProcess fixture;
    fixture.start(QCoreApplication::applicationFilePath(), {"--detector-fixture"});
    ASSERT_TRUE(fixture.waitForStarted(2000));
    ASSERT_TRUE(fixture.waitForReadyRead(2000)) << fixture.errorString().toStdString();
    const auto coordinates = fixture.readLine().simplified().split(' ');
    ASSERT_EQ(coordinates.size(), 2);
    const PixelPoint point{coordinates[0].toInt(), coordinates[1].toInt()};

    auto detector = createElementDetector();
    detector->warmUpSnapshot(ElementDetectionLevel::UiAutomationSubControls);
    const auto top = detector->probeAt(point, ElementDetectionLevel::TopLevelWindowsOnly);
    ASSERT_EQ(top.hierarchy.size(), 1u);
    EXPECT_EQ(top.active()->title, "Swooframe M2 probe fixture");

    const auto waitForControl = [&] {
        ElementHitStack stack;
        QElapsedTimer timer;
        timer.start();
        do {
            stack = detector->probeAt(point);
            if (stack.hierarchy.size() > 1) break;
            QThread::msleep(20);
        } while (timer.elapsed() < 1600);
        return stack;
    };
    const auto stack = waitForControl();
    ASSERT_GT(stack.hierarchy.size(), 1u);
    EXPECT_EQ(stack.active()->title, "Probe button");
    EXPECT_EQ(stack.hierarchy.back(), *top.active());
    {
        const swooframe::core::PhysicalDpiContext dpiContext;
        const auto module = GetModuleHandleW(nullptr);
        WNDCLASSW windowClass{};
        windowClass.lpfnWndProc = DefWindowProcW;
        windowClass.hInstance = module;
        windowClass.lpszClassName = L"SwooframeM2ProbeOverlay";
        ASSERT_TRUE(RegisterClassW(&windowClass) || GetLastError() == ERROR_CLASS_ALREADY_EXISTS);
        struct Overlay {
            HWND window;
            ~Overlay() { if (window) DestroyWindow(window); }
        } overlay{CreateWindowExW(WS_EX_TOPMOST | WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW,
            windowClass.lpszClassName, L"", WS_POPUP, point.x - 16, point.y - 16, 32, 32,
            nullptr, nullptr, module, nullptr)};
        ASSERT_NE(overlay.window, nullptr);
        ASSERT_TRUE(SetWindowPos(overlay.window, HWND_TOPMOST, 0, 0, 0, 0,
                                 SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW));
        UpdateWindow(overlay.window);
        ASSERT_EQ(WindowFromPoint({point.x, point.y}), overlay.window);
        detector->warmUpSnapshot(ElementDetectionLevel::UiAutomationSubControls);
        const auto covered = waitForControl();
        ASSERT_GT(covered.hierarchy.size(), 1u);
        EXPECT_EQ(covered.active()->title, "Probe button");
        EXPECT_EQ(covered.hierarchy.back(), *top.active());
    }

    fixture.terminate();
    ASSERT_TRUE(fixture.waitForFinished(1000));
    const auto after = detector->probeAt(point, ElementDetectionLevel::TopLevelWindowsOnly);
    EXPECT_TRUE(after.empty() || after.active()->nativeWindowId != top.active()->nativeWindowId);
    detector->clearSnapshot();
}
#endif

}  // namespace
