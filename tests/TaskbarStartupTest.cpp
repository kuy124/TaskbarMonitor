#include "Config.h"
#include "Renderer.h"
#include "SettingsWindow.h"
#include "TaskbarSync.h"
#include "Theme.h"
#include <cassert>
#include <initializer_list>

extern HWND g_hWnd;
LRESULT CALLBACK WndProc(HWND, UINT, WPARAM, LPARAM);

int main() {
    // A separate desktop lets Explorer start late without touching the user's shell.
    HDESK original = GetThreadDesktop(GetCurrentThreadId());
    wchar_t name[64];
    swprintf_s(name, L"TaskbarStartupTest-%lu", GetCurrentProcessId());
    HDESK desktop = CreateDesktopW(name, NULL, NULL, 0, GENERIC_ALL, NULL);
    assert(desktop && SetThreadDesktop(desktop));

    HINSTANCE instance = GetModuleHandleW(NULL);
    WNDCLASSW wc = {};
    wc.lpfnWndProc = DefWindowProcW;
    wc.hInstance = instance;
    wc.lpszClassName = L"Shell_TrayWnd";
    assert(RegisterClassW(&wc));

    SetDefaults();
    g_curWidth = 160;
    wc.lpszClassName = L"MonitorTest";
    assert(RegisterClassW(&wc));
    HWND monitor = CreateWindowExW(WS_EX_LAYERED | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
        wc.lpszClassName, L"Monitor", WS_POPUP, 0, 0, g_curWidth, g_monitorHeight,
        NULL, NULL, instance, NULL);
    assert(monitor);
    // Exercise production paint and input handling without starting the sensor sampler.
    g_hWnd = monitor;
    auto originalProc = SetWindowLongPtrW(monitor, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(WndProc));
    assert(originalProc);
    UpdateThemeColors();
    SyncWithTaskbar(monitor);
    assert(!IsWindowVisible(monitor));

    MONITORINFO info = {sizeof(info)};
    assert(GetMonitorInfoW(MonitorFromPoint({0, 0}, MONITOR_DEFAULTTOPRIMARY), &info));
    HWND taskbar = CreateWindowExW(WS_EX_TOOLWINDOW, L"Shell_TrayWnd", L"Taskbar",
        WS_POPUP, info.rcMonitor.left, info.rcMonitor.bottom - 48,
        info.rcMonitor.right - info.rcMonitor.left, 48,
        NULL, NULL, instance, NULL);
    assert(taskbar);
    wc.lpszClassName = L"Shell_SecondaryTrayWnd";
    assert(RegisterClassW(&wc));
    HWND second = CreateWindowW(wc.lpszClassName, L"Second", WS_POPUP | WS_VISIBLE,
        0, 0, 500, 48, NULL, NULL, instance, NULL);
    assert(second && SelectedTaskbar() == taskbar);
    MONITORINFOEXW display{};
    display.cbSize = sizeof(display);
    assert(GetMonitorInfoW(MonitorFromWindow(second, MONITOR_DEFAULTTONEAREST), &display));
    wcscpy_s(g_config.display, display.szDevice);
    assert(SelectedTaskbar() == second);
    DestroyWindow(second);
    assert(SelectedTaskbar() == taskbar);
    g_config.display[0] = 0;
    TickTaskbarPlacement(monitor);
    assert(!IsWindowVisible(monitor));

    ShowWindow(taskbar, SW_SHOWNOACTIVATE);
    TickTaskbarPlacement(monitor);
    assert(IsAttachedToTaskbar(monitor, taskbar));
    assert(IsWindowVisible(monitor));
    // Auto-hide keeps the child attached but should not draw a frame on every tick.
    assert(MoveWindow(taskbar, info.rcMonitor.left, info.rcMonitor.bottom - 2,
                      info.rcMonitor.right - info.rcMonitor.left, 48, FALSE));
    TickTaskbarPlacement(monitor);
    assert(ValidateRect(monitor, nullptr));
    SendMessageW(monitor, WM_TIMER, TIMER_ROTATE, 0);
    assert(!GetUpdateRect(monitor, nullptr, FALSE));
    assert(MoveWindow(taskbar, info.rcMonitor.left, info.rcMonitor.bottom - 48,
                      info.rcMonitor.right - info.rcMonitor.left, 48, FALSE));
    TickTaskbarPlacement(monitor);
    assert(GetUpdateRect(monitor, nullptr, FALSE));
    assert(ValidateRect(monitor, nullptr));
    SendMessageW(monitor, WM_TIMER, TIMER_ROTATE, 0);
    assert(GetUpdateRect(monitor, nullptr, FALSE));
    g_config.hotkeysEnabled = true;
    SendMessageW(monitor, WM_HOTKEY, HOTKEY_TOGGLE_OVERLAY, MAKELPARAM(MOD_CONTROL | MOD_ALT, 'M'));
    TickTaskbarPlacement(monitor);
    assert(!IsWindowVisible(monitor));
    SendMessageW(monitor, WM_HOTKEY, HOTKEY_TOGGLE_OVERLAY, MAKELPARAM(MOD_CONTROL | MOD_ALT, 'M'));
    assert(IsWindowVisible(monitor));
    g_config.hotkeysEnabled = false;
    assert(SetWindowPos(monitor, NULL, 0, 0, 40, g_monitorHeight,
                        SWP_NOZORDER | SWP_NOACTIVATE));
    InvalidateRect(monitor, NULL, FALSE);
    assert(UpdateWindow(monitor));
    POINT gap = {1, 1};
    assert(ClientToScreen(monitor, &gap));
    assert(WindowFromPoint(gap) == monitor);
    assert(g_curWidth > 40);
    RECT viewport;
    GetClientRect(monitor,&viewport);
    POINT reading{};
    for (; reading.y < viewport.bottom; ++reading.y) {
        for (reading.x=0; reading.x<viewport.right; ++reading.x) if (ReadingAt(reading) >= 0) break;
        if (reading.x < viewport.right) break;
    }
    assert(ReadingAt(reading) >= 0);
    SendMessageW(monitor,WM_MOUSEHOVER,0,MAKELPARAM(reading.x,reading.y));
    HWND tooltip = FindWindowW(TOOLTIPS_CLASSW,nullptr);
    assert(tooltip && IsWindowVisible(tooltip));
    SendMessageW(monitor,WM_MOUSELEAVE,0,0);
    assert(!IsWindowVisible(tooltip));
    LPARAM point = MAKELPARAM(gap.x, gap.y);
    SendMessageW(monitor, WM_MOUSEHWHEEL, MAKEWPARAM(MK_CONTROL, 120), point);
    assert(!ScrollOverlayActive());
    LONG_PTR exStyle = GetWindowLongPtrW(monitor, GWL_EXSTYLE);
    g_config.clickThrough = true;
    SetWindowLongPtrW(monitor, GWL_EXSTYLE, exStyle | WS_EX_TRANSPARENT);
    assert(WindowFromPoint(gap) == taskbar);
    assert(!ScrollOverlayActive());
    g_config.clickThrough = false;
    SetWindowLongPtrW(monitor, GWL_EXSTYLE, exStyle);
    BYTE keys[256];
    assert(GetKeyboardState(keys));
    const BYTE control = keys[VK_CONTROL];
    keys[VK_CONTROL] = 0x80;
    assert(SetKeyboardState(keys));
    SendMessageW(monitor, WM_POINTERWHEEL, MAKEWPARAM(1, 120), point);
    assert(!ScrollOverlayActive());
    keys[VK_CONTROL] = 0;
    assert(SetKeyboardState(keys));
    auto resetScroll = [&] {
        assert(SetWindowPos(monitor, NULL, 0, 0, g_curWidth, g_monitorHeight, SWP_NOZORDER | SWP_NOACTIVATE));
        assert(UpdateWindow(monitor) && !ScrollOverlayActive());
        assert(SetWindowPos(monitor, NULL, 0, 0, 40, g_monitorHeight, SWP_NOZORDER | SWP_NOACTIVATE));
        InvalidateRect(monitor, NULL, FALSE);
        assert(UpdateWindow(monitor));
    };
    const auto originalEdge = g_taskbarEdge;
    for (auto edge : {TaskbarEdge::Bottom, TaskbarEdge::Top}) {
        g_taskbarEdge = edge;
        for (UINT message : {WM_MOUSEWHEEL, WM_POINTERWHEEL}) {
            // At the left edge, only wheel-down can reveal more readings.
            WORD flags = message == WM_POINTERWHEEL ? 1 : 0;
            SendMessageW(monitor, message, MAKEWPARAM(flags, WHEEL_DELTA), point);
            assert(!ScrollOverlayActive());
            SendMessageW(monitor, message, MAKEWPARAM(flags, -WHEEL_DELTA), point);
            assert(ScrollOverlayActive());
            resetScroll();
        }
    }
    g_taskbarEdge = originalEdge;
    SendMessageW(monitor, WM_POINTERHWHEEL, MAKEWPARAM(8, 120), point);
    assert(ScrollOverlayActive());
    keys[VK_CONTROL] = control;
    assert(SetKeyboardState(keys));
    resetScroll();
    SendMessageW(monitor, WM_MOUSEHWHEEL, MAKEWPARAM(0, 3), point);
    assert(ScrollOverlayActive());

    // Empty content must pass hits through, including with a solid theme.
    g_config = {};
    UpdateThemeColors();
    InvalidateRect(monitor, NULL, FALSE);
    assert(UpdateWindow(monitor));
    assert(!ScrollOverlayActive() && !ScrollOverlay(1));
    assert(WindowFromPoint(gap) == taskbar);

    // A lost layered surface must repaint after attachment without saving settings.
    SetWindowLongPtrW(monitor, GWL_EXSTYLE, exStyle & ~WS_EX_LAYERED);
    SetWindowLongPtrW(monitor, GWL_EXSTYLE, exStyle);
    TickTaskbarPlacement(monitor);
    assert(GetUpdateRect(monitor, NULL, FALSE) && UpdateWindow(monitor));
    assert(WindowFromPoint(gap) == taskbar);
    assert(IsWindowVisible(monitor));
    SetWindowLongPtrW(monitor, GWLP_WNDPROC, originalProc);
    g_curWidth = 160;

    // An open preview must follow the new taskbar geometry even in manual mode.
    g_config.rowMode = ROW_ONE;
    g_hSettingsWnd = CreateWindowW(L"STATIC", L"", WS_POPUP | WS_VISIBLE, 0, 0, 80, 80, NULL, NULL, instance, NULL);
    assert(g_hSettingsWnd && ValidateRect(g_hSettingsWnd, NULL));
    assert(MoveWindow(taskbar, info.rcMonitor.left, info.rcMonitor.top, 640, 28, TRUE));
    TickTaskbarPlacement(monitor);
    assert(g_monitorHeight == 28 && g_availableLength == 640 && g_taskbarEdge == TaskbarEdge::Top);
    assert(GetUpdateRect(g_hSettingsWnd, NULL, FALSE));
    RECT bounds;
    assert(GetWindowRect(monitor, &bounds) && bounds.top == info.rcMonitor.top && bounds.bottom == bounds.top + 28);

    // Move the same Explorer window between edges while Settings is open.
    const RECT screen = info.rcMonitor;
    g_config.offsetX = 17;
    for (int x : {int(screen.left), int(screen.right - 56)}) {
        assert(ValidateRect(g_hSettingsWnd, NULL));
        assert(MoveWindow(taskbar, x, screen.top, 56, 720, TRUE));
        TickTaskbarPlacement(monitor);
        assert(IsWindowVisible(monitor) && IsAttachedToTaskbar(monitor, taskbar));
        assert(g_taskbarEdge == (x == screen.left ? TaskbarEdge::Left : TaskbarEdge::Right));
        assert(g_availableLength == 720);
        assert(GetUpdateRect(g_hSettingsWnd, NULL, FALSE));
        assert(GetWindowRect(monitor, &bounds) && bounds.left == x && bounds.right == x + 56);
        assert(bounds.top == screen.top + 17 && bounds.bottom == bounds.top + 160);
        // Auto-hide leaves only the reveal strip on screen. The child follows Explorer.
        int hidden = x + (x == screen.left ? -54 : 54);
        assert(MoveWindow(taskbar, hidden, screen.top, 56, 720, TRUE));
        TickTaskbarPlacement(monitor);
        assert(GetWindowRect(monitor, &bounds) && bounds.left == hidden && bounds.right == hidden + 56);
        assert(MoveWindow(taskbar, x, screen.top, 56, 720, TRUE));
    }
    g_config.alignment = ALIGN_CENTER;
    TickTaskbarPlacement(monitor);
    assert(GetWindowRect(monitor, &bounds) && bounds.top == screen.top + 297);
    g_config.alignment = ALIGN_RIGHT;
    TickTaskbarPlacement(monitor);
    assert(GetWindowRect(monitor, &bounds) && bounds.bottom == screen.top + 720 - 17);

    // Native task buttons and the tray occupy the ends of the vertical band.
    auto addChild = [&](const wchar_t* cls, int y, int height) {
        wc.lpszClassName = cls;
        assert(RegisterClassW(&wc));
        HWND child = CreateWindowW(cls, L"", WS_CHILD | WS_VISIBLE, 0, y, 56, height, taskbar, NULL, instance, NULL);
        assert(child);
        return child;
    };
    auto apps = addChild(L"MSTaskSwWClass", 0, 220);
    auto tray = addChild(L"TrayNotifyWnd", 600, 120);
    // A changed gap must reach the window even without the periodic placement timer.
    auto waitForGap = [&](int gap) {
        const auto start = GetTickCount64();
        while (g_availableLength != gap) {
            MSG message;
            while (PeekMessageW(&message, NULL, 0, 0, PM_REMOVE)) {
                if (message.hwnd == monitor && message.message == WM_TASKBAR_SYNC) TickTaskbarPlacement(monitor);
                else DispatchMessageW(&message);
            }
            assert(GetTickCount64() - start < 5000);
            if (g_availableLength != gap) MsgWaitForMultipleObjects(0, NULL, FALSE, 100, QS_ALLINPUT);
        }
    };
    waitForGap(364);
    assert(GetWindowRect(monitor, &bounds) && bounds.bottom == screen.top + 600 - 17);
    g_config.alignment = ALIGN_LEFT;
    TickTaskbarPlacement(monitor);
    assert(GetWindowRect(monitor, &bounds) && bounds.top == screen.top + 228);
    // Give up the usual 8 px margins before covering an app or the tray.
    assert(MoveWindow(apps, 0, 0, 56, 436, TRUE));
    waitForGap(148);
    assert(GetWindowRect(monitor, &bounds) && bounds.top >= screen.top + 436 && bounds.bottom <= screen.top + 600);
    // A short gap is the viewport even when the readings need scrolling.
    assert(MoveWindow(apps, 0, 0, 56, 460, TRUE));
    waitForGap(124);
    assert(GetWindowRect(monitor, &bounds) && bounds.top == screen.top + 468 && bounds.bottom == screen.top + 592);
    assert(MoveWindow(apps, 0, 0, 56, 140, TRUE));
    waitForGap(444);
    assert(GetWindowRect(monitor, &bounds) && bounds.top == screen.top + 148);
    // Oversized readings stay inside the largest clear gap.
    g_monitorHeight = 650;
    TickTaskbarPlacement(monitor);
    assert(GetWindowRect(monitor, &bounds) && bounds.top == screen.top + 148 && bounds.bottom == screen.top + 592);
    assert(g_monitorHeight == 650);
    assert(MoveWindow(apps, 0, 0, 56, 220, TRUE));
    waitForGap(364);
    assert(GetWindowRect(monitor, &bounds) && bounds.top == screen.top + 228 && bounds.bottom == screen.top + 592);
    g_monitorHeight = 160;
    DestroyWindow(tray);
    DestroyWindow(apps);
    g_config.alignment = ALIGN_RIGHT;

    assert(MoveWindow(taskbar, screen.left, screen.top, 640, 40, TRUE));
    TickTaskbarPlacement(monitor);
    assert(GetWindowRect(monitor, &bounds) && bounds.top == screen.top && bounds.bottom == screen.top + 40);
    assert(bounds.right == screen.left + 640 - 17 && bounds.left == bounds.right - 160);
    assert(g_config.rowMode == ROW_ONE);
    assert(MoveWindow(taskbar, screen.left, screen.top, 128, 40, TRUE));
    TickTaskbarPlacement(monitor);
    assert(GetWindowRect(monitor, &bounds) && bounds.left >= screen.left && bounds.right <= screen.left + 128);
    assert(MoveWindow(taskbar, screen.left, screen.top, 640, 40, TRUE));
    TickTaskbarPlacement(monitor);

    HWND horizontalApps = CreateWindowW(L"MSTaskSwWClass", L"", WS_CHILD | WS_VISIBLE,
        0, 0, 500, 40, taskbar, NULL, instance, NULL);
    HWND horizontalTray = CreateWindowW(L"TrayNotifyWnd", L"", WS_CHILD | WS_VISIBLE,
        560, 0, 80, 40, taskbar, NULL, instance, NULL);
    assert(horizontalApps && horizontalTray);
    waitForGap(44);
    assert(GetWindowRect(monitor, &bounds) && bounds.left == screen.left + 508 && bounds.right == screen.left + 552);
    // Let the layout snapshot expire while auto-hidden. The first frame back must still fit the gap.
    assert(MoveWindow(taskbar, screen.left, screen.top - 38, 640, 40, FALSE));
    TickTaskbarPlacement(monitor);
    Sleep(2100);
    TickTaskbarPlacement(monitor);
    assert(g_availableLength == 44);
    assert(MoveWindow(taskbar, screen.left, screen.top, 640, 40, FALSE));
    TickTaskbarPlacement(monitor);
    assert(GetWindowRect(monitor, &bounds) && bounds.left == screen.left + 508 && bounds.right == screen.left + 552);
    assert(MoveWindow(horizontalApps, 0, 0, 400, 40, TRUE));
    waitForGap(144);
    assert(GetWindowRect(monitor, &bounds) && bounds.left == screen.left + 408 && bounds.right == screen.left + 552);
    DestroyWindow(horizontalTray);
    DestroyWindow(horizontalApps);
    DestroyWindow(g_hSettingsWnd);

    CleanupTaskbarHooks();
    ShutdownTaskbarHooks();
    SetWindowLongPtrW(monitor,GWLP_WNDPROC,reinterpret_cast<LONG_PTR>(WndProc));
    DestroyWindow(monitor);
    assert(!IsWindow(tooltip));
    DestroyWindow(taskbar);
    assert(SetThreadDesktop(original));
    assert(CloseDesktop(desktop));
}
