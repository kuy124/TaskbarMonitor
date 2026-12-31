#include "TaskbarPlacement.h"
#include <cassert>

int main() {
    SmoothScrollPosition smooth;
    assert(smooth.ScrollBy(120, 1000, 200));
    assert(smooth.Target() == 120 && smooth.Offset() == 0);
    assert(smooth.Advance(16));
    assert(smooth.Position() > 0 && smooth.Position() < 120);
    assert(smooth.ScrollBy(80, 1000, 200));
    assert(smooth.Target() == 200);
    for (int i = 0; i < 40; ++i) smooth.Advance(16);
    assert(smooth.Offset() == 200 && !smooth.Animating());
    assert(smooth.ScrollBy(1000, 1000, 200));
    assert(smooth.Target() == 800);
    smooth.Clamp(300, 200);
    assert(smooth.Target() == 100 && smooth.Offset() <= 100);
    assert(ScrollbarThumbLength(400, 200, 800, 16) == 100);
    assert(ScrollbarThumbOffset(400, 100, 0, 600) == 0);
    assert(ScrollbarThumbOffset(400, 100, 600, 600) == 300);
    assert(ScrollIndicatorOpacity(1080, 400, 500, 180) == 0);
    assert(ScrollIndicatorOpacity(900, 400, 500, 180) == 255);
    assert(ScrollIndicatorOpacity(1079, 400, 500, 180) == 1);
    assert(ScrollIndicatorOpacity(990, 400, 500, 180) == 127);
    assert(ScrollIndicatorOpacity(700, 400, 500, 180) == 255);
    WheelDeltaAccumulator wheel;
    // A precision touchpad reports one unit per tick; each tick moves a pixel.
    assert(wheel.Consume(1, false) == 1);
    assert(wheel.Consume(1, false) == 1);
    assert(wheel.Consume(1, false) == 1);
    assert(wheel.Consume(120, false) == 40);
    assert(wheel.Consume(-1, true) == 1);
    assert(wheel.Consume(-2, true) == 2);
    assert(wheel.Consume(120, true) == -40);
    // A reversal starts cleanly instead of pushing through the old remainder.
    assert(wheel.Consume(-1, false) == -1);
    assert(TaskbarScrollOffset(0, 40, 900, 300) == 40);
    assert(TaskbarScrollOffset(580, 40, 900, 300) == 600);
    assert(TaskbarScrollOffset(580, 0, 400, 300) == 100);
    assert(TaskbarScrollOffset(100, -140, 900, 300) == 0);
    TaskbarLayoutSnapshot snapshot;
    assert(!snapshot.CanReuse(1920, 60, 100));
    snapshot = {{{0, 100}, {700, 1920}}, 1920, 60, 1600, 100, true};
    assert(snapshot.CanReuse(1920, 60, 200)); // transient UIA failure
    assert(snapshot.CanReuse(1920, 60, 2100));
    assert(!snapshot.CanReuse(1920, 60, 2101)); // bounded stale data
    assert(!snapshot.CanReuse(1280, 60, 200)); // display changed
    assert(!snapshot.CanReuse(1920, 48, 200));
    assert(!snapshot.CanReuse(1920, 60, 99));
    assert(FindFreeTaskbarPosition(snapshot.width, 449, 12, snapshot.spans) == 108);
    // Captured on a 1920 px taskbar: the 449 px monitor fits left of
    // Search and app buttons. The full-width XAML host is a background.
    assert(IsTaskbarBackgroundClass(L"Windows.UI.Composition.DesktopWindowContentBridge"));
    assert(!IsTaskbarBackgroundClass(L"TrayNotifyWnd"));
    std::vector<OccupiedSpan> captured = {
        {683, 1128},  // native ReBar
        {1629, 1920}, // native notification area
        {627, 683},   // UI Automation Start
        {686, 961},   // UI Automation Search
        {963, 1293},  // UI Automation app buttons beyond ReBar
    };
    assert(FindFreeTaskbarPosition(1920, 449, 12, captured) == 12);
    captured.push_back({0, 100}); // widgets take part of the left gap
    assert(FindFreeTaskbarPosition(1920, 449, 12, captured) == 108);

    // Search grows into the preferred left-side position.
    assert(FindFreeTaskbarPosition(1000, 120, 20,
        {{0, 100}, {400, 700}, {850, 1000}}) == 108);
    assert(FindFreeTaskbarPosition(1000, 120, 20,
        {{0, 250}, {400, 700}, {850, 1000}}) == 258);

    // Centered app buttons leave equally close gaps on either side.
    assert(FindFreeTaskbarPosition(1200, 240, 480,
        {{420, 780}, {1050, 1200}}) == 172);

    // A growing notification area pushes the monitor to the remaining gap.
    assert(FindFreeTaskbarPosition(1200, 180, 980,
        {{400, 700}, {1050, 1200}}) == 862);
    assert(FindFreeTaskbarPosition(1200, 180, 980,
        {{400, 700}, {900, 1200}}) == 712);

    // Custom coordinates are a preference, including when occupied.
    assert(FindFreeTaskbarPosition(800, 100, 250, {{200, 400}}) == 92);

    // A full monitor has no in-taskbar position until a gap reopens.
    TaskbarGap room = {};
    assert(!FindFreeTaskbarPosition(500, 660, 0, {{0, 160}, {320, 500}}, 8, &room));
    assert(room.start == 168 && room.length == 144);
    assert(FindFreeTaskbarPosition(500, 95, 0, {{100, 180}, {350, 500}}, 8, &room) == 188);
    assert(room.start == 188 && room.length == 154);
    assert(!FindFreeTaskbarPosition(500, 120, 0, {{0, 500}}, 8, &room) && room.length == 0);
    assert(!FindFreeTaskbarPosition(500, 200, 130, {{0, 160}, {320, 500}}));
    assert(FindFreeTaskbarPosition(500, 200, 130,
        {{0, 90}, {320, 500}}) == 112);
    assert(FindFreeTaskbarPosition(500, 200, 130, {{0, 100}, {316, 500}}) == 108);

    const PlacementRect screen = {0, 0, 1920, 1080};
    const PlacementRect bottom = {0, 1020, 1920, 1080};
    assert(DetectTaskbarEdge(bottom, screen) == TaskbarEdge::Bottom);
    assert(IsTaskbarFullyOpen(bottom, screen, TaskbarEdge::Bottom));
    assert(!IsTaskbarFullyOpen({0, 1078, 1920, 1138}, screen, TaskbarEdge::Bottom));
    assert(!IsTaskbarFullyOpen({0, 1040, 1920, 1100}, screen, TaskbarEdge::Bottom));

    const PlacementRect top = {0, 0, 1920, 60};
    assert(DetectTaskbarEdge(top, screen) == TaskbarEdge::Top);
    assert(IsTaskbarFullyOpen(top, screen, TaskbarEdge::Top));

    const PlacementRect left = {0, 0, 60, 1080};
    const PlacementRect right = {1860, 0, 1920, 1080};
    assert(DetectTaskbarEdge(left, screen) == TaskbarEdge::Left);
    assert(DetectTaskbarEdge(right, screen) == TaskbarEdge::Right);
    assert(!IsTaskbarFullyOpen({0, -58, 1920, 2}, screen, TaskbarEdge::Top));
    assert(!IsTaskbarFullyOpen({-58, 0, 2, 1080}, screen, TaskbarEdge::Left));
    assert(!IsTaskbarFullyOpen({1918, 0, 1978, 1080}, screen, TaskbarEdge::Right));
    const PlacementRect secondary = {-1280, -240, 0, 840};
    assert(DetectTaskbarEdge({-1280, -240, 0, -200}, secondary) == TaskbarEdge::Top);
    assert(DetectTaskbarEdge({-56, -240, 0, 840}, secondary) == TaskbarEdge::Right);
    assert(!snapshot.CanReuse(1920, 60, 200, TaskbarEdge::Top));

    // Native and UI Automation bounds are mapped to the client before projection.
    auto start = TaskbarSpan({-3, -2, 55, 72}, 60, 1080);
    auto apps = TaskbarSpan({4, 420, 56, 770}, 60, 1080);
    auto tray = TaskbarSpan({0, 930, 60, 1100}, 60, 1080);
    assert(start && apps && tray && start->start == 0 && tray->end == 1080);
    assert(!TaskbarSpan({60, 72, 110, 420}, 60, 1080));
    assert(!TaskbarSpan({72, 60, 420, 110}, 1080, 60));
    assert(!TaskbarSpan({2, 72, 2, 420}, 60, 1080));
    assert(FindFreeTaskbarPosition(1080, 120, 930, {*start, *apps, *tray}, 8, &room) == 802);
    assert(room.start == 80 && room.length == 332);
    assert(!FindFreeTaskbarPosition(1080, 333, 0, {*start, *apps, *tray}));
    auto search = TaskbarSpan({120, 4, 320, 32}, 1280, 40);
    assert(search && search->start == 120 && search->end == 320);
}
