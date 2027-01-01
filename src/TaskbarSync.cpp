#include "TaskbarSync.h"
#include "Config.h"
#include "SettingsWindow.h"
#include <uiautomation.h>
#include <wrl/client.h>
#include <atomic>
#include <vector>

HWND g_hTaskbar = NULL;
bool g_overlayHidden = false;
TaskbarEdge g_taskbarEdge = TaskbarEdge::Bottom;
int g_availableLength = -1;
static std::atomic<HWND> g_hMainWnd{nullptr};
static HWINEVENTHOOK g_hHookLoc = NULL;
static HWINEVENTHOOK g_hHookShow = NULL;
static HWINEVENTHOOK g_hHookHide = NULL;
static HWINEVENTHOOK g_hHookCreate = NULL;
static DWORD g_hookPid = 0;
static std::atomic<HWND> g_hookTaskbar{nullptr};
static std::atomic<bool> g_syncPending{false};
static UINT g_placementTimerMs = 0;
static bool g_syncing = false;

// Start/Search hides taskbar children from enumeration in its shell-only
// Z-order band. Check the actual ancestry, not enumeration or a parent HWND
// that Explorer could have reused after replacing the taskbar.
bool IsAttachedToTaskbar(HWND hWnd, HWND taskbar) {
    return hWnd && taskbar && IsChild(taskbar, hWnd);
}

// Measuring the taskbar needs UI Automation, which blocks for tens to hundreds
// of milliseconds. On the UI thread that froze the settings window and every
// other window this app owns, so the measurement runs on a worker thread and
// publishes a snapshot that the UI thread only reads.
static SRWLOCK g_layoutLock = SRWLOCK_INIT;
static TaskbarLayoutSnapshot g_layout;
static HANDLE g_scanThread = NULL;
static HANDLE g_scanEvent = NULL;
static std::atomic<bool> g_scanStop{false};
static std::atomic<bool> g_scanPaused{false};

// Worker-thread-only UI Automation state.
static IUIAutomation* g_uia = NULL;
static IUIAutomationElement* g_uiaRoot = NULL;
static HWND g_uiaHost = NULL;

static void RequestScan() {
    if (g_scanEvent) SetEvent(g_scanEvent);
}

static void SetPlacementTimer(HWND hWnd, UINT intervalMs) {
    if (g_placementTimerMs != intervalMs && SetTimer(hWnd, TIMER_PLACEMENT, intervalMs, NULL))
        g_placementTimerMs = intervalMs;
}

static void RequestTaskbarSync() {
    // Out-of-context hooks run on the UI thread. Coalesce Explorer's event bursts
    // without restarting the timer for every event and starving paint messages.
    g_syncPending = true;
    if (HWND window = g_hMainWnd.load()) SetPlacementTimer(window, 100);
}

static PlacementRect Bounds(const RECT& r) {
    return {r.left, r.top, r.right, r.bottom};
}

static bool TaskbarGeometry(HWND taskbar, TaskbarLayoutSnapshot& layout, bool* open = nullptr, bool* collapsed = nullptr) {
    RECT window, client;
    MONITORINFO monitor = {sizeof(monitor)};
    if (!GetWindowRect(taskbar, &window) || !GetClientRect(taskbar, &client) ||
        !GetMonitorInfoW(MonitorFromWindow(taskbar, MONITOR_DEFAULTTONEAREST), &monitor)) return false;
    layout.width = client.right;
    layout.height = client.bottom;
    layout.edge = DetectTaskbarEdge(Bounds(window), Bounds(monitor.rcMonitor));
    if (open) *open = IsTaskbarFullyOpen(Bounds(window), Bounds(monitor.rcMonitor), layout.edge);
    if (collapsed) {
        RECT visible{};
        *collapsed = !IntersectRect(&visible, &window, &monitor.rcMonitor) ||
                     std::min(visible.right - visible.left, visible.bottom - visible.top) <= 2;
    }
    return layout.width > 0 && layout.height > 0 &&
           IsSideTaskbar(layout.edge) == (layout.height > layout.width);
}

static std::optional<OccupiedSpan> ClientSpan(HWND taskbar, RECT rect, const TaskbarLayoutSnapshot& layout) {
    MapWindowPoints(NULL, taskbar, reinterpret_cast<POINT*>(&rect), 2);
    return TaskbarSpan(Bounds(rect), layout.width, layout.height);
}

// --- Worker thread -----------------------------------------------------------
// Everything below runs on the scan worker, never on the UI thread.

static void ReleaseUiaTaskbar() {
    if (g_uiaRoot) { g_uiaRoot->Release(); g_uiaRoot = NULL; }
    g_uiaHost = NULL;
}

// XAML and classic task lists both expose individual buttons through UI Automation.
static bool AddAutomationButtons(HWND taskbar, HWND host, TaskbarLayoutSnapshot& layout) {
    if (!g_uia || !host) return false;
    if (g_uiaHost != host || !g_uiaRoot) {
        ReleaseUiaTaskbar();
        if (FAILED(g_uia->ElementFromHandle(host, &g_uiaRoot)) || !g_uiaRoot) return false;
        g_uiaHost = host;
    }
    VARIANT value = {};
    value.vt = VT_I4;
    value.lVal = UIA_ButtonControlTypeId;
    using Microsoft::WRL::ComPtr;
    ComPtr<IUIAutomationCondition> condition;
    ComPtr<IUIAutomationElementArray> buttons;
    if (FAILED(g_uia->CreatePropertyCondition(UIA_ControlTypePropertyId, value, &condition)))
        return false;
    // Fetch properties with the search to avoid three calls into Explorer per button.
    ComPtr<IUIAutomationCacheRequest> cache;
    const bool cached = SUCCEEDED(g_uia->CreateCacheRequest(&cache)) && cache &&
        SUCCEEDED(cache->AddProperty(UIA_IsOffscreenPropertyId)) &&
        SUCCEEDED(cache->AddProperty(UIA_BoundingRectanglePropertyId)) &&
        SUCCEEDED(cache->AddProperty(UIA_ClassNamePropertyId)) &&
        SUCCEEDED(cache->put_AutomationElementMode(AutomationElementMode_None)) &&
        SUCCEEDED(g_uiaRoot->FindAllBuildCache(TreeScope_Descendants, condition.Get(), cache.Get(), &buttons)) && buttons;
    if (!cached && (FAILED(g_uiaRoot->FindAll(TreeScope_Descendants, condition.Get(), &buttons)) || !buttons)) return false;
    int count = 0;
    if (FAILED(buttons->get_Length(&count))) return false;
    int visibleCount = 0;
    for (int i = 0; i < count; ++i) {
        ComPtr<IUIAutomationElement> button;
        if (FAILED(buttons->GetElement(i, &button)) || !button) return false;
        BOOL offscreen = TRUE;
        if (FAILED(cached ? button->get_CachedIsOffscreen(&offscreen) : button->get_CurrentIsOffscreen(&offscreen))) return false;
        if (offscreen) continue;
        RECT rect = {};
        if (FAILED(cached ? button->get_CachedBoundingRectangle(&rect) : button->get_CurrentBoundingRectangle(&rect))) return false;
        auto span = ClientSpan(taskbar, rect, layout);
        if (!span) continue;
        BSTR className = NULL;
        HRESULT hr = cached ? button->get_CachedClassName(&className) : button->get_CurrentClassName(&className);
        if (SUCCEEDED(hr) && className && wcsncmp(className, L"SystemTray.", 11) == 0)
            layout.trayStart = std::min(layout.trayStart, span->start);
        SysFreeString(className);
        if (FAILED(hr)) return false;
        layout.spans.push_back(*span);
        ++visibleCount;
    }
    return visibleCount > 0;
}

static bool MeasureTaskbar(HWND taskbar, TaskbarLayoutSnapshot& layout) {
    if (!TaskbarGeometry(taskbar, layout)) return false;
    const int length = std::max(layout.width, layout.height);
    layout.trayStart = length;
    HWND bridge = NULL, taskList = NULL;
    std::vector<OccupiedSpan> hosts;
    std::vector<HWND> children;
    EnumChildWindows(taskbar, [](HWND child, LPARAM data) -> BOOL {
        reinterpret_cast<std::vector<HWND>*>(data)->push_back(child);
        return TRUE;
    }, reinterpret_cast<LPARAM>(&children));
    const wchar_t* shellClasses[] = {
        L"ReBarWindow32", L"TrayNotifyWnd", L"Start",
        L"TrayDummySearchControl",
        L"Windows.UI.Composition.DesktopWindowContentBridge"
    };
    for (const wchar_t* cls : shellClasses) {
        HWND child = FindWindowExW(taskbar, NULL, cls, NULL);
        if (child && std::find(children.begin(), children.end(), child) == children.end())
            children.push_back(child);
    }
    for (HWND child : children) {
        HWND mainWnd = g_hMainWnd.load();
        if (child == mainWnd || IsChild(mainWnd, child) ||
            !IsWindowVisible(child)) continue;
        RECT rect = {};
        if (!GetWindowRect(child, &rect)) continue;
        auto span = ClientSpan(taskbar, rect, layout);
        if (!span) continue;
        wchar_t cls[96] = {};
        GetClassNameW(child, cls, _countof(cls));
        if (wcscmp(cls, L"Windows.UI.Composition.DesktopWindowContentBridge") == 0) bridge = child;
        if (IsTaskbarBackgroundClass(cls)) continue;
        if (wcscmp(cls, L"MSTaskListWClass") == 0) taskList = child;
        if (child == taskList || wcscmp(cls, L"ReBarWindow32") == 0 || wcscmp(cls, L"MSTaskSwWClass") == 0) {
            hosts.push_back(*span);
            continue;
        }
        if (wcscmp(cls, L"TrayNotifyWnd") == 0) layout.trayStart = span->start;
        else if (span->end - span->start >= length - 8) return false;
        layout.spans.push_back(*span);
    }
    bool measured = AddAutomationButtons(taskbar, bridge ? bridge : taskList, layout);
    if (!measured) ReleaseUiaTaskbar();
    // The classic ReBar extends through empty space up to the tray. Prefer the
    // actual buttons when available; keep the native bounds as a fallback.
    if (!bridge && measured) return true;
    layout.spans.insert(layout.spans.end(), hosts.begin(), hosts.end());
    return bridge ? measured : !hosts.empty() && layout.trayStart < length;
}

static DWORD WINAPI ScanThread(LPVOID) {
    CoInitializeEx(NULL, COINIT_MULTITHREADED);
    CoCreateInstance(CLSID_CUIAutomation, NULL, CLSCTX_INPROC_SERVER,
                     IID_IUIAutomation, reinterpret_cast<void**>(&g_uia));
    ULONGLONG lastScan = 0;
    while (!g_scanStop.load()) {
        // Explorer events wake this immediately; 2s bounds missed-event recovery.
        if (WaitForSingleObject(g_scanEvent, g_scanPaused ? INFINITE : 2000) == WAIT_FAILED) break;
        if (g_scanStop.load()) break;
        if (g_scanPaused) continue;
        ULONGLONG now = GetTickCount64();
        // Explorer's own events fire during a query, so coalesce bursts.
        if (lastScan && now - lastScan < 250) continue;
        lastScan = now;
        HWND taskbar = g_hookTaskbar.load();
        if (!taskbar || !IsWindow(taskbar)) continue;
        TaskbarLayoutSnapshot snapshot, current;
        if (!MeasureTaskbar(taskbar, snapshot) || !TaskbarGeometry(taskbar, current) ||
            current.width != snapshot.width || current.height != snapshot.height ||
            current.edge != snapshot.edge || taskbar != g_hookTaskbar.load()) continue;
        snapshot.measuredAt = GetTickCount64();
        snapshot.valid = true;
        AcquireSRWLockExclusive(&g_layoutLock);
        bool changed = !g_layout.CanReuse(snapshot.width, snapshot.height, snapshot.measuredAt, snapshot.edge) ||
                       g_layout.trayStart != snapshot.trayStart || g_layout.spans != snapshot.spans;
        g_layout = std::move(snapshot);
        ReleaseSRWLockExclusive(&g_layoutLock);
        HWND window = g_hMainWnd.load();
        if (changed && window) PostMessageW(window, WM_TASKBAR_SYNC, 0, 0);
    }
    ReleaseUiaTaskbar();
    if (g_uia) { g_uia->Release(); g_uia = NULL; }
    CoUninitialize();
    return 0;
}

static void StartScanThread() {
    if (g_scanThread) return;
    g_scanStop = false;
    g_scanEvent = CreateEventW(NULL, FALSE, FALSE, NULL);
    if (!g_scanEvent) return;
    g_scanThread = CreateThread(NULL, 0, ScanThread, NULL, 0, NULL);
    if (!g_scanThread) {
        CloseHandle(g_scanEvent);
        g_scanEvent = NULL;
    }
}

// --- UI thread ---------------------------------------------------------------

static int PreferredPosition(int length, int required, int trayStart) {
    int offset = std::clamp(g_config.offsetX, -length, length);
    if (g_config.alignment == ALIGN_RIGHT) return trayStart - required - offset;
    if (g_config.alignment == ALIGN_CENTER) return (length - required) / 2 + offset;
    return offset;
}

// The monitor is a child of the taskbar, which belongs to another process.
// A window that already belongs to another process cannot be moved to a
// different parent, so only a window that is still a popup can join the
// taskbar. One that was orphaned by a taskbar that has been replaced has to
// be replaced by a fresh window instead.
static bool EnsureTaskbarChild(HWND hWnd, HWND taskbar) {
    if (!taskbar || !IsWindow(taskbar)) return false;
    if (IsAttachedToTaskbar(hWnd, taskbar)) return true;
    LONG_PTR style = GetWindowLongPtrW(hWnd, GWL_STYLE);
    if (style & WS_CHILD) return false;
    // The parent is set before the style, because a window that carries the
    // child style without a parent belongs to the desktop, and the desktop
    // refuses to hand the window over afterwards.
    SetLastError(ERROR_SUCCESS);
    if (!SetParent(hWnd, taskbar) && GetLastError() != ERROR_SUCCESS) return false;
    SetWindowLongPtrW(hWnd, GWL_STYLE, (style & ~WS_POPUP) | WS_CHILD | WS_CLIPSIBLINGS);
    // A window that had to be drawn over the taskbar is a topmost window, and
    // a child of the taskbar must not be.
    LONG_PTR exStyle = GetWindowLongPtrW(hWnd, GWL_EXSTYLE);
    SetWindowLongPtrW(hWnd, GWL_EXSTYLE, exStyle & ~WS_EX_TOPMOST);
    SetWindowPos(hWnd, HWND_TOP, 0, 0, 0, 0,
                 SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_FRAMECHANGED);
    return true;
}

static void PlaceWindow(HWND hWnd, int x, int y, int width, int height, bool attached) {
    RECT screen = {x, y, x + width, y + height};
    MapWindowPoints(g_hTaskbar, NULL, reinterpret_cast<POINT*>(&screen), 2);
    RECT current = {};
    GetWindowRect(hWnd, &current);
    // A child of the taskbar rides along with it. A window that the shell
    // would not take as a child is drawn over the taskbar band instead, on
    // top of it.
    int px = attached ? x : screen.left;
    int py = attached ? y : screen.top;
    HWND after = attached ? HWND_TOP : HWND_TOPMOST;
    if (IsWindowVisible(hWnd) && EqualRect(&current, &screen)) {
        if (GetWindow(hWnd, GW_HWNDPREV))
            SetWindowPos(hWnd, after, 0, 0, 0, 0,
                         SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        return;
    }
    SetWindowPos(hWnd, after, px, py, width, height,
                 SWP_NOACTIVATE | SWP_SHOWWINDOW);
}

HWND SelectedTaskbar() {
    if (*g_config.display) {
        for (HWND bar = nullptr; (bar = FindWindowExW(nullptr, bar, L"Shell_SecondaryTrayWnd", nullptr)); ) {
            MONITORINFOEXW info{};
            info.cbSize = sizeof(info);
            if (GetMonitorInfoW(MonitorFromWindow(bar, MONITOR_DEFAULTTONEAREST), &info) &&
                !wcscmp(info.szDevice, g_config.display)) return bar;
        }
    }
    return FindWindowW(L"Shell_TrayWnd", nullptr);
}

void RefreshOverlay(HWND hWnd) {
    if (!g_scanPaused && hWnd && IsWindowVisible(hWnd)) InvalidateRect(hWnd, nullptr, FALSE);
}

void SyncWithTaskbar(HWND hWnd) {
    if (!hWnd || !IsWindow(hWnd)) return;
    if (g_syncing) return;
    g_syncing = true;
    struct SyncGuard { ~SyncGuard() { g_syncing = false; } } guard;
    bool layoutChanged = g_syncPending.exchange(false);
    HWND taskbar = SelectedTaskbar();
    if (taskbar != g_hTaskbar) {
        {
            AcquireSRWLockExclusive(&g_layoutLock);
            g_layout = {};
            ReleaseSRWLockExclusive(&g_layoutLock);
        }
        g_hTaskbar = taskbar;
        InitTaskbarHooks(hWnd);
    }
    bool wasAttached = IsAttachedToTaskbar(hWnd, taskbar);
    // Attached children follow Explorer. Only poll quickly during startup or without hooks.
    SetPlacementTimer(hWnd, wasAttached && g_hHookLoc && g_hHookShow && g_hHookHide ? 1000 : 100);
    if (!g_hTaskbar || !IsWindowVisible(g_hTaskbar)) {
        g_scanPaused = true;
        ShowWindow(hWnd, SW_HIDE);
        return;
    }
    // Parent to the taskbar as soon as it exists. A child rides the taskbar
    // as it slides, so it needs no separate show and hide.
    bool attached = EnsureTaskbarChild(hWnd, taskbar);
    if (!attached && (GetWindowLongPtrW(hWnd, GWL_STYLE) & WS_CHILD)) {
        // The window was orphaned by a taskbar that has been replaced. It is
        // not drawn any more and cannot be moved to the new taskbar, so it
        // stays hidden until a fresh one is built for it.
        ShowWindow(hWnd, SW_HIDE);
        return;
    }
    // Initialize the layered surface after parenting, and retry failed startup
    // setup. A layered window can be WS_VISIBLE without drawing anything.
    if (attached && !wasAttached) InvalidateRect(hWnd, NULL, FALSE);
    TaskbarLayoutSnapshot bar;
    bool open, collapsed;
    if (!TaskbarGeometry(taskbar, bar, &open, &collapsed) || (!attached && !open)) {
        g_scanPaused = true;
        ShowWindow(hWnd, SW_HIDE);
        return;
    }
    const bool paused = collapsed || g_overlayHidden || g_fullscreenHidden;
    const bool resumed = g_scanPaused.exchange(paused) && !paused;
    if (resumed) InvalidateRect(hWnd, nullptr, FALSE);
    const bool edgeChanged = bar.edge != g_taskbarEdge;
    const bool side = IsSideTaskbar(bar.edge);
    if (side != IsSideTaskbar(g_taskbarEdge)) std::swap(g_curWidth, g_monitorHeight);
    g_taskbarEdge = bar.edge;
    int& thickness = side ? g_curWidth : g_monitorHeight;
    const int length = side ? bar.height : bar.width;
    const int required = side ? g_monitorHeight : g_curWidth;
    const int cross = side ? bar.width : bar.height;

    // The measurement itself happens on the worker thread, so this never blocks.
    // Ask for a fresh scan when the shell reported a layout change; otherwise
    // the worker refreshes the snapshot on its own.
    if (!paused && (resumed || layoutChanged || edgeChanged || thickness != cross)) RequestScan();
    TaskbarLayoutSnapshot snapshot;
    {
        AcquireSRWLockShared(&g_layoutLock);
        snapshot = g_layout;
        ReleaseSRWLockShared(&g_layoutLock);
    }
    // Keep the last measured gap through auto-hide and the first frame back.
    // The scan requested on reveal will refresh it without moving over the tray.
    const auto layoutTime = paused || resumed ? snapshot.measuredAt : GetTickCount64();
    bool knownLayout = snapshot.CanReuse(bar.width, bar.height, layoutTime, bar.edge);
    int trayStart = knownLayout ? snapshot.trayStart : length;
    int preferred = PreferredPosition(length, required, trayStart);
    TaskbarGap gap = {0, length};
    auto freePosition = knownLayout
        ? FindFreeTaskbarPosition(length, required, preferred, std::move(snapshot.spans), 8, &gap)
        : std::nullopt;
    if (edgeChanged || thickness != cross || g_availableLength != gap.length) {
        thickness = cross;
        g_availableLength = gap.length;
        InvalidateRect(hWnd, NULL, FALSE);
        if (g_hSettingsWnd) {
            if (edgeChanged) SendMessageW(g_hSettingsWnd, WM_TASKBAR_SYNC, 0, 0);
            InvalidateRect(g_hSettingsWnd, NULL, FALSE);
        }
    }
    int target = freePosition.value_or(knownLayout ? gap.start :
        std::clamp(preferred, 0, std::max(0, trayStart - required)));
    int extent = freePosition ? required : knownLayout ? gap.length : std::min(required, trayStart);
    if (extent <= 0 || g_overlayHidden || g_fullscreenHidden) {
        ShowWindow(hWnd, SW_HIDE);
        return;
    }
    PlaceWindow(hWnd, side ? 0 : target, side ? target : 0,
                side ? cross : extent, side ? extent : cross, attached);
}

void TickTaskbarPlacement(HWND hWnd) { SyncWithTaskbar(hWnd); }

static bool IsTaskbarOrChild(HWND hwnd) {
    if (!hwnd || !g_hTaskbar) return false;
    HWND mainWnd = g_hMainWnd.load();
    if (mainWnd && (hwnd == mainWnd || IsChild(mainWnd, hwnd))) return false;
    return hwnd == g_hTaskbar || IsChild(g_hTaskbar, hwnd);
}

static void CALLBACK LocationWinEventProc(HWINEVENTHOOK, DWORD, HWND hwnd,
                                           LONG, LONG, DWORD, DWORD) {
    if (IsTaskbarOrChild(hwnd)) RequestTaskbarSync();
}

static void CALLBACK ShowHideWinEventProc(HWINEVENTHOOK, DWORD, HWND hwnd,
                                           LONG, LONG, DWORD, DWORD) {
    if (IsTaskbarOrChild(hwnd)) RequestTaskbarSync();
}

static void CALLBACK CreateWinEventProc(HWINEVENTHOOK, DWORD, HWND hwnd,
                                         LONG, LONG, DWORD, DWORD) {
    if (!hwnd || !IsWindow(hwnd)) return;
    wchar_t cls[64] = {};
    GetClassNameW(hwnd, cls, _countof(cls));
    if (!wcscmp(cls, L"Shell_TrayWnd") || !wcscmp(cls, L"Shell_SecondaryTrayWnd")) RequestTaskbarSync();
}

void InitTaskbarHooks(HWND hWnd) {
    g_hMainWnd = hWnd;
    // The taskbar is not looked up again here: the shell replaces it while
    // it starts up, and a second lookup can land on a taskbar that is
    // already gone. The caller passes the one it is working with.
    StartScanThread();
    if (g_hTaskbar && IsWindow(g_hTaskbar)) {
        DWORD explorerPid = 0;
        GetWindowThreadProcessId(g_hTaskbar, &explorerPid);
        if (explorerPid && (explorerPid != g_hookPid || g_hTaskbar != g_hookTaskbar)) {
            if (g_hHookLoc) UnhookWinEvent(g_hHookLoc);
            if (g_hHookShow) UnhookWinEvent(g_hHookShow);
            if (g_hHookHide) UnhookWinEvent(g_hHookHide);
            g_hookPid = explorerPid;
            g_hookTaskbar = g_hTaskbar;
            g_hHookLoc = SetWinEventHook(EVENT_OBJECT_LOCATIONCHANGE,
                EVENT_OBJECT_LOCATIONCHANGE, NULL, LocationWinEventProc,
                explorerPid, 0, WINEVENT_OUTOFCONTEXT);
            g_hHookShow = SetWinEventHook(EVENT_OBJECT_SHOW,
                EVENT_OBJECT_SHOW, NULL, ShowHideWinEventProc,
                explorerPid, 0, WINEVENT_OUTOFCONTEXT);
            g_hHookHide = SetWinEventHook(EVENT_OBJECT_HIDE,
                EVENT_OBJECT_HIDE, NULL, ShowHideWinEventProc,
                explorerPid, 0, WINEVENT_OUTOFCONTEXT);
        }
    }
    if (!g_hHookCreate)
        g_hHookCreate = SetWinEventHook(EVENT_OBJECT_CREATE, EVENT_OBJECT_CREATE,
            NULL, CreateWinEventProc, 0, 0, WINEVENT_OUTOFCONTEXT);
    RequestScan();
}

void CleanupTaskbarHooks() {
    g_hMainWnd = nullptr;
    g_placementTimerMs = 0;
    {
        AcquireSRWLockExclusive(&g_layoutLock);
        g_layout = {};
        ReleaseSRWLockExclusive(&g_layoutLock);
    }
    if (g_hHookLoc) { UnhookWinEvent(g_hHookLoc); g_hHookLoc = NULL; }
    if (g_hHookShow) { UnhookWinEvent(g_hHookShow); g_hHookShow = NULL; }
    if (g_hHookHide) { UnhookWinEvent(g_hHookHide); g_hHookHide = NULL; }
    if (g_hHookCreate) { UnhookWinEvent(g_hHookCreate); g_hHookCreate = NULL; }
    g_hookPid = 0;
    g_hookTaskbar = NULL;
    g_syncPending = false;
}

void ShutdownTaskbarHooks() {
    g_scanStop = true;
    if (g_scanEvent) SetEvent(g_scanEvent);
    if (g_scanThread) {
        WaitForSingleObject(g_scanThread, INFINITE);
        CloseHandle(g_scanThread);
        g_scanThread = NULL;
    }
    if (g_scanEvent) {
        CloseHandle(g_scanEvent);
        g_scanEvent = NULL;
    }
}
