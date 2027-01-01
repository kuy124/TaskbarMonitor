#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cwchar>
#include <optional>
#include <vector>

struct OccupiedSpan {
    int start, end;
    bool operator==(const OccupiedSpan& other) const { return start == other.start && end == other.end; }
};

struct TaskbarGap {
    int start, length;
};

inline int TaskbarScrollOffset(int current, int delta, int contentLength, int viewportLength) {
    return std::clamp(current + delta, 0, std::max(0, contentLength - viewportLength));
}

class SmoothScrollPosition {
public:
    bool ScrollBy(int delta, int contentLength, int viewportLength) {
        const int maximum = std::max(0, contentLength - viewportLength);
        const int next = static_cast<int>(std::clamp<long long>(
            static_cast<long long>(target) + delta, 0, maximum));
        bool changed = next != target;
        target = next;
        return changed;
    }

    bool Advance(unsigned elapsedMs) {
        const double distance = target - position;
        if (std::abs(distance) < 0.5) {
            position = target;
            return false;
        }
        // 45 ms time constant: a 16 ms frame covers ~30 % of the remaining
        // distance, so a single touchpad tick is visible within two frames
        // instead of creeping, while a full notch still settles in ~330 ms.
        position += distance * (1.0 - std::exp(-static_cast<double>(std::min(elapsedMs, 100u)) / 45.0));
        if (std::abs(target - position) < 0.5) position = target;
        return true;
    }

    void Clamp(int contentLength, int viewportLength) {
        const int maximum = std::max(0, contentLength - viewportLength);
        target = std::clamp(target, 0, maximum);
        position = std::clamp(position, 0.0, static_cast<double>(maximum));
    }

    int Offset() const { return static_cast<int>(std::lround(position)); }
    int Target() const { return target; }
    double Position() const { return position; }
    bool Animating() const { return std::abs(target - position) >= 0.5; }

private:
    double position = 0;
    int target = 0;
};

inline int ScrollbarThumbLength(int trackLength, int viewportLength, int contentLength, int minimum) {
    if (trackLength <= 0 || contentLength <= 0) return 0;
    if (viewportLength >= contentLength) return trackLength;
    const long long proportional = static_cast<long long>(trackLength) * std::max(0, viewportLength) / contentLength;
    return std::min(trackLength, std::max(minimum, static_cast<int>(proportional)));
}

inline int ScrollbarThumbOffset(int trackLength, int thumbLength, int offset, int maximumOffset) {
    const int travel = std::max(0, trackLength - thumbLength);
    if (!travel || maximumOffset <= 0) return 0;
    return static_cast<int>(static_cast<long long>(travel) * std::clamp(offset, 0, maximumOffset) /
                            maximumOffset);
}

inline int ScrollIndicatorOpacity(unsigned long long now, unsigned long long lastScroll,
                                  unsigned holdMs, unsigned fadeMs) {
    const unsigned long long fadeStart = lastScroll + holdMs;
    if (now <= fadeStart) return 255;
    if (!fadeMs || now - fadeStart >= fadeMs) return 0;
    return static_cast<int>((fadeMs - (now - fadeStart)) * 255 / fadeMs);
}

struct PlacementRect {
    int left, top, right, bottom;
};

class WheelDeltaAccumulator {
public:
    int Consume(int wheelDelta, bool invert) {
        if (!wheelDelta) return 0;
        if (invert) wheelDelta = -wheelDelta;
        // Starting the other way round discards the unfinished remainder,
        // otherwise a quick reversal has to push through sub-pixel friction.
        if ((remainder > 0) != (wheelDelta > 0)) remainder = 0;
        remainder += wheelDelta;
        // Legacy wheels report 120 per notch, touchpads report 1 to 30. A notch
        // still moves 40 pixels; every touchpad unit moves one, so a gesture is
        // continuous instead of stepping every three ticks.
        const int step = std::abs(wheelDelta) >= 120 ? 3 : 1;
        const int pixels = remainder / step;
        remainder -= pixels * step;
        return pixels;
    }

private:
    int remainder = 0;
};

enum class TaskbarEdge { Bottom, Top, Left, Right };

inline bool IsSideTaskbar(TaskbarEdge edge) {
    return edge == TaskbarEdge::Left || edge == TaskbarEdge::Right;
}

// The taskbar client is always local to Explorer, even on a negative-origin display.
inline std::optional<OccupiedSpan> TaskbarSpan(PlacementRect rect, int width, int height) {
    rect.left = std::max(0, rect.left);
    rect.top = std::max(0, rect.top);
    rect.right = std::min(width, rect.right);
    rect.bottom = std::min(height, rect.bottom);
    if (rect.left >= rect.right || rect.top >= rect.bottom) return std::nullopt;
    return height > width ? OccupiedSpan{rect.top, rect.bottom} : OccupiedSpan{rect.left, rect.right};
}

// Only reuse a snapshot while its taskbar geometry still matches. A failed
// accessibility read is not evidence that the last measured gap disappeared.
struct TaskbarLayoutSnapshot {
    std::vector<OccupiedSpan> spans;
    int width = 0, height = 0, trayStart = 0;
    unsigned long long measuredAt = 0;
    bool valid = false;
    TaskbarEdge edge = TaskbarEdge::Bottom;

    bool CanReuse(int w, int h, unsigned long long now, TaskbarEdge current = TaskbarEdge::Bottom) const {
        return valid && width == w && height == h && edge == current &&
               now >= measuredAt && now - measuredAt <= 2000;
    }
};

inline bool IsTaskbarBackgroundClass(const wchar_t* cls) {
    return std::wcscmp(cls, L"Windows.UI.Composition.DesktopWindowContentBridge") == 0 ||
           std::wcscmp(cls, L"Windows.UI.Core.CoreWindow") == 0 ||
           std::wcscmp(cls, L"Windows.UI.Input.InputSite.WindowClass") == 0;
}

inline TaskbarEdge DetectTaskbarEdge(const PlacementRect& taskbar, const PlacementRect& monitor) {
    if (taskbar.right - taskbar.left >= taskbar.bottom - taskbar.top) {
        return taskbar.top + taskbar.bottom >= monitor.top + monitor.bottom
            ? TaskbarEdge::Bottom : TaskbarEdge::Top;
    }
    return taskbar.left + taskbar.right >= monitor.left + monitor.right
        ? TaskbarEdge::Right : TaskbarEdge::Left;
}

inline bool IsTaskbarFullyOpen(const PlacementRect& taskbar,
                               const PlacementRect& monitor, TaskbarEdge edge) {
    if (taskbar.left >= taskbar.right || taskbar.top >= taskbar.bottom) return false;
    switch (edge) {
    case TaskbarEdge::Bottom: return std::abs(taskbar.bottom - monitor.bottom) <= 2;
    case TaskbarEdge::Top: return std::abs(taskbar.top - monitor.top) <= 2;
    case TaskbarEdge::Left: return std::abs(taskbar.left - monitor.left) <= 2;
    case TaskbarEdge::Right: return std::abs(taskbar.right - monitor.right) <= 2;
    }
    return false;
}

// Measure along the taskbar: x on top/bottom, y on either side.
inline std::optional<int> FindFreeTaskbarPosition(
    int length, int required, int preferred,
    std::vector<OccupiedSpan> occupied, int clearance = 8, TaskbarGap* largestGap = nullptr) {
    if (largestGap) *largestGap = {};
    if (required <= 0) return std::nullopt;

    for (auto& span : occupied) {
        span.start = std::max(0, span.start - clearance);
        span.end = std::min(length, span.end + clearance);
    }
    occupied.erase(std::remove_if(occupied.begin(), occupied.end(),
        [](const OccupiedSpan& span) { return span.start >= span.end; }), occupied.end());
    std::sort(occupied.begin(), occupied.end(),
        [](const OccupiedSpan& a, const OccupiedSpan& b) { return a.start < b.start; });

    std::optional<int> best;
    int cursor = 0;
    auto tryGap = [&](int start, int end) {
        if (largestGap && end - start > largestGap->length) *largestGap = {start, end - start};
        if (end - start < required) return;
        int candidate = std::clamp(preferred, start, end - required);
        if (!best || std::abs(candidate - preferred) < std::abs(*best - preferred)) {
            best = candidate;
        }
    };
    for (const auto& span : occupied) {
        tryGap(cursor, span.start);
        cursor = std::max(cursor, span.end);
    }
    tryGap(cursor, length);
    return best;
}
