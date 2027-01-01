#include "SettingsWindow.h"
#include "StartupDialog.h"
#include "Config.h"
#include "Theme.h"
#include "Renderer.h"
#include "Activity.h"
#include "Metrics.h"
#include "TemperatureEstimate.h"
#include "Elevation.h"
#include <algorithm>
#include <iterator>
#include <new>
#include <string>
#include <tuple>
#include "TaskbarSync.h"
#include "Resource.h"
#include "WindowsUI.h"
#include "Updater.h"

#ifndef EVENT_OBJECT_LIVEREGIONCHANGED
#define EVENT_OBJECT_LIVEREGIONCHANGED 0x8019
#endif

// Tab Button IDs
#define IDC_TAB_BTN_BASE    1200
#define IDC_TAB_0           (IDC_TAB_BTN_BASE + 0) // Metrics
#define IDC_TAB_1           (IDC_TAB_BTN_BASE + 1) // Layout
#define IDC_TAB_2           (IDC_TAB_BTN_BASE + 2) // Typography
#define IDC_TAB_3           (IDC_TAB_BTN_BASE + 3) // Colors and Theme
#define IDC_TAB_4           (IDC_TAB_BTN_BASE + 4) // Advanced
#define IDC_TAB_LAST        (IDC_TAB_BTN_BASE + 9)
#define IDC_PROFILE         1067
#define IDC_LOAD_PROFILE    1068
#define IDC_STORE_PROFILE   1069
#define IDC_ORDER_LABEL     1072
#define IDC_ALERT_NOTE      1073

// Label IDs
#define IDC_LBL_DRIVE       1101
#define IDC_LBL_NETUNIT     1102
#define IDC_LBL_ALIGN       1103
#define IDC_LBL_OFFSETX     1104
#define IDC_LBL_OFFSETY     1105
#define IDC_LBL_SPACING     1106
#define IDC_LBL_FONT        1107
#define IDC_LBL_FONTSIZE    1108
#define IDC_LBL_FONTWEIGHT  1109
#define IDC_LBL_THEME       1110
#define IDC_LBL_RATE        1111
#define IDC_LBL_SETTINGSTHEME 1112
#define IDC_LBL_ROWS 1114
#define IDC_LBL_PREVIEW_SIZE 1115
#define IDC_LBL_PREVIEW 1116
#define IDC_LBL_COLOR_NOTE 1117
#define IDC_LBL_SENSOR_NOTE 1118
#define IDC_PAGE_TITLE 1119
#define IDC_PAGE_DESCRIPTION 1120
#define IDC_LBL_NETADAPTER 1121
#define IDC_LBL_PROFILE_NAME 1122
#define IDC_LBL_PRESET 1142
#define IDC_BTN_SENSOR_NOTICES 1123
#define IDC_BTN_SENSOR_TEST 1125
#define IDC_LBL_SENSOR_STATUS 1126
#define IDC_BTN_SENSOR_USE 1127
#define IDC_BTN_SENSOR_ELEVATE 1128
#define IDC_BTN_ESSENTIALS 1129
#define IDC_BTN_PERFORMANCE 1130
#define IDC_BTN_ALL_READINGS 1131

// Settings UI Appearance (0: System, 1: Dark, 2: Light)
#define IDC_COMBO_SETTINGSTHEME 1113

HWND g_hSettingsWnd = NULL;
static HWND g_hOwnerWnd = NULL;
static constexpr int DashboardPage = 8;
static constexpr int AboutPage = 9;
static int g_currentTab = DashboardPage;
static int g_settingsThemeMode = 0;
static AutostartStatus s_autostartStatusAtOpen = AUTOSTART_UNAVAILABLE;
static bool s_autostartCheckboxDirty = false;
static bool s_sensorCheckPending = false;

static COLORREF s_colLabel, s_colValue, s_colNetUp, s_colNetDown, s_colDivider, s_colBg;
static ThemeLibrary savedThemes, themes;
static HICON s_logo = nullptr;

static struct SettingsBuffer {
    HDC dc = nullptr;
    HBITMAP bitmap = nullptr;
    HGDIOBJ old = nullptr;
    int width = 0, height = 0;
    HDC Ensure(HDC ref, int w, int h) {
        if (w <= 0 || h <= 0) return nullptr;
        if (!dc) dc = CreateCompatibleDC(ref);
        if (!dc) return nullptr;
        if (!bitmap || w > width || h > height) {
            if (old) { SelectObject(dc, old); old = nullptr; }
            if (bitmap) { DeleteObject(bitmap); bitmap = nullptr; }
            width = std::max(width, w);
            height = std::max(height, h);
            bitmap = CreateCompatibleBitmap(ref, width, height);
            if (!bitmap) { width = height = 0; return nullptr; }
            old = SelectObject(dc, bitmap);
        }
        return dc;
    }
    void Clear() {
        if (dc && old) SelectObject(dc, old);
        if (bitmap) DeleteObject(bitmap);
        if (dc) DeleteDC(dc);
        dc = nullptr; bitmap = nullptr; old = nullptr;
        width = height = 0;
    }
} s_buffer;
static ui::Style style;
static int Px(int value) { return style.px(value); }
// On a short work area, reduce vertical gaps before reducing type or hit targets.
static int pageHeight;
static bool changingDpi;
static int Y(int value) { return MulDiv(value, pageHeight, 560); }

struct Page { const wchar_t *title, *icon, *description; };
static const Page pages[] = {
    {L"Metrics", L"\xe9d5", L"Choose a preset or open Readings and styles for individual metrics."},
    {L"Position", L"\xe7c2", L"Automatic uses one row on short taskbars when space allows."},
    {L"Text", L"\xe8d2", L"Choose a font for taskbar labels and values."},
    {L"Colors", L"\xe790", L"Choose a color scheme for the taskbar monitor."},
    {L"System", L"\xe713", L"Set normal refresh, app rules, power behavior and shortcuts."},
    {L"Temperatures", L"\xe9ca", L"Check the sensors that measure CPU and GPU temperatures."},
    {L"Activity", L"\xe9d9", L"Windows alerts fire when a reading reaches its limit. Set 0 to turn one off."},
    {L"Profiles", L"\xe8fd", L"Profiles store readings, order, rows, interval and alert limits."},
    {L"Dashboard", L"\xe9d2", L"Hover for values or click a chart to expand it. ~ means estimated."},
    {L"About", L"\xe946", L"Version, updates and local diagnostics."}
};
// Creation order also controls arrow-key navigation in the radio group.
static constexpr int sidebar[] = {DashboardPage, 0, 1, 2, 3, 4, 5, 6, 7, AboutPage};
static_assert(_countof(sidebar) == _countof(pages));
struct Reading { int id; const wchar_t* name; bool MonitorConfig::*visible; bool essentials, performance; };
static const Reading readings[] = {
    {IDC_CHK_NET, L"Network speed", &MonitorConfig::showNet, true, false},
    {IDC_CHK_CPU, L"CPU usage", &MonitorConfig::showCPU, true, true},
    {IDC_CHK_GPU, L"GPU usage", &MonitorConfig::showGPU, false, true},
    {IDC_CHK_RAM, L"Memory", &MonitorConfig::showRAM, true, true},
    {IDC_CHK_BATTERY, L"Battery", &MonitorConfig::showBattery, false, false},
    {IDC_CHK_CPUTEMP, L"CPU temperature", &MonitorConfig::showCPUTemp, false, true},
    {IDC_CHK_GPUTEMP, L"GPU temperature", &MonitorConfig::showGPUTemp, false, true},
    {IDC_CHK_DISK, L"Disk activity and free space", &MonitorConfig::showDisk, false, true},
    {IDC_CHK_UPTIME, L"Uptime", &MonitorConfig::showUptime, false, false}
};
static ReadingOrder order;
static std::array<ReadingProfile, 3> profiles;
static std::array<std::array<int, Alert::Count>, 3> profileAlerts;
static int activeProfileIndex = -1;
static wchar_t profileNames[3][32];
static int selectedProfile = 0;
static Appearance appearance;
static VisualOptions visuals;
static Automation automation;
static Alert::Rules rules;
static DWORD selection;
static constexpr int periods[] = {1,5,15,60};
static std::vector<std::wstring> displays;
static std::vector<std::wstring> adapters;
static constexpr int alertIds[Alert::Count] = {
    IDC_ALERT_CPU, IDC_ALERT_GPU, IDC_ALERT_CPU_TEMP, IDC_ALERT_GPU_TEMP,
    IDC_ALERT_RAM, IDC_ALERT_DISK_FREE, IDC_ALERT_BATTERY
};

static MonitorConfig ReadSettings(HWND hwnd);
static void UpdateUnsavedLabel(HWND hwnd);
static constexpr UINT_PTR TileTimer = 1;
static constexpr UINT_PTR SavedTimer = 2;
static struct {
    RECT slots[Series::Count]{}; // Fixed hit targets, even while their buttons are moving.
    POINT from[Series::Count]{}, grab{};
    int dragged = -1, drop = -1;
    ULONGLONG started = 0;
    BOOL animate = FALSE;
    int step = 62;
    bool raised = false;
} tiles;

static void SwapTiles(ReadingOrder& layout, int a, int b) {
    if (a >= 0 && b >= 0 && a != b)
        std::iter_swap(std::find(layout.begin(), layout.end(), a), std::find(layout.begin(), layout.end(), b));
}

static RECT DraftBounds(HWND hwnd) {
    RECT r;
    GetClientRect(hwnd, &r);
    return {Px(224), Y(422), r.right - Px(28), Y(480)};
}

static void StopTileMotion(HWND hwnd) {
    if (tiles.started) KillTimer(hwnd, TileTimer);
    tiles.started = 0;
    if (!tiles.raised) return;
    HWND held = tiles.dragged < 0 ? nullptr : GetDlgItem(hwnd, IDC_TILE + tiles.dragged);
    tiles.dragged = tiles.drop = -1;
    if (held && GetCapture() == held) ReleaseCapture();
    // Restore the native tab order after raising the moving buttons.
    HWND previous = GetDlgItem(hwnd, IDC_ORDER_LABEL);
    for (int i = 0; i < Series::Count; ++i) {
        HWND tile = GetDlgItem(hwnd, IDC_TILE + i);
        if (GetWindow(tile, GW_HWNDPREV) != previous)
            SetWindowPos(tile, previous, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        previous = tile;
    }
    tiles.raised = false;
}

static void LayoutTiles(HWND hwnd) {
    StopTileMotion(hwnd);
    auto c = ReadSettings(hwnd);
    int n = 0;
    for (int id = 0; id < Series::Count; ++id) if (c.Shown(id)) ++n;
    RECT bounds = DraftBounds(hwnd);
    bool side = IsSideTaskbar(g_taskbarEdge);
    bool paired = !side && (c.rowMode == ROW_TWO || (c.rowMode == ROW_AUTO && PreviewRows(g_hOwnerWnd, c) == 2));
    int columns = std::min(paired ? (n+1)/2 : n, n > 12 ? 7 : 6);
    tiles.step = n > 12 ? 31 : 62;
    int gap = Px(5), width = std::min(Px(140), int(bounds.right - bounds.left + gap) / std::max(columns, 1));
    int i = 0;
    for (auto id : order) {
        HWND tile = GetDlgItem(hwnd, IDC_TILE + id);
        RECT& slot = tiles.slots[id];
        SetRectEmpty(&slot);
        if (c.Shown(id)) {
            int x = paired ? (i / 2) % columns : i % columns, y = paired ? (i/2/columns)*2 + i%2 : i / columns;
            slot = {0, 0, width - gap, Y(tiles.step-4)};
            OffsetRect(&slot, bounds.left + x * width, Y(296 + y * tiles.step));
            MoveWindow(tile, slot.left, slot.top, width - gap, Y(tiles.step-4), FALSE);
            ++i;
        }
        ShowWindow(tile, c.Shown(id) ? SW_SHOWNA : SW_HIDE);
    }
    SetDlgItemTextW(hwnd, IDC_ORDER_LABEL, !n ? L"Select readings in Metrics to arrange them here." :
        side ? L"Drag to swap, or use arrow keys. Side taskbars read from left to right here." :
        !paired && n > 6 ? L"Drag to swap, or use arrow keys. One row wraps here for editing." :
        L"Drag two readings to swap them, or use the arrow keys. Values are examples.");
    RedrawWindow(hwnd, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN);
}

static int TileAt(POINT pt, int except) {
    for (int i = 0; i < Series::Count; ++i)
        if (i != except && PtInRect(&tiles.slots[i], pt)) return i;
    return -1;
}

static void AdvanceTiles(HWND hwnd) {
    if (!tiles.started) return;
    const double remaining = std::max(0.0, 1.0 - (GetTickCount64() - tiles.started) / 165.0);
    const double weight = remaining * remaining * remaining;
    for (int i = 0; i < Series::Count; ++i) {
        if (i == tiles.dragged || IsRectEmpty(&tiles.slots[i])) continue;
        const RECT& end = tiles.slots[i == tiles.drop ? tiles.dragged : i];
        POINT start = tiles.from[i];
        if (start.x == end.left && start.y == end.top) continue;
        SetWindowPos(GetDlgItem(hwnd, IDC_TILE + i), nullptr,
                     end.left + lround((start.x - end.left) * weight),
                     end.top + lround((start.y - end.top) * weight), 0, 0,
                     SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOCOPYBITS);
    }
    if (!remaining) {
        KillTimer(hwnd, TileTimer);
        tiles.started = 0;
        if (tiles.dragged < 0) StopTileMotion(hwnd);
    }
}

static void SlideTiles(HWND hwnd) {
    // A fast drag can reverse a slide halfway through. Start from the current frame.
    for (int i = 0; i < Series::Count; ++i) {
        if (IsRectEmpty(&tiles.slots[i])) continue;
        POINT& origin = tiles.from[i];
        origin = {};
        MapWindowPoints(GetDlgItem(hwnd, IDC_TILE + i), hwnd, &origin, 1);
    }
    RECT bounds = DraftBounds(hwnd);
    InvalidateRect(hwnd, &bounds, FALSE);
    if (tiles.animate && (tiles.started || SetTimer(hwnd, TileTimer, USER_TIMER_MINIMUM, nullptr))) {
        tiles.started = GetTickCount64();
    } else {
        tiles.started = 1;
        AdvanceTiles(hwnd);
    }
}

static void EndTileDrag(HWND hwnd, int target) {
    int id = tiles.dragged;
    HWND tile = GetDlgItem(hwnd, IDC_TILE + id);
    if (target >= 0) {
        SwapTiles(order, id, target);
        std::swap(tiles.slots[id], tiles.slots[target]);
        UpdateUnsavedLabel(hwnd);
    }
    if (tiles.drop >= 0) InvalidateRect(GetDlgItem(hwnd, IDC_TILE + tiles.drop), nullptr, FALSE);
    tiles.dragged = tiles.drop = -1;
    if (GetCapture() == tile) ReleaseCapture();
    InvalidateRect(tile, nullptr, FALSE);
    SlideTiles(hwnd);
}

static LRESULT CALLBACK TileProc(HWND tile, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR, DWORD_PTR) {
    HWND hwnd = GetParent(tile);
    int id = GetDlgCtrlID(tile) - IDC_TILE;
    if (msg == WM_GETDLGCODE) return DLGC_WANTARROWS | (tiles.dragged == id ? DLGC_WANTALLKEYS : 0);
    if (msg == WM_SETCURSOR) { SetCursor(LoadCursor(nullptr, IDC_SIZEALL)); return TRUE; }
    POINT pt{short(LOWORD(lp)), short(HIWORD(lp))};
    if (msg == WM_LBUTTONDOWN || msg == WM_LBUTTONDBLCLK) {
        SetFocus(tile);
        SetCapture(tile);
        if (GetCapture() != tile) return 0;
        tiles.dragged = id;
        tiles.grab = pt;
        SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &tiles.animate, 0);
        tiles.raised = true;
        SetWindowPos(tile, GetDlgItem(hwnd, IDC_ORDER_LABEL), 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        InvalidateRect(tile, nullptr, FALSE);
        return 0;
    }
    if (tiles.dragged == id && (msg == WM_CAPTURECHANGED || msg == WM_CANCELMODE ||
                                (msg == WM_KEYDOWN && wp == VK_ESCAPE))) {
        EndTileDrag(hwnd, -1);
        return 0;
    }
    if (msg == WM_KEYDOWN && wp >= VK_LEFT && wp <= VK_DOWN) {
        if (tiles.dragged >= 0) return 0;
        RECT r = tiles.slots[id];
        pt = {(r.left + r.right)/2, (r.top + r.bottom)/2};
        if (wp == VK_LEFT || wp == VK_RIGHT) pt.x += (wp == VK_LEFT ? -1 : 1) * (r.right - r.left + Px(5));
        else pt.y += (wp == VK_UP ? -1 : 1) * Y(tiles.step);
        SwapTiles(order, id, TileAt(pt, id));
        LayoutTiles(hwnd);
        UpdateUnsavedLabel(hwnd);
        return 0;
    }
    if (tiles.dragged == id && (msg == WM_MOUSEMOVE || msg == WM_LBUTTONUP)) {
        MapWindowPoints(tile, hwnd, &pt, 1);
        int target = TileAt(pt, id);
        if (msg == WM_LBUTTONUP) {
            EndTileDrag(hwnd, target);
            return 0;
        }
        const RECT r = tiles.slots[id], bounds = DraftBounds(hwnd);
        LONG x = std::clamp(pt.x - tiles.grab.x, bounds.left, bounds.right - (r.right - r.left));
        LONG y = std::clamp(pt.y - tiles.grab.y, LONG(Y(296)), LONG(Y(420-tiles.step)));
        SetWindowPos(tile, nullptr, x, y, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOCOPYBITS);
        if (target != tiles.drop) {
            if (tiles.drop >= 0) InvalidateRect(GetDlgItem(hwnd, IDC_TILE + tiles.drop), nullptr, FALSE);
            tiles.drop = target;
            if (target >= 0) {
                HWND other = GetDlgItem(hwnd, IDC_TILE + target);
                SetWindowPos(other, tile, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
                InvalidateRect(other, nullptr, FALSE);
            }
            SlideTiles(hwnd);
        }
        return 0;
    }
    return DefSubclassProc(tile, msg, wp, lp);
}

static void PopulateDisplays(HWND combo, std::wstring selected) {
    SendMessageW(combo, CB_RESETCONTENT, 0, 0);
    displays = {L""};
    SendMessageW(combo, CB_ADDSTRING, 0, (LPARAM)L"Primary display");
    for (HWND bar = nullptr; (bar = FindWindowExW(nullptr, bar, L"Shell_SecondaryTrayWnd", nullptr)); ) {
        MONITORINFOEXW info{};
        info.cbSize = sizeof(info);
        if (!GetMonitorInfoW(MonitorFromWindow(bar, MONITOR_DEFAULTTONULL), &info)) continue;
        displays.emplace_back(info.szDevice);
        wchar_t name[96];
        auto& r = info.rcMonitor;
        const auto* slash = wcsrchr(info.szDevice, L'\\');
        swprintf_s(name, L"%ls (%ld \u00d7 %ld)", slash ? slash + 1 : info.szDevice, r.right-r.left, r.bottom-r.top);
        SendMessageW(combo, CB_ADDSTRING, 0, (LPARAM)name);
    }
    auto index = std::find(displays.begin(), displays.end(), selected) - displays.begin();
    if (index == (int)displays.size()) {
        displays.push_back(selected);
        SendMessageW(combo, CB_ADDSTRING, 0, (LPARAM)L"Offline (using primary)");
    }
    SendMessageW(combo, CB_SETCURSEL, index, 0);
}

static void PopulateAdapters(HWND combo, const wchar_t* selected) {
    SendMessageW(combo, CB_RESETCONTENT, 0, 0);
    adapters = {L""};
    SendMessageW(combo, CB_ADDSTRING, 0, (LPARAM)L"Auto (active physical)");
    for (const auto& info : ListNetworkAdapters()) {
        adapters.push_back(info.id);
        std::wstring label = info.up ? info.name : info.name + L" (offline)";
        SendMessageW(combo, CB_ADDSTRING, 0, (LPARAM)label.c_str());
    }
    auto it = std::find_if(adapters.begin(), adapters.end(),
        [selected](const std::wstring& id) { return _wcsicmp(id.c_str(), selected) == 0; });
    size_t index = it - adapters.begin();
    if (index == adapters.size()) {
        adapters.emplace_back(selected);
        SendMessageW(combo, CB_ADDSTRING, 0, (LPARAM)L"Disconnected adapter");
    }
    SendMessageW(combo, CB_SETCURSEL, index, 0);
}

struct Row {
    int page, top, label, id;
    const wchar_t *name, *icon;
    int width; // A switch uses the entire row.
    int col = -1; // >= 0 for 2-column Activity rows.
    int height() const {
        if (page == 0) return 50;
        if (page == 1 || page == 4) return 46;
        if (page == 3) return 42;
        if (page == 6) return 54;
        if (page == 7) return 48;
        return 60;
    }
    int center() const { return Y(top + height() / 2); }
};
static const Row rows[] = {
    {0, 350, IDC_LBL_DRIVE, IDC_COMBO_DRIVE, L"Drive", nullptr, 116},
    {0, 350, IDC_LBL_NETUNIT, IDC_COMBO_NETUNIT, L"Network units", nullptr, 184},
    {1, 92, IDC_LBL_ALIGN, IDC_COMBO_ALIGN, L"Monitor alignment", L"\xe7fb", 208},
    {1, 142, IDC_LBL_ROWS, IDC_COMBO_ROWS, L"Reading rows", L"\xe8fd", 208},
    {1, 192, IDC_LBL_OFFSETX, IDC_EDIT_OFFSETX, L"Horizontal offset (px)", L"\xe746", 112},
    {1, 242, IDC_LBL_OFFSETY, IDC_EDIT_OFFSETY, L"Vertical nudge (px)", L"\xe745", 112},
    {1, 292, IDC_LBL_SPACING, IDC_EDIT_SPACING, L"Reading gap (px)", L"\xed5e", 112},
    {1, 342, 0, IDC_CHK_DIVIDERS, L"Show dividers between readings", L"\xe8ab", 0},
    {2, 96, IDC_LBL_FONT, IDC_COMBO_FONT, L"Font", L"\xe8d2", 260},
    {2, 160, IDC_LBL_FONTSIZE, IDC_EDIT_FONTSIZE, L"Size (pt)", L"\xe8e9", 112},
    {2, 224, IDC_LBL_FONTWEIGHT, IDC_COMBO_FONTWEIGHT, L"Weight", L"\xe8dd", 196},
    {3, 92, IDC_LBL_THEME, IDC_COMBO_THEME, L"Monitor palette", L"\xe790", 196},
    {3, 138, IDC_LBL_PRESET, IDC_COMBO_PRESET, L"Color preset", L"\xe771", 196},
    {3, 184, 0, IDC_CHK_TRANS_BG, L"Transparent taskbar background", L"\xe81e", 0},
    {3, 230, 0, IDC_CHK_AUTOCONTRAST, L"Adjust text contrast automatically", L"\xe793", 0},
    {4, 92, IDC_LBL_RATE, IDC_EDIT_RATE, L"Refresh interval (ms)", L"\xe823", 112},
    {4, 142, IDC_LBL_SETTINGSTHEME, IDC_COMBO_SETTINGSTHEME, L"Settings theme", L"\xe706", 196},
    {4, 192, IDC_LBL_NETADAPTER, IDC_COMBO_NETADAPTER, L"Network adapter", L"\xe701", 260},
    {4, 242, 0, IDC_CHK_AUTOSTART, L"Start with Windows", L"\xe7e8", 0},
    {4, 320, 0, IDC_CHK_CLICKTHROUGH, L"Let clicks pass through to the taskbar", L"\xe962", 0},
    {4, 370, 0, IDC_CHK_AUTOUPDATE, L"Check for updates automatically", L"\xe72c", 0},
    {4, 420, 0, IDC_CHK_HOTKEYS, L"Enable global hotkeys", L"\xe765", 0},
    {5, 314, 0, IDC_CHK_HARDWARE_SENSORS, L"Use built-in hardware sensors", L"\xe9d9", 0},
    {6, 92, 1132, IDC_ALERT_CPU, L"CPU usage (%)", L"\xe950", 72, 0},
    {6, 152, 1133, IDC_ALERT_GPU, L"GPU usage (%)", L"\xe7f4", 72, 0},
    {6, 212, 1134, IDC_ALERT_CPU_TEMP, L"CPU temp (\u00b0C)", L"\xe9ca", 72, 0},
    {6, 272, 1135, IDC_ALERT_GPU_TEMP, L"GPU temp (\u00b0C)", L"\xe9ca", 72, 0},
    {6, 92, 1138, IDC_ALERT_RAM, L"Memory (%)", L"\xe964", 72, 1},
    {6, 152, 1139, IDC_ALERT_DISK_FREE, L"Disk free (GB)", L"\xeda2", 72, 1},
    {6, 212, 1140, IDC_ALERT_BATTERY, L"Battery low (%)", L"\xe83f", 72, 1},
    {6, 272, 1141, IDC_ALERT_COOLDOWN, L"Cooldown (s)", L"\xe823", 72, 1},
    {7, 92, 1136, IDC_DISPLAY, L"Taskbar display", L"\xe7f4", 236},
    {7, 146, 1137, IDC_PROFILE, L"Profile", L"\xe8fd", 140, 0},
    {7, 146, IDC_LBL_PROFILE_NAME, IDC_PROFILE_NAME, L"Name", L"\xe70f", 140, 1}
};
static const wchar_t* swatches[] = {L"Labels", L"Values", L"Upload", L"Download", L"Dividers", L"Background"};
static COLORREF* const swatchColors[] = {&s_colLabel, &s_colValue, &s_colNetUp, &s_colNetDown, &s_colDivider, &s_colBg};

static Palette CurrentPalette() {
    return {s_colLabel,s_colValue,s_colNetUp,s_colNetDown,s_colDivider,s_colBg};
}

static int PresetIndex(const MonitorConfig& config) {
    if (config.themeMode != THEME_CUSTOM) return 0;
    for (size_t i=0; i<themes.size(); ++i)
        if (themes[i].colors == CurrentPalette()) return int(_countof(themePresets)+1+i);
    return FindThemePreset(config)+1;
}

static void PopulatePresets(HWND hwnd, int index) {
    HWND combo = GetDlgItem(hwnd,IDC_COMBO_PRESET);
    SendMessageW(combo,CB_RESETCONTENT,0,0);
    SendMessageW(combo,CB_ADDSTRING,0,(LPARAM)L"Custom / None");
    for (const auto& preset : themePresets) SendMessageW(combo,CB_ADDSTRING,0,(LPARAM)preset.name);
    for (const auto& theme : themes) SendMessageW(combo,CB_ADDSTRING,0,(LPARAM)theme.name.c_str());
    SendMessageW(combo,CB_SETCURSEL,index,0);
}

static bool IsNumberField(int id) {
    return id == IDC_EDIT_OFFSETX || id == IDC_EDIT_OFFSETY || id == IDC_EDIT_SPACING ||
           id == IDC_EDIT_FONTSIZE || id == IDC_EDIT_RATE ||
           id == IDC_ALERT_CPU || id == IDC_ALERT_GPU || id == IDC_ALERT_CPU_TEMP ||
           id == IDC_ALERT_GPU_TEMP || id == IDC_ALERT_RAM || id == IDC_ALERT_DISK_FREE ||
           id == IDC_ALERT_BATTERY || id == IDC_ALERT_COOLDOWN;
}

static bool IsTextField(int id) {
    return IsNumberField(id) || id == IDC_PROFILE_NAME;
}

static void TrimProfileName(const wchar_t* input, int index, wchar_t (&out)[32]) {
    wchar_t buf[32] = {};
    wcscpy_s(buf, input ? input : L"");
    wchar_t* start = buf;
    while (*start == L' ' || *start == L'\t') ++start;
    size_t len = wcslen(start);
    while (len > 0 && (start[len - 1] == L' ' || start[len - 1] == L'\t')) start[--len] = L'\0';
    wcscpy_s(out, *start ? start : defaultProfileNames[index]);
}

static void CommitProfileName(HWND hwnd, int index) {
    if (index < 0 || index >= 3) return;
    wchar_t name[32] = {};
    GetDlgItemTextW(hwnd, IDC_PROFILE_NAME, name, _countof(name));
    TrimProfileName(name, index, profileNames[index]);
    HWND combo = GetDlgItem(hwnd, IDC_PROFILE);
    wchar_t current[32] = {};
    SendMessageW(combo, CB_GETLBTEXT, index, (LPARAM)current);
    if (wcscmp(current, profileNames[index]) != 0) {
        int sel = int(SendMessageW(combo, CB_GETCURSEL, 0, 0));
        SendMessageW(combo, CB_DELETESTRING, index, 0);
        SendMessageW(combo, CB_INSERTSTRING, index, (LPARAM)profileNames[index]);
        SendMessageW(combo, CB_SETCURSEL, sel, 0);
    }
    if (wcscmp(name, profileNames[index]) != 0)
        SetDlgItemTextW(hwnd, IDC_PROFILE_NAME, profileNames[index]);
}

static void RowBounds(const Row& row, int left, int right, int& rowLeft, int& rowRight) {
    if (row.col < 0) {
        rowLeft = left;
        rowRight = right;
        return;
    }
    int gap = Px(10);
    int colW = (right - left - gap) / 2;
    rowLeft = row.col == 0 ? left : left + colW + gap;
    rowRight = rowLeft + colW;
}

static void DrawField(HDC dc, HWND combo, const ui::Style& colors) {
    RECT r;
    GetClientRect(combo, &r);
    const bool editable = GetDlgCtrlID(combo) == IDC_COMBO_FONT;
    const bool focused = GetFocus() == combo || IsChild(combo, GetFocus());
    ui::Fill(dc, r, colors.card);
    bool enabled = IsWindowEnabled(combo);
    ui::Box(dc, r, colors.px(4), enabled ? colors.control : colors.card, focused ? colors.accent : colors.edge, focused ? colors.px(2) : 1);
    RECT arrow = {r.right - colors.px(32), 0, r.right, r.bottom};
    ui::Text(dc, arrow, colors.symbols, enabled ? colors.secondary : colors.disabled, L"\xe70d", DT_CENTER);
    if (!editable) {
        wchar_t label[128] = {};
        GetWindowTextW(combo, label, _countof(label));
        r.left += colors.px(12);
        r.right -= colors.px(32);
        ui::Text(dc, r, colors.body, enabled ? colors.text : colors.disabled, label);
    }
}

// Keep the native combo's list, editable text, accessibility and keyboard behavior.
static LRESULT CALLBACK ComboProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR, DWORD_PTR data) {
    if (msg == WM_PAINT || msg == WM_PRINTCLIENT) {
        const auto& colors = data ? *reinterpret_cast<ui::Style*>(data) : style;
        PAINTSTRUCT ps;
        HDC target = msg == WM_PAINT ? BeginPaint(hwnd, &ps) : (HDC)wp;
        RECT r;
        GetClientRect(hwnd, &r);
        HDC buf = msg == WM_PAINT ? s_buffer.Ensure(target, r.right, r.bottom) : nullptr;
        if (buf) {
            DrawField(buf, hwnd, colors);
            BitBlt(target, 0, 0, r.right, r.bottom, buf, 0, 0, SRCCOPY);
        } else {
            DrawField(target, hwnd, colors);
        }
        if (msg == WM_PAINT) EndPaint(hwnd, &ps);
        return 0;
    }
    if (msg == WM_ERASEBKGND) return TRUE;
    LRESULT result = DefSubclassProc(hwnd, msg, wp, lp);
    if (msg == WM_SETFOCUS || msg == WM_KILLFOCUS || msg == WM_ENABLE || msg == CB_SETCURSEL || msg == CB_SHOWDROPDOWN)
        InvalidateRect(hwnd, NULL, FALSE);
    return result;
}

static LRESULT CALLBACK SearchProc(HWND,UINT,WPARAM,LPARAM,UINT_PTR,DWORD_PTR);
static LRESULT CALLBACK SettingsButtonProc(HWND,UINT,WPARAM,LPARAM,UINT_PTR,DWORD_PTR);

// The native edit cue uses the system gray even on a custom or dark surface.
static LRESULT CALLBACK CueProc(HWND edit,UINT msg,WPARAM wp,LPARAM lp,UINT_PTR,DWORD_PTR data) {
    if ((msg == WM_PRINTCLIENT || msg == WM_PAINT) && GetFocus() != edit && !GetWindowTextLengthW(edit)) {
        wchar_t cue[80];
        if (SendMessageW(edit,EM_GETCUEBANNER,(WPARAM)cue,_countof(cue))) {
            const auto& colors = *reinterpret_cast<ui::Style*>(data);
            PAINTSTRUCT ps;
            HDC dc = msg == WM_PAINT ? BeginPaint(edit,&ps) : (HDC)wp;
            RECT r;
            GetClientRect(edit,&r);
            bool enabled = IsWindowEnabled(edit);
            ui::Fill(dc,r,enabled ? colors.control : colors.card);
            r.left += LOWORD(SendMessageW(edit,EM_GETMARGINS,0,0));
            ui::Text(dc,r,colors.body,enabled ? colors.secondary : colors.disabled,cue);
            if (msg == WM_PAINT) EndPaint(edit,&ps);
            return 0;
        }
    }
    return DefSubclassProc(edit,msg,wp,lp);
}

static void CreateControls(HWND hwnd) {
    auto add = [hwnd](int id, const wchar_t* type, const wchar_t* name, DWORD flags) {
        HWND child=CreateWindowExW(0, type, name, WS_CHILD | flags, 0, 0, 0, 0, hwnd, (HMENU)(INT_PTR)id, NULL, NULL);
        if (!wcscmp(type,L"BUTTON")) SetWindowSubclass(child,SettingsButtonProc,1,0);
        return child;
    };
    auto label = [&](int id, const wchar_t* name) { add(id, L"STATIC", name, SS_NOPREFIX | SS_CENTERIMAGE); };
    auto button = [&](int id, const wchar_t* name) { add(id, L"BUTTON", name, WS_TABSTOP | BS_PUSHBUTTON); };
    label(IDC_PAGE_TITLE, L"");
    label(IDC_PAGE_DESCRIPTION, L"");
    HWND search = add(IDC_SEARCH,L"EDIT",L"",WS_TABSTOP | WS_GROUP | ES_AUTOHSCROLL);
    SendMessageW(search,EM_LIMITTEXT,64,0);
    SendMessageW(search,EM_SETCUEBANNER,FALSE,(LPARAM)L"Find a setting");
    SetWindowSubclass(search,CueProc,1,(DWORD_PTR)&style);
    button(IDC_SEARCH_CLEAR,L"Clear search");
    HWND results = add(IDC_SEARCH_RESULTS,L"LISTBOX",L"",LBS_NOTIFY | LBS_OWNERDRAWFIXED | LBS_HASSTRINGS |
                       LBS_NOINTEGRALHEIGHT | WS_VSCROLL | WS_TABSTOP);
    for (HWND control : {search,results}) SetWindowSubclass(control,SearchProc,1,0);
    label(IDC_SEARCH_EMPTY,L"No matching settings");
    for (int i : sidebar)
        add(IDC_TAB_BTN_BASE + i, L"BUTTON", pages[i].title, BS_AUTORADIOBUTTON | (i == DashboardPage ? WS_GROUP | WS_TABSTOP : 0));
    add(IDC_BTN_ESSENTIALS, L"BUTTON", L"Essentials", WS_GROUP | WS_TABSTOP | BS_PUSHBUTTON);
    button(IDC_BTN_PERFORMANCE, L"Performance");
    button(IDC_BTN_ALL_READINGS, L"Standard readings");
    button(IDC_CUSTOMIZE,L"Readings and styles...");
    button(IDC_STATISTICS,L"Statistics...");
    button(IDC_PAUSE,L"Pause");
    button(IDC_RULES,L"Alert rules...");
    button(IDC_EVENTS,L"History and mute...");
    button(IDC_MANAGE_THEMES,L"Manage themes...");
    button(IDC_STYLE,L"Appearance...");
    button(IDC_AUTOMATION,L"Automation and shortcuts...");
    label(IDC_VERSION,L"TaskbarMonitor   " APP_VERSION_TEXT L"   \u00b7   Windows x64");
    add(IDC_DIAGNOSTICS,L"STATIC",L"",SS_LEFT | SS_NOPREFIX);
    button(IDC_UPDATE,L"Check for updates");
    button(IDC_CHANGELOG,L"Changelog");
    button(IDC_GITHUB,L"GitHub");
    HWND period = add(IDC_PERIOD,L"COMBOBOX",L"",WS_TABSTOP | CBS_DROPDOWNLIST | CBS_OWNERDRAWFIXED | CBS_HASSTRINGS);
    SetWindowSubclass(period,ComboProc,1,0);
    for (auto text : {L"1 minute",L"5 minutes",L"15 minutes",L"1 hour"}) SendMessageW(period,CB_ADDSTRING,0,(LPARAM)text);
    for (const auto& item : readings)
        add(item.id, L"BUTTON", item.name, BS_AUTOCHECKBOX | WS_TABSTOP | (item.id == IDC_CHK_NET ? WS_GROUP : 0));
    for (const auto& row : rows) {
        if (!row.label) {
            add(row.id, L"BUTTON", row.name, BS_AUTOCHECKBOX | WS_TABSTOP);
            continue;
        }
        label(row.label, row.name);
        if (IsTextField(row.id)) {
            bool signedValue = row.id == IDC_EDIT_OFFSETX || row.id == IDC_EDIT_OFFSETY;
            bool textValue = row.id == IDC_PROFILE_NAME;
            add(row.id, L"EDIT", L"", WS_TABSTOP | ES_AUTOHSCROLL | ((signedValue || textValue) ? 0 : ES_NUMBER));
        } else {
            HWND combo = add(row.id, L"COMBOBOX", NULL, WS_TABSTOP | WS_VSCROLL | WS_CLIPCHILDREN |
                CBS_OWNERDRAWFIXED | CBS_HASSTRINGS | (row.id == IDC_COMBO_FONT ? CBS_DROPDOWN | CBS_AUTOHSCROLL : CBS_DROPDOWNLIST));
            SetWindowSubclass(combo, ComboProc, 1, 0);
        }
    }
    label(IDC_LBL_PREVIEW, L"Preview with sample values");
    add(IDC_LBL_PREVIEW_SIZE, L"STATIC", L"", SS_RIGHT | SS_CENTERIMAGE | SS_NOPREFIX);
    label(IDC_LBL_COLOR_NOTE, L"");
    label(IDC_LBL_AUTOSTART_STATUS, L"");
    for (int i = 0; i < _countof(swatches); ++i) button(IDC_BTN_COL_LABEL + i, swatches[i]);
    label(IDC_LBL_SENSOR_NOTE, L"Windows may ask for administrator approval to read your sensors.");
    button(IDC_BTN_SENSOR_NOTICES, L"Source and licenses");
    button(IDC_BTN_SENSOR_TEST, L"Refresh sensors");
    add(IDC_LBL_SENSOR_STATUS, L"STATIC", L"", SS_LEFT | SS_NOPREFIX);
    button(IDC_BTN_SENSOR_ELEVATE, L"Enable sensor access");
    button(IDC_BTN_SENSOR_USE, L"Use detected readings");
    add(IDC_CHK_THEME_UI, L"BUTTON", L"Apply custom palette to Settings & Dashboard", BS_AUTOCHECKBOX | WS_TABSTOP);
    label(IDC_ALERT_NOTE, L"0 turns an alert off. Disk/battery alert at or below the limit. Temp alerts require measured sensors.");
    button(IDC_LOAD_PROFILE, L"Load profile");
    button(IDC_STORE_PROFILE, L"Store current");
    label(IDC_ORDER_LABEL, L"");
    for (int i = 0; i < Series::Count; ++i) {
        HWND tile = add(IDC_TILE + i, L"BUTTON", Series::titles[i], WS_TABSTOP | BS_PUSHBUTTON | WS_CLIPSIBLINGS);
        SetWindowSubclass(tile, TileProc, 1, 0);
    }
    add(IDC_UNSAVED, L"STATIC", L"Unsaved changes", SS_OWNERDRAW);
    add(IDC_SAVED, L"STATIC", L"Settings saved", SS_OWNERDRAW);
    button(IDC_UNDO, L"Undo");
    button(IDC_RESET_PAGE, L"Reset page");
    button(IDC_BTN_DEFAULTS, L"Reset all");
    button(IDC_BTN_APPLY, L"Apply");
    button(IDC_BTN_CANCEL, L"Cancel");
    button(IDC_BTN_SAVE, L"Save and close");
}

static int PaneRight(int right, int page) {
    // Leave a full-height preview beside the controls on a side taskbar.
    if (page > 3 || !IsSideTaskbar(g_taskbarEdge)) return right;
    return std::max(Px(224 + 464), right - Px(84));
}

static RECT DashboardBounds(HWND hwnd) {
    RECT client;
    GetClientRect(hwnd, &client);
    return {Px(224), Y(92), client.right - Px(28), client.bottom-Y(80)};
}

static void LayoutPageHeader(HWND hwnd, int right) {
    int width = right - Px(224);
    MoveWindow(GetDlgItem(hwnd,IDC_PAGE_TITLE),Px(224),Y(80)-Px(60),width-Px(g_currentTab == DashboardPage ? 326 : 292),Px(60)-Px(22),FALSE);
    MoveWindow(GetDlgItem(hwnd,IDC_PAGE_DESCRIPTION),Px(224),Y(80)-Px(22),width,Px(22),FALSE);
}

static RECT SearchBox() {
    return {Px(12),Y(85)-Px(16),Px(200),Y(85)+Px(16)};
}

static void LayoutSettingsControls(HWND hwnd, UINT dpi) {
    RECT client;
    GetClientRect(hwnd, &client);
    dpi = std::min({dpi, (UINT)MulDiv(client.right, 96, 760), (UINT)MulDiv(client.bottom, 96, 424)});
    if (!style.body || style.dpi != dpi) {
        style.SetDpi(hwnd, dpi, 28);
        if (s_logo) DestroyIcon(s_logo);
        s_logo = nullptr;
        LoadIconWithScaleDown(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(IDI_TASKBARMONITOR), Px(40), Px(40), &s_logo);
    }
    pageHeight = std::min(Px(680), int(client.bottom));
    SendDlgItemMessageW(hwnd,IDC_VERSION,WM_SETFONT,(WPARAM)style.strong,FALSE);
    SendDlgItemMessageW(hwnd, IDC_PAGE_TITLE, WM_SETFONT, (WPARAM)style.title, FALSE);
    SendDlgItemMessageW(hwnd, IDC_LBL_PREVIEW, WM_SETFONT, (WPARAM)style.strong, FALSE);
    for (int id : {IDC_LBL_AUTOSTART_STATUS, IDC_LBL_COLOR_NOTE, IDC_LBL_SENSOR_NOTE, IDC_LBL_PREVIEW_SIZE})
        SendDlgItemMessageW(hwnd, id, WM_SETFONT, (WPARAM)style.caption, FALSE);
    const int left = Px(224), end = client.right - Px(28);
    const int right = PaneRight(end, 0), w = right - left;
    auto place = [hwnd](int id, int x, int y, int width, int height) {
        MoveWindow(GetDlgItem(hwnd, id), x, y, width, height, FALSE);
    };
    LayoutPageHeader(hwnd,end);
    RECT search = SearchBox();
    place(IDC_SEARCH, Px(43), search.top + Px(6), Px(125), Px(20));
    place(IDC_SEARCH_CLEAR, Px(170), search.top + Px(2), Px(28), Px(28));
    int resultRows = std::max(1, Y(356)/Px(46));
    int resultHeight = Y(356)/resultRows;
    place(IDC_SEARCH_RESULTS, Px(12), Y(116), Px(188), resultHeight*resultRows);
    place(IDC_SEARCH_EMPTY, Px(22), Y(116), Px(178), Px(36));
    SendDlgItemMessageW(hwnd,IDC_SEARCH_RESULTS,LB_SETITEMHEIGHT,0,resultHeight);
    for (int i = 0; i < _countof(sidebar); ++i)
        place(IDC_TAB_BTN_BASE + sidebar[i], Px(12), Y(116 + i * 36), Px(188), Y(34));
    int presetStep = (w + Px(8)) / 3;
    for (int i = 0; i < 3; ++i)
        place(IDC_BTN_ESSENTIALS + i, left + i * presetStep, Y(108) - Px(16), presetStep - Px(8), Px(32));
    int step = (Y(346) - Y(132)) / 5, target = std::min(Px(36), step);
    place(IDC_CUSTOMIZE,left+w/2+Px(10),Y(132)+4*step+(step-target)/2,w/2-Px(20),target);
    SendDlgItemMessageW(hwnd,IDC_PERIOD,CB_SETITEMHEIGHT,0,Px(32));
    SendDlgItemMessageW(hwnd,IDC_PERIOD,CB_SETITEMHEIGHT,-1,Px(32)-6);
    int tools = Y(80)-Px(58);
    place(IDC_PERIOD,end-Px(314),tools,Px(114),Px(200));
    place(IDC_PAUSE,end-Px(192),tools,Px(82),Px(32));
    place(IDC_STATISTICS,end-Px(102),tools,Px(102),Px(32));
    place(IDC_MANAGE_THEMES,end-Px(140),tools,Px(140),Px(32));
    place(IDC_STYLE,end-Px(273),tools,Px(125),Px(32));
    place(IDC_AUTOMATION,end-Px(218),tools,Px(218),Px(32));
    int actionWidth=(end-left+Px(8))/3;
    place(IDC_VERSION,left+Px(16),Y(108),end-left-Px(32),Y(38));
    place(IDC_DIAGNOSTICS,left+Px(16),Y(160),end-left-Px(32),Y(194));
    place(IDC_UPDATE,left,Y(398),actionWidth-Px(8),Px(32));
    place(IDC_CHANGELOG,left+actionWidth,Y(398),actionWidth-Px(8),Px(32));
    place(IDC_GITHUB,left+2*actionWidth,Y(398),actionWidth-Px(8),Px(32));
    place(IDC_RULES,left,Y(397), (end-left-Px(8))/2,Px(32));
    place(IDC_EVENTS,left+(end-left+Px(8))/2,Y(397),(end-left-Px(8))/2,Px(32));
    for (int i = 0; i < _countof(readings); ++i)
        place(readings[i].id, left + Px(10) + (i / 5) * (w / 2),
              Y(132) + (step - target) / 2 + (i % 5) * step, w / 2 - Px(20), target);
    for (const auto& row : rows) {
        int center = row.center();
        int rowLeft = left, rowRight = PaneRight(end, row.page);
        RowBounds(row, left, rowRight, rowLeft, rowRight);
        if (!row.label) {
            int height = std::min(Y(48), Y(row.height()) - 2);
            place(row.id, rowLeft + Px(6), center - height / 2, rowRight - rowLeft - Px(12), height);
            continue;
        }
        int width = Px(row.width);
        if (row.id == IDC_COMBO_NETUNIT && w < Px(508)) width = Px(160);
        int pad = row.col >= 0 ? Px(12) : Px(16);
        int x = rowRight - pad - width;
        int labelX = rowLeft + (row.col >= 0 ? Px(38) : Px(52));
        if (row.id == IDC_COMBO_DRIVE) {
            labelX = left + Px(16);
            x = left + Px(64);
            width = std::max(Px(110), (w - Px(508)) / 2 + width);
        }
        if (row.id == IDC_COMBO_NETUNIT) labelX = x - Px(w < Px(508) ? 100 : 110);
        place(row.label, labelX, center - Px(16), x - labelX - Px(row.col >= 0 ? 6 : 8), Px(32));
        if (IsTextField(row.id)) {
            place(row.id, x + Px(10), center - Px(10), width - Px(20), Px(20));
        } else {
            HWND combo = GetDlgItem(hwnd, row.id);
            SendMessageW(combo, CB_SETITEMHEIGHT, 0, Px(32));
            SendMessageW(combo, CB_SETITEMHEIGHT, -1, Px(32) - 6);
            place(row.id, x, center - Px(16), width, Px(240));
            if (row.id == IDC_COMBO_FONT) {
                COMBOBOXINFO info = {sizeof(info)};
                if (GetComboBoxInfo(combo, &info))
                    MoveWindow(info.hwndItem, Px(12), Px(6), width - Px(48), Px(20), FALSE);
            }
        }
    }
    int caption = Y(IsSideTaskbar(g_taskbarEdge) ? 440 : 415) - Px(10);
    place(IDC_LBL_PREVIEW, left, caption, Px(194), Px(20));
    place(IDC_LBL_PREVIEW_SIZE, left + Px(198), caption, w - Px(198), Px(20));
    place(IDC_LBL_COLOR_NOTE, left, Y(276), w, Y(18));
    int swatchHeight = std::min(Px(28), Y(30));
    int swatchGap = Px(6);
    int swatchW = (w - swatchGap * 2) / 3;
    for (int i = 0; i < _countof(swatches); ++i)
        place(IDC_BTN_COL_LABEL + i, left + (i % 3) * (swatchW + swatchGap),
              Y(300 + (i / 3) * 34), swatchW, swatchHeight);
    int themeUiH = std::min(Px(26), Y(28));
    place(IDC_CHK_THEME_UI, left + Px(6), Y(372), w - Px(12), themeUiH);
    const int full = end - left;
    place(IDC_ALERT_NOTE, left, Y(340), full, Px(36));
    place(IDC_LOAD_PROFILE, left, Y(242)-Px(16), full/2-Px(4), Px(32));
    place(IDC_STORE_PROFILE, left+full/2+Px(4), Y(242)-Px(16), full/2-Px(4), Px(32));
    place(IDC_ORDER_LABEL, left, Y(265), full, Y(30));
    SendDlgItemMessageW(hwnd, IDC_ORDER_LABEL, WM_SETFONT, (WPARAM)style.caption, FALSE);
    if (g_currentTab == 7) LayoutTiles(hwnd);
    SendDlgItemMessageW(hwnd, IDC_ALERT_NOTE, WM_SETFONT, (WPARAM)style.caption, FALSE);
    place(IDC_LBL_AUTOSTART_STATUS, left + Px(52), Y(291), full - Px(68), Y(22));
    place(IDC_LBL_SENSOR_NOTE, left, Y(92), full, Y(28));
    place(IDC_BTN_SENSOR_NOTICES, left, Y(148) - Px(16), full / 2 - Px(4), Px(32));
    place(IDC_BTN_SENSOR_TEST, left + full / 2 + Px(4), Y(148) - Px(16), full / 2 - Px(4), Px(32));
    place(IDC_LBL_SENSOR_STATUS, left + Px(18), Y(192), full - Px(36), Y(108));
    place(IDC_BTN_SENSOR_ELEVATE, left, Y(408) - Px(16), full / 2 - Px(4), Px(32));
    place(IDC_BTN_SENSOR_USE, left + full / 2 + Px(4), Y(408) - Px(16), full / 2 - Px(4), Px(32));
    int footer = client.bottom - Y(34) - Px(16);
    place(IDC_UNSAVED, Px(14), footer, Px(130), Px(32));
    place(IDC_SAVED, Px(24), footer, Px(174), Px(32));
    place(IDC_UNDO, Px(146), footer, Px(56), Px(32));
    place(IDC_RESET_PAGE, left, footer, Px(102), Px(32));
    place(IDC_BTN_DEFAULTS, left+Px(110), footer, Px(88), Px(32));
    place(IDC_BTN_APPLY, end - Px(296), footer, Px(80), Px(32));
    place(IDC_BTN_CANCEL, end - Px(208), footer, Px(80), Px(32));
    place(IDC_BTN_SAVE, end - Px(120), footer, Px(120), Px(32));
    RedrawWindow(hwnd, NULL, NULL, RDW_INVALIDATE | RDW_ALLCHILDREN);
}

static void UpdatePositionControls(HWND hwnd, int alignment) {
    const bool side = IsSideTaskbar(g_taskbarEdge);
    HWND combo = GetDlgItem(hwnd, IDC_COMBO_ALIGN);
    SendMessageW(combo, CB_RESETCONTENT, 0, 0);
    for (auto name : {side ? L"Top" : L"Left", L"Next to system tray", L"Center", L"Custom coordinates"})
        SendMessageW(combo, CB_ADDSTRING, 0, (LPARAM)name);
    SendMessageW(combo, CB_SETCURSEL, alignment, 0);
    HWND rowsCombo = GetDlgItem(hwnd, IDC_COMBO_ROWS);
    if (side && GetFocus() == rowsCombo) SetFocus(combo);
    EnableWindow(rowsCombo, !side);
    SetDlgItemTextW(hwnd, IDC_LBL_OFFSETX, side ? L"Vertical offset (px)" : L"Horizontal offset (px)");
    SetDlgItemTextW(hwnd, IDC_LBL_OFFSETY, side ? L"Horizontal nudge (px)" : L"Vertical nudge (px)");
}

static void UpdateSensorStatus(HWND hWnd);

static void ShowDiagnostics(HWND hwnd) {
    auto active=MonitoringConfig();
    auto sensor=GetHardwareSensorStatus();
    ULONGLONG at=0;
    GetLatestMetrics(nullptr,&at);
    PROCESS_MEMORY_COUNTERS memory{sizeof(memory)};
    GetProcessMemoryInfo(GetCurrentProcess(),&memory,sizeof(memory));
    wchar_t text[640];
    swprintf_s(text,L"Monitoring: %ls%ls\nRefresh interval: %d ms\nLast sample: %ls\n"
        L"Hardware sensors: %ls\nCPU: %ls\nGPU: %ls\nMemory in use: %.1f MiB   \u00b7   Display scale: %d%%",
        active.activeProfile>=0 ? active.profileNames[active.activeProfile] : L"Custom",g_autoProfile>=0 ? L" (automatic)" : L"",
        active.refreshRateMs,at ? (std::to_wstring((GetTickCount64()-at)/1000)+L" s ago").c_str() : L"Waiting for data",
        !active.useLibreHardware ? L"Disabled" : sensor.running ? L"Running" : sensor.checked ? L"Unavailable" : L"Waiting for data",
        sensor.cpuSource.empty()?L"No measured source":sensor.cpuSource.c_str(),sensor.gpuSource.empty()?L"No measured source":sensor.gpuSource.c_str(),
        memory.WorkingSetSize/1048576.,MulDiv(ui::WindowDpi(hwnd),100,96));
    SetDlgItemTextW(hwnd,IDC_DIAGNOSTICS,text);
}

static void ShowTabControls(HWND hwnd, int page) {
    // WM_SETREDRAW also changes WS_VISIBLE. Leave the initial, hidden window alone.
    const bool visible = IsWindowVisible(hwnd);
    if (visible) SendMessageW(hwnd,WM_SETREDRAW,FALSE,0);
    if (g_currentTab == 7) StopTileMotion(hwnd);
    g_currentTab = page;
    RECT client;
    GetClientRect(hwnd,&client);
    LayoutPageHeader(hwnd,client.right-Px(28));
    auto show = [hwnd](int id, bool showChild) {
        HWND child = GetDlgItem(hwnd,id);
        if (bool(GetWindowLongPtrW(child,GWL_STYLE) & WS_VISIBLE) != showChild)
            ShowWindow(child,showChild ? SW_SHOWNA : SW_HIDE);
    };
    SetDlgItemTextW(hwnd, IDC_PAGE_TITLE, pages[page].title);
    SetDlgItemTextW(hwnd, IDC_PAGE_DESCRIPTION, page == 1 && IsSideTaskbar(g_taskbarEdge)
        ? L"Readings stack on side taskbars. Rows apply at the top and bottom." : pages[page].description);
    for (int id : {IDC_PAGE_TITLE, IDC_PAGE_DESCRIPTION, IDC_SEARCH, IDC_RESET_PAGE, IDC_BTN_DEFAULTS, IDC_BTN_APPLY, IDC_BTN_CANCEL, IDC_BTN_SAVE}) show(id, true);
    bool searching = GetWindowTextLengthW(GetDlgItem(hwnd,IDC_SEARCH)) != 0;
    for (int i = 0; i < _countof(pages); ++i) show(IDC_TAB_BTN_BASE + i, !searching);
    CheckRadioButton(hwnd, IDC_TAB_0, IDC_TAB_LAST, IDC_TAB_BTN_BASE + page);
    show(IDC_ALERT_NOTE, page == 6);
    show(IDC_CUSTOMIZE,page == 0 || page == 2);
    show(IDC_PERIOD,page == DashboardPage);
    show(IDC_STATISTICS,page == DashboardPage);
    show(IDC_PAUSE,page == DashboardPage);
    for (int id : {IDC_VERSION,IDC_DIAGNOSTICS,IDC_UPDATE,IDC_CHANGELOG,IDC_GITHUB}) show(id,page==AboutPage);
    show(IDC_RESET_PAGE,page!=AboutPage);
    if (page == AboutPage) { ShowDiagnostics(hwnd); SetTimer(hwnd,3,2000,nullptr); }
    else KillTimer(hwnd,3);
    show(IDC_AUTOMATION,page == 4 || page == 7);
    if (page != DashboardPage) SetDlgItemTextW(hwnd,IDC_PAUSE,L"Pause");
    show(IDC_RULES,page == 6);
    show(IDC_EVENTS,page == 6);
    for (int id : {IDC_LOAD_PROFILE, IDC_STORE_PROFILE, IDC_ORDER_LABEL}) show(id, page == 7);
    if (page == 7) LayoutTiles(hwnd);
    else for (int i = 0; i < Series::Count; ++i) show(IDC_TILE + i, false);
    SetDashboardPage(page == DashboardPage ? hwnd : nullptr, DashboardBounds(hwnd));
    if (page == 5) UpdateSensorStatus(hwnd);
    for (int id = IDC_BTN_ESSENTIALS; id <= IDC_BTN_ALL_READINGS; ++id) show(id, page == 0);
    for (const auto& item : readings) show(item.id, page == 0);
    for (const auto& row : rows) {
        if (row.label) show(row.label, row.page == page);
        show(row.id, row.page == page);
    }
    show(IDC_LBL_PREVIEW, page <= 3);
    show(IDC_LBL_PREVIEW_SIZE, page <= 3);
    show(IDC_LBL_COLOR_NOTE, page == 3);
    show(IDC_MANAGE_THEMES, page == 3);
    show(IDC_STYLE,page == 3);
    show(IDC_CHK_THEME_UI, page == 3);
    for (int id = IDC_BTN_COL_LABEL; id <= IDC_BTN_COL_BG; ++id) show(id, page == 3);
    show(IDC_LBL_AUTOSTART_STATUS, page == 4);
    for (int id : {IDC_LBL_SENSOR_NOTE, IDC_BTN_SENSOR_NOTICES, IDC_BTN_SENSOR_TEST, IDC_LBL_SENSOR_STATUS,
                   IDC_BTN_SENSOR_ELEVATE, IDC_BTN_SENSOR_USE}) show(id, page == 5);
    if (visible) SendMessageW(hwnd,WM_SETREDRAW,TRUE,0);
    if (GetFocus() && IsChild(hwnd, GetFocus()) && !IsWindowVisible(GetFocus())) SetFocus(GetDlgItem(hwnd, IDC_TAB_BTN_BASE + page));
    RedrawWindow(hwnd, NULL, NULL, RDW_INVALIDATE | RDW_ALLCHILDREN);
}

static void UpdateMetricControls(HWND hwnd) {
    EnableWindow(GetDlgItem(hwnd, IDC_COMBO_DRIVE), IsDlgButtonChecked(hwnd, IDC_CHK_DISK) || (selection & (Series::bit(Series::DiskRead)|Series::bit(Series::DiskWrite))));
    bool netOn = IsDlgButtonChecked(hwnd, IDC_CHK_NET) == BST_CHECKED;
    EnableWindow(GetDlgItem(hwnd, IDC_COMBO_NETUNIT), netOn);
    EnableWindow(GetDlgItem(hwnd, IDC_COMBO_NETADAPTER), netOn || (selection & (Series::bit(Series::Received)|Series::bit(Series::Sent))));
}

struct SearchHit { int page, control, reading; };
static std::vector<SearchHit> matches;
static void EditReadings(HWND hwnd, int reading);

static void SearchSettings(HWND hwnd) {
    wchar_t query[65];
    int length = GetDlgItemTextW(hwnd,IDC_SEARCH,query,_countof(query));
    HWND results = GetDlgItem(hwnd,IDC_SEARCH_RESULTS);
    SendMessageW(results,LB_RESETCONTENT,0,0);
    matches.clear();
    CharLowerBuffW(query,length);
    std::vector<const wchar_t*> words;
    wchar_t* context = nullptr;
    for (auto word = wcstok_s(query,L" \t",&context); word; word = wcstok_s(nullptr,L" \t",&context))
        words.push_back(word);
    auto add = [&](int page,int control,const wchar_t* name,const wchar_t* extra = L"",int reading = -1) {
        std::wstring text = std::wstring(name) + L" " + pages[page].title + L" " + extra;
        CharLowerBuffW(text.data(),DWORD(text.size()));
        for (const auto& word : words) if (text.find(word) == std::wstring::npos) return;
        if (SendMessageW(results,LB_ADDSTRING,0,(LPARAM)name) >= 0) matches.push_back({page,control,reading});
    };
    if (!words.empty()) {
        for (int page : sidebar) add(page,IDC_TAB_BTN_BASE+page,pages[page].title);
        for (const auto& item : readings) add(0,item.id,item.name);
        add(0,IDC_CUSTOMIZE,L"Readings and styles",L"display mode classic compact mini graphs rotating pairs interval hover details tooltips fahrenheit units decimals icons labels highlight");
        for (int i=0;i<Series::Count;++i) add(0,IDC_CUSTOMIZE,Series::titles[i],Series::labels[i],i);
        for (const auto& row : rows) {
            const wchar_t* extra = L"";
            if (row.id == IDC_ALERT_CPU_TEMP || row.id == IDC_ALERT_GPU_TEMP) extra = L"alerts warning limits temperature";
            else if (row.page == 6) extra = L"alerts warning limits";
            else if (row.id == IDC_CHK_CLICKTHROUGH) extra = L"click-through";
            else if (row.id == IDC_CHK_HOTKEYS) extra = L"keyboard shortcuts ctrl alt";
            else if (row.id == IDC_CHK_AUTOSTART) extra = L"startup autostart";
            else if (row.id == IDC_COMBO_SETTINGSTHEME) extra = L"light dark windows";
            else if (row.page == 2) extra = L"font";
            else if (row.id == IDC_COMBO_ALIGN) extra = L"position center left tray coordinates";
            add(row.page,row.id,row.name,extra);
        }
        add(0,IDC_BTN_ESSENTIALS,L"Essentials",L"preset");
        add(0,IDC_BTN_PERFORMANCE,L"Performance",L"preset");
        add(0,IDC_BTN_ALL_READINGS,L"Standard readings",L"preset all readings");
        add(3,IDC_MANAGE_THEMES,L"Manage themes",L"import export save rename delete palette");
        add(3,IDC_STYLE,L"Taskbar appearance",L"opacity corner radius gradient graphs import export preset");
        add(3,IDC_CHK_THEME_UI,L"Apply custom palette",L"settings dashboard");
        for (int i=0; i<_countof(swatches); ++i) add(3,IDC_BTN_COL_LABEL+i,swatches[i],L"color hex rgb");
        add(5,IDC_BTN_SENSOR_TEST,L"Refresh sensors",L"test");
        add(5,IDC_BTN_SENSOR_ELEVATE,L"Sensor access",L"administrator driver pawnio");
        add(5,IDC_BTN_SENSOR_USE,L"Use detected readings");
        add(5,IDC_BTN_SENSOR_NOTICES,L"Source and licenses");
        add(6,IDC_RULES,L"Alert rules",L"critical limits quiet hours recovery sustain notifications sensor loss");
        add(6,IDC_EVENTS,L"History and mute",L"alerts log notifications");
        add(AboutPage,IDC_UPDATE,L"Check for updates",L"version download diagnostics");
        add(AboutPage,IDC_GITHUB,L"GitHub");
        add(AboutPage,IDC_CHANGELOG,L"Changelog",L"releases");
        add(4,IDC_AUTOMATION,L"Automation and shortcuts",L"adaptive refresh hotkeys automatic profiles app gaming battery idle full screen fullscreen minimize tray");
        add(7,IDC_STORE_PROFILE,L"Store current",L"save order layout");
        std::wstring names = std::wstring(profileNames[0]) + L" " + profileNames[1] + L" " + profileNames[2];
        add(7,IDC_LOAD_PROFILE,L"Load profile",names.c_str());
        add(DashboardPage,IDC_PERIOD,L"History range",L"minutes hour");
        add(DashboardPage,IDC_STATISTICS,L"Statistics",L"min max average charts session");
    }
    for (int page : sidebar) ShowWindow(GetDlgItem(hwnd,IDC_TAB_BTN_BASE+page),length ? SW_HIDE : SW_SHOWNA);
    ShowWindow(GetDlgItem(hwnd,IDC_SEARCH_CLEAR),length ? SW_SHOWNA : SW_HIDE);
    ShowWindow(GetDlgItem(hwnd,IDC_SEARCH_EMPTY),length && matches.empty() ? SW_SHOWNA : SW_HIDE);
    ShowWindow(results,matches.empty() ? SW_HIDE : SW_SHOWNA);
    if (!matches.empty()) SendMessageW(results,LB_SETCURSEL,0,0);
}

static void OpenSearchHit(HWND hwnd) {
    int index = int(SendDlgItemMessageW(hwnd,IDC_SEARCH_RESULTS,LB_GETCURSEL,0,0));
    if (index < 0 || index >= int(matches.size())) return;
    auto hit = matches[index];
    SetDlgItemTextW(hwnd,IDC_SEARCH,L"");
    ShowTabControls(hwnd,hit.page);
    HWND target = GetDlgItem(hwnd,hit.control);
    if (!IsWindowEnabled(target)) {
        int fallback = hit.page == 3 ? IDC_COMBO_THEME : hit.page == 5 ? IDC_CHK_HARDWARE_SENSORS :
            hit.control == IDC_COMBO_DRIVE ? IDC_CHK_DISK : hit.control == IDC_COMBO_NETUNIT ? IDC_CHK_NET : IDC_TAB_BTN_BASE+hit.page;
        target = GetDlgItem(hwnd,fallback);
    }
    SendMessageW(hwnd,WM_CHANGEUISTATE,MAKEWPARAM(UIS_CLEAR,UISF_HIDEFOCUS),0);
    SetFocus(target);
    if (hit.control == IDC_CUSTOMIZE) EditReadings(hwnd,std::max(0,hit.reading));
    else if (hit.control == IDC_RULES || hit.control == IDC_EVENTS || hit.control == IDC_STATISTICS || hit.control == IDC_MANAGE_THEMES || hit.control == IDC_STYLE || hit.control == IDC_AUTOMATION)
        SendMessageW(target,BM_CLICK,0,0);
}

static LRESULT CALLBACK SearchProc(HWND control,UINT msg,WPARAM wp,LPARAM lp,UINT_PTR,DWORD_PTR) {
    HWND hwnd = GetParent(control);
    HWND results = GetDlgItem(hwnd,IDC_SEARCH_RESULTS);
    bool list = control == results;
    if (msg == WM_GETDLGCODE && (wp == VK_RETURN || wp == VK_ESCAPE || wp == VK_UP || wp == VK_DOWN))
        return DLGC_WANTMESSAGE;
    if (msg == WM_KEYDOWN) {
        if (wp == VK_RETURN) { OpenSearchHit(hwnd); return 0; }
        if (wp == VK_ESCAPE) {
            SetDlgItemTextW(hwnd,IDC_SEARCH,L"");
            SetFocus(GetDlgItem(hwnd,IDC_SEARCH));
            return 0;
        }
        if (!list && (wp == VK_UP || wp == VK_DOWN)) return SendMessageW(results,msg,wp,lp);
    }
    if (msg == WM_CHAR && (wp == VK_RETURN || wp == VK_ESCAPE)) return 0;
    if (list && msg == WM_LBUTTONUP && GetCapture() == control) {
        auto item = SendMessageW(control,LB_ITEMFROMPOINT,0,lp);
        DefSubclassProc(control,msg,wp,lp);
        if (!HIWORD(item) && LOWORD(item) < matches.size()) OpenSearchHit(hwnd);
        return 0;
    }
    return DefSubclassProc(control,msg,wp,lp);
}

static void DrawSearchHit(const DRAWITEMSTRUCT& draw) {
    if (draw.itemID >= matches.size()) return;
    auto hit = matches[draw.itemID];
    wchar_t name[128];
    SendMessageW(draw.hwndItem,LB_GETTEXT,draw.itemID,(LPARAM)name);
    RECT r = draw.rcItem;
    bool selected = draw.itemState & ODS_SELECTED;
    ui::Fill(draw.hDC,r,style.window);
    InflateRect(&r,0,-1);
    if (selected) ui::Box(draw.hDC,r,Px(4),style.selected);
    const bool contrast = selected && style.highContrast;
    int mid = (r.top+r.bottom)/2;
    ui::Text(draw.hDC,{Px(10),r.top+Px(2),r.right-Px(4),mid+Px(2)},style.body,
             contrast ? style.onAccent : style.text,name);
    const wchar_t* location = hit.control == IDC_TAB_BTN_BASE+hit.page ? L"Open page" :
                              hit.reading >= 0 ? L"Readings and styles" : pages[hit.page].title;
    ui::Text(draw.hDC,{Px(10),mid,r.right-Px(4),r.bottom-Px(1)},style.caption,
             contrast ? style.onAccent : style.secondary,location);
    if (draw.itemState & ODS_FOCUS) style.Focus(draw.hDC,r,draw.hwndItem,contrast ? style.onAccent : style.accent);
}

static void ShowProfileValues(HWND hwnd, const MonitorConfig& config) {
    activeProfileIndex = config.activeProfile;
    selection = config.selection;
    rules.critical = config.rules.critical;
    order = config.order;
    for (const auto& item : readings)
        CheckDlgButton(hwnd, item.id, config.*item.visible ? BST_CHECKED : BST_UNCHECKED);
    SetDlgItemInt(hwnd, IDC_EDIT_RATE, config.refreshRateMs, FALSE);
    SendDlgItemMessageW(hwnd, IDC_COMBO_ROWS, CB_SETCURSEL, config.rowMode, 0);
    for (size_t i = 0; i < Alert::Count; ++i)
        SetDlgItemInt(hwnd, alertIds[i], config.alerts[i], FALSE);
    UpdateMetricControls(hwnd);
    if (g_currentTab == 7) LayoutTiles(hwnd);
    else InvalidateRect(hwnd, nullptr, FALSE);
}

void RefreshProfileSettings() {
    HWND hwnd = g_hSettingsWnd;
    if (!IsWindow(hwnd) || g_config.activeProfile < 0) return;
    CommitProfileName(hwnd, selectedProfile);
    selectedProfile = g_config.activeProfile;
    SendDlgItemMessageW(hwnd, IDC_PROFILE, CB_SETCURSEL, selectedProfile, 0);
    SetDlgItemTextW(hwnd, IDC_PROFILE_NAME, profileNames[selectedProfile]);
    ShowProfileValues(hwnd, g_config);
    UpdateUnsavedLabel(hwnd);
}

static MonitorConfig ReadSettings(HWND hwnd) {
    MonitorConfig config = g_config;
    config.selection = selection;
    config.appearance = appearance;
    config.visuals = visuals;
    config.automation = automation;
    config.rules = rules;
    int period = int(SendDlgItemMessageW(hwnd,IDC_PERIOD,CB_GETCURSEL,0,0));
    if (period >= 0 && period < 4) config.historyMinutes = periods[period];
    auto checked = [hwnd](int id) { return IsDlgButtonChecked(hwnd, id) == BST_CHECKED; };
    auto selected = [hwnd](int id) { return int(SendDlgItemMessageW(hwnd, id, CB_GETCURSEL, 0, 0)); };
    auto number = [hwnd](int id) { return int(GetDlgItemInt(hwnd, id, nullptr, TRUE)); };
    for (const auto& item : readings) config.*item.visible = checked(item.id);
    config.showDividers = checked(IDC_CHK_DIVIDERS);
    config.transparentBg = checked(IDC_CHK_TRANS_BG);
    config.autoContrast = checked(IDC_CHK_AUTOCONTRAST);
    config.clickThrough = checked(IDC_CHK_CLICKTHROUGH);
    config.useLibreHardware = checked(IDC_CHK_HARDWARE_SENSORS);
    if (config.useLibreHardware != g_config.useLibreHardware) config.temperatureChoiceMade = true;
    config.settingsTheme = g_settingsThemeMode;
    config.autoUpdate = checked(IDC_CHK_AUTOUPDATE);
    config.hotkeysEnabled = checked(IDC_CHK_HOTKEYS);
    config.themeSettingsUi = checked(IDC_CHK_THEME_UI);
    config.order = order;
    config.profiles = profiles;
    config.profileAlerts = profileAlerts;
    config.activeProfile = activeProfileIndex;
    for (int i = 0; i < 3; ++i) wcscpy_s(config.profileNames[i], profileNames[i]);
    if (selectedProfile >= 0 && selectedProfile < 3) {
        wchar_t name[32] = {};
        if (GetDlgItemTextW(hwnd, IDC_PROFILE_NAME, name, _countof(name)) || GetDlgItem(hwnd, IDC_PROFILE_NAME))
            TrimProfileName(name, selectedProfile, config.profileNames[selectedProfile]);
    }
    int display = selected(IDC_DISPLAY);
    if (display >= 0 && display < (int)displays.size()) wcscpy_s(config.display, displays[display].c_str());
    int adapter = selected(IDC_COMBO_NETADAPTER);
    if (adapter >= 0 && adapter < (int)adapters.size()) wcscpy_s(config.netAdapter, adapters[adapter].c_str());
    for (size_t i = 0; i < Alert::Count; ++i)
        config.alerts[i] = std::clamp(number(alertIds[i]), 0, Alert::maximum[i]);
    config.alertCooldownSec = std::clamp(number(IDC_ALERT_COOLDOWN), 0, 3600);

    wchar_t drive[32];
    if (GetDlgItemTextW(hwnd, IDC_COMBO_DRIVE, drive, _countof(drive))) config.targetDrive[0] = drive[0];
    config.netUnit = selected(IDC_COMBO_NETUNIT);
    config.alignment = selected(IDC_COMBO_ALIGN);
    config.rowMode = selected(IDC_COMBO_ROWS);
    config.themeMode = selected(IDC_COMBO_THEME);
    config.offsetX = number(IDC_EDIT_OFFSETX);
    config.offsetY = number(IDC_EDIT_OFFSETY);
    config.itemSpacing = std::clamp(number(IDC_EDIT_SPACING), 0, 100);
    config.fontSize = std::clamp(number(IDC_EDIT_FONTSIZE), 1, 24);
    config.refreshRateMs = std::clamp(number(IDC_EDIT_RATE), 100, 10000);
    if (!GetDlgItemTextW(hwnd, IDC_COMBO_FONT, config.fontFamily, _countof(config.fontFamily)))
        wcscpy_s(config.fontFamily, L"Segoe UI Variable Display");
    int weight = selected(IDC_COMBO_FONTWEIGHT);
    config.fontWeight = weight == 3 ? FW_BOLD : weight == 2 ? FW_SEMIBOLD : weight == 1 ? FW_MEDIUM : FW_NORMAL;
    config.colLabel = s_colLabel;
    config.colValue = s_colValue;
    config.colNetUp = s_colNetUp;
    config.colNetDown = s_colNetDown;
    config.colDivider = s_colDivider;
    config.colBackground = s_colBg;
    return config;
}

// Compare the values Apply would save, ignoring padding and unused string capacity.
static bool SameSettings(const MonitorConfig& a, const MonitorConfig& b) {
    if (!(a.visuals == b.visuals) || !(a.automation == b.automation)) return false;
    for (const auto& item : readings) if (a.*item.visible != b.*item.visible) return false;
    for (size_t i = 0; i < a.profiles.size(); ++i) {
        const auto& x = a.profiles[i];
        const auto& y = b.profiles[i];
        if (wcscmp(a.profileNames[i], b.profileNames[i]) || x.visible != y.visible || x.rows != y.rows ||
            x.interval != y.interval || x.order != y.order || x.selection != y.selection || x.critical != y.critical) return false;
    }
    for (int i = 0; i < Series::Count; ++i) {
        const auto& x = a.appearance.reading[i];
        const auto& y = b.appearance.reading[i];
        if (wcscmp(x.label, y.label) || x.color != y.color || x.decimals != y.decimals || x.labelMode != y.labelMode ||
            x.warning != y.warning || x.hideUnits != y.hideUnits || x.low != y.low) return false;
    }
    auto values = [](const MonitorConfig& c) {
        const auto& r = c.rules;
        const auto& s = c.appearance;
        return std::tie(c.order, c.selection, c.activeProfile, c.profileAlerts, c.alerts, c.alertCooldownSec,
                        r.critical, r.sustain, r.quietStart, r.quietEnd, r.recovery, r.sensorLoss,
                        s.mode, s.rotationSec, s.fahrenheit, s.tooltips, c.historyMinutes, c.targetDrive[0],
                        c.alignment, c.rowMode, c.offsetX, c.offsetY, c.itemSpacing, c.showDividers,
                        c.fontSize, c.fontWeight, c.refreshRateMs, c.netUnit, c.clickThrough, c.useLibreHardware,
                        c.autoUpdate, c.hotkeysEnabled, c.themeMode, c.settingsTheme, c.themeSettingsUi,
                        c.transparentBg, c.autoContrast, c.colLabel, c.colValue, c.colNetUp, c.colNetDown,
                        c.colDivider, c.colBackground);
    };
    return values(a) == values(b) && !wcscmp(a.fontFamily,b.fontFamily) && !wcscmp(a.display,b.display) &&
           !_wcsicmp(a.netAdapter,b.netAdapter);
}

static bool HasUnsavedChanges(HWND hwnd) {
    return s_autostartCheckboxDirty || themes != savedThemes || !SameSettings(ReadSettings(hwnd), g_config);
}

static void ShowUnsavedLabel(HWND hwnd, bool changed) {
    HWND label = GetDlgItem(hwnd, IDC_UNSAVED);
    if (bool(GetWindowLongPtrW(label, GWL_STYLE) & WS_VISIBLE) == changed) return;
    if (HWND note = GetDlgItem(hwnd, IDC_DIALOG_NOTE)) ShowWindow(note, changed ? SW_HIDE : SW_SHOWNA);
    if (HWND undo = GetDlgItem(hwnd, IDC_UNDO)) {
        if (!changed && GetFocus() == undo) SetFocus(GetDlgItem(hwnd, hwnd == g_hSettingsWnd ? IDC_BTN_APPLY : IDOK));
        ShowWindow(undo, changed ? SW_SHOWNA : SW_HIDE);
    }
    ShowWindow(label, changed ? SW_SHOWNA : SW_HIDE);
    if (changed) NotifyWinEvent(EVENT_OBJECT_LIVEREGIONCHANGED, label, OBJID_CLIENT, CHILDID_SELF);
}

static void UpdateUnsavedLabel(HWND hwnd) {
    bool changed = HasUnsavedChanges(hwnd);
    if (changed) {
        KillTimer(hwnd, SavedTimer);
        ShowWindow(GetDlgItem(hwnd, IDC_SAVED), SW_HIDE);
    }
    ShowUnsavedLabel(hwnd, changed);
}

static void DrawUnsavedLabel(const DRAWITEMSTRUCT& draw, const ui::Style& colors) {
    RECT r = draw.rcItem;
    ui::Fill(draw.hDC, r, colors.window);
    bool saved = draw.CtlID == IDC_SAVED;
    COLORREF ink = saved ? (colors.dark ? RGB(108,203,144) : RGB(15,112,54)) :
                           (colors.dark ? RGB(255,205,92) : RGB(137,79,0));
    COLORREF icon = colors.highContrast ? colors.text : Readable(ink, ui::Luminance(colors.window));
    ui::Text(draw.hDC, {r.left, r.top, r.left + colors.px(20), r.bottom}, colors.icons, icon, saved ? L"\xe73e" : L"\xe7ba", DT_CENTER);
    r.left += colors.px(25);
    wchar_t text[80];
    GetWindowTextW(draw.hwndItem, text, _countof(text));
    ui::Text(draw.hDC, r, saved ? colors.strong : colors.caption, colors.text, text);
}

static RECT PreviewBounds(int left, int right, int end) {
    return IsSideTaskbar(g_taskbarEdge) ? RECT{right + Px(12), Y(92), end + Px(12), Y(480)}
                                        : RECT{left, Y(430), right, Y(480)};
}

static void DrawPreview(HWND hwnd, HDC dc, int left, int right, int end) {
    const bool side = IsSideTaskbar(g_taskbarEdge);
    RECT bounds = PreviewBounds(left, right, end);
    auto size = RenderPreview(g_hOwnerWnd, dc, bounds, ReadSettings(hwnd));
    if (side) {
        InflateRect(&bounds, 1, 1);
        SetDCBrushColor(dc, style.edge);
        FrameRect(dc, &bounds, (HBRUSH)GetStockObject(DC_BRUSH));
    }
    wchar_t note[96], previous[96] = {};
    if (!size.rows) {
        ui::Box(dc, bounds, Px(4), style.card, style.edge);
        if (!side) ui::Text(dc, bounds, style.body, style.text, L"Select a reading in Metrics to show it here.", DT_CENTER);
        wcscpy_s(note, side ? L"Select a reading in Metrics" : L"No readings selected");
    } else if (side) {
        auto edge = g_taskbarEdge == TaskbarEdge::Left ? L"Left" : L"Right";
        if (g_availableLength >= 0 && size.height > g_availableLength)
            swprintf_s(note, L"%ls: %d px tall, only %d px free", edge, size.height, g_availableLength);
        else swprintf_s(note, L"%ls taskbar: %d px wide, %d px tall", edge, size.width, size.height);
    } else {
        auto edge = g_taskbarEdge == TaskbarEdge::Top ? L"Top" : L"Bottom";
        if (g_availableLength >= 0 && size.width > g_availableLength)
            swprintf_s(note, L"%ls: %d px wide, only %d px free", edge, size.width, g_availableLength);
        else swprintf_s(note, L"%ls taskbar: %d %ls, %d px wide", edge, size.rows, size.rows == 1 ? L"row" : L"rows", size.width);
    }
    GetDlgItemTextW(hwnd, IDC_LBL_PREVIEW_SIZE, previous, _countof(previous));
    if (wcscmp(note, previous)) SetDlgItemTextW(hwnd, IDC_LBL_PREVIEW_SIZE, note);
}

static RECT NumberBox(int right, const Row& row) {
    int y = row.center() - Px(16);
    int pad = row.col >= 0 ? 12 : 16;
    return {right - Px(row.width + pad), y, right - Px(pad), y + Px(32)};
}

static void InvalidateFieldBox(HWND hwnd, int id) {
    RECT client;
    GetClientRect(hwnd, &client);
    const int left = Px(224), right = PaneRight(client.right - Px(28), g_currentTab);
    for (const auto& row : rows) {
        if (row.page != g_currentTab || row.id != id) continue;
        int rowLeft = left, rowRight = right;
        RowBounds(row, left, right, rowLeft, rowRight);
        RECT box = NumberBox(rowRight, row);
        InflateRect(&box, Px(2), Px(2));
        InvalidateRect(hwnd, &box, FALSE);
        return;
    }
}

static void InvalidatePreview(HWND hwnd) {
    if (g_currentTab > 3) return;
    RECT client;
    GetClientRect(hwnd, &client);
    const int left = Px(224), end = client.right - Px(28), right = PaneRight(end, g_currentTab);
    RECT bounds = PreviewBounds(left, right, end);
    InflateRect(&bounds, Px(2), Px(2));
    InvalidateRect(hwnd, &bounds, FALSE);
}

static void DrawPage(HWND hwnd, HDC dc, const RECT* clip = nullptr) {
    RECT client;
    GetClientRect(hwnd, &client);
    const int left = Px(224), end = client.right - Px(28), right = PaneRight(end, g_currentTab);
    ui::Fill(dc, client, style.window);
    HICON icon = s_logo ? s_logo : (HICON)GetClassLongPtrW(hwnd, GCLP_HICON);
    int brand = Y(35);
    DrawIconEx(dc, Px(19), brand-Px(18), icon, Px(36), Px(36), 0, NULL, DI_NORMAL);
    ui::Text(dc, {Px(64), brand-Px(20), Px(208), brand}, style.strong, style.text, L"TaskbarMonitor");
    ui::Text(dc, {Px(64), brand, Px(208), brand+Px(18)}, style.caption, style.secondary, L"Settings");
    RECT search = SearchBox();
    bool focus = GetFocus() == GetDlgItem(hwnd, IDC_SEARCH);
    ui::Box(dc,search,Px(5),style.control,style.edge);
    ui::Text(dc,{Px(17),search.top,Px(39),search.bottom},style.symbols,style.secondary,L"\xe721",DT_CENTER);
    ui::Fill(dc,{search.left+Px(2),search.bottom-(focus ? Px(2) : 1),search.right-Px(2),search.bottom},focus ? style.accent : style.stroke);
    auto card = [&](int cLeft, int cRight, int top, int bottom) {
        COLORREF border = style.highContrast || !style.dark ? style.edge : style.window;
        ui::Box(dc, {cLeft, Y(top), cRight, Y(bottom)}, Px(5), style.card, border);
    };
    if (g_currentTab == 0) card(left, right, 132, 346);
    if (g_currentTab == 5) card(left, right, 180, 310);
    if (g_currentTab == AboutPage) card(left,right,92,370);
    for (const auto& row : rows) {
        if (row.page != g_currentTab) continue;
        int rowLeft = left, rowRight = right;
        RowBounds(row, left, right, rowLeft, rowRight);
        if (row.id != IDC_COMBO_NETUNIT) card(rowLeft, rowRight, row.top, row.top + (row.id == IDC_CHK_AUTOSTART ? 76 : row.height()));
        if (!row.label || !row.icon) continue;
        const wchar_t* glyph = row.icon;
        if (IsSideTaskbar(g_taskbarEdge) && row.id == IDC_EDIT_OFFSETX) glyph = L"\xe745";
        if (IsSideTaskbar(g_taskbarEdge) && row.id == IDC_EDIT_OFFSETY) glyph = L"\xe746";
        int iconX = rowLeft + (row.col >= 0 ? Px(12) : Px(16));
        ui::Text(dc, {iconX, Y(row.top), iconX + Px(20), Y(row.top + row.height())}, style.icons, style.text, glyph, DT_CENTER);
        if (IsTextField(row.id)) {
            bool focused = GetFocus() == GetDlgItem(hwnd, row.id);
            RECT box = NumberBox(rowRight, row);
            ui::Box(dc, box, Px(4), style.control, style.edge);
            RECT line = {box.left + Px(2), box.bottom - (focused ? Px(2) : 1), box.right - Px(2), box.bottom};
            ui::Fill(dc, line, focused ? style.accent : style.stroke);
        }
    }
    auto visible = [clip](RECT r) {
        RECT tmp;
        return !clip || IntersectRect(&tmp, clip, &r);
    };
    if (g_currentTab <= 3) {
        RECT pb = PreviewBounds(left, right, end);
        InflateRect(&pb, Px(2), Px(2));
        if (visible(pb)) DrawPreview(hwnd, dc, left, right, end);
    }
    RECT preview = DraftBounds(hwnd);
    if (g_currentTab == 7 && visible(preview)) {
        auto draft = ReadSettings(hwnd);
        SwapTiles(draft.order, tiles.dragged, tiles.drop);
        RenderPreview(g_hOwnerWnd, dc, preview, draft);
    }
    RECT dash = DashboardBounds(hwnd);
    if (g_currentTab == DashboardPage && visible(dash)) DrawDashboard(dc, dash, style);
    ui::Fill(dc, {left, client.bottom - Y(68), end, client.bottom - Y(68) + 1}, style.edge);
}

static void DrawCheckbox(const NMCUSTOMDRAW& draw, const ui::Style& colors, COLORREF backdrop) {
    HWND button = draw.hdr.hwndFrom;
    HDC dc = draw.hdc;
    RECT r = draw.rc;
    bool checked = SendMessageW(button, BM_GETCHECK, 0, 0) == BST_CHECKED;
    bool enabled = IsWindowEnabled(button);
    ui::Fill(dc,r,backdrop);
    if (enabled && (draw.uItemState & (CDIS_HOT | CDIS_SELECTED))) ui::Box(dc,r,colors.px(4),colors.hover);
    int y = (r.bottom - colors.px(20))/2;
    RECT box{colors.px(8),y,colors.px(28),y+colors.px(20)};
    COLORREF track = !enabled ? colors.disabled : checked ? colors.accent : colors.stroke;
    ui::Box(dc,box,colors.px(4),checked ? track : CLR_INVALID,checked ? CLR_INVALID : track);
    if (checked) ui::Text(dc,box,colors.symbols,enabled ? colors.onAccent : colors.card,L"\xe73e",DT_CENTER);
    wchar_t text[100];
    GetWindowTextW(button,text,_countof(text));
    r.left += colors.px(38);
    auto old = SelectObject(dc,colors.body);
    SetBkMode(dc,TRANSPARENT);
    SetTextColor(dc,enabled ? colors.text : colors.disabled);
    UINT flags = DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS;
    if (GetDlgCtrlID(button) == IDC_CHK_THEME_UI) flags |= DT_NOPREFIX;
    else if (SendMessageW(button,WM_QUERYUISTATE,0,0) & UISF_HIDEACCEL) flags |= DT_HIDEPREFIX;
    DrawTextW(dc,text,-1,&r,flags);
    SelectObject(dc,old);
    colors.Focus(dc,draw.rc,button,colors.text);
}

static void DrawButtonBody(const NMCUSTOMDRAW& draw) {
    HWND button = draw.hdr.hwndFrom;
    int id = GetDlgCtrlID(button);
    HDC dc = draw.hdc;
    RECT r = draw.rc;
    bool checked = SendMessageW(button, BM_GETCHECK, 0, 0) == BST_CHECKED;
    bool hot = draw.uItemState & CDIS_HOT, down = draw.uItemState & CDIS_SELECTED;
    bool enabled = IsWindowEnabled(button);
    COLORREF ink = enabled ? style.text : style.disabled;
    if (id >= IDC_TILE && id < IDC_TILE + Series::Count) {
        int i = id - IDC_TILE;
        static const wchar_t* names[] = {L"CPU",L"GPU",L"CPU temp",L"GPU temp",L"Upload",L"Download",L"RAM",L"Used",L"Disk",L"Free",L"Battery",L"Uptime"};
        static const wchar_t* values[] = {L"28%",L"12%",L"54\u00b0C",L"49\u00b0C",L"2.6 Mbps",L"46.7 Mbps",L"46%",L"7.4 GB",L"5%",L"186 GB",L"76%",L"2h 35m"};
        const wchar_t* value = i < int(_countof(values)) ? values[i] : Series::units[i];
        if (SendDlgItemMessageW(GetParent(button), IDC_COMBO_NETUNIT, CB_GETCURSEL, 0, 0) == NET_UNIT_BYTES) {
            if (i == Series::Upload) value = L"317 KB/s";
            if (i == Series::Download) value = L"5.6 MB/s";
        }
        bool active = i == tiles.dragged || i == tiles.drop;
        ui::Fill(dc, r, style.window);
        ui::Box(dc, r, Px(5), active ? style.selected : hot ? style.hover : style.card,
                active ? style.accent : style.edge, active ? Px(2) : 1);
        if (active && style.highContrast) ink = style.onAccent;
        if (tiles.step < 62 || i >= int(_countof(names))) {
            const wchar_t* label = i < int(_countof(names)) ? names[i] : Series::titles[i];
            ui::Text(dc,r,style.caption,ink,label,DT_CENTER | DT_END_ELLIPSIS);
            style.Focus(dc,r,button,ink);
            return;
        }
        int mid = r.bottom / 2;
        ui::Text(dc, {0,mid-Px(18),r.right,mid}, style.caption, active || style.highContrast ? ink : style.secondary, names[i], DT_CENTER);
        ui::Text(dc, {0,mid,r.right,mid+Px(20)}, style.strong, ink, value, DT_CENTER);
    } else if (id == IDC_SEARCH_CLEAR) {
        ui::Fill(dc,r,style.control);
        if (hot || down) ui::Box(dc,r,Px(4),style.hover);
        ui::Text(dc,r,style.symbols,ink,L"\xe711",DT_CENTER);
    } else if (id >= IDC_TAB_0 && id <= IDC_TAB_LAST) {
        const auto& page = pages[id - IDC_TAB_BTN_BASE];
        ui::Fill(dc, r, style.window);
        if (checked || hot || down) ui::Box(dc, r, Px(4), checked || down ? style.selected : style.hover);
        if (style.highContrast && (checked || down)) ink = style.onAccent;
        if (checked) {
            RECT mark = {0, (r.bottom - Px(16)) / 2, Px(3), (r.bottom + Px(16)) / 2};
            ui::Box(dc, mark, Px(2), style.highContrast ? ink : style.accent);
        }
        ui::Text(dc, {Px(14), 0, Px(36), r.bottom}, style.icons, ink, page.icon, DT_CENTER);
        ui::Text(dc, {Px(48), 0, r.right, r.bottom}, style.body, ink, page.title);
        if (checked) r.left += Px(4); // Keep the focus ring clear of the selection mark.
    } else if ((GetWindowLongPtrW(button, GWL_STYLE) & BS_TYPEMASK) == BS_AUTOCHECKBOX) {
        auto row = std::find_if(std::begin(rows), std::end(rows), [id](const Row& row) { return row.id == id; });
        if (row == std::end(rows)) {
            DrawCheckbox(draw,style,id == IDC_CHK_THEME_UI ? style.window : style.card);
            return;
        }
        wchar_t name[100];
        GetWindowTextW(button, name, _countof(name));
        ui::Fill(dc, r, style.card);
        if (enabled && (hot || down)) ui::Box(dc, r, Px(4), style.hover);
        const int y = (r.bottom - Px(20)) / 2;
        COLORREF track = !enabled ? style.disabled : checked ? style.accent : style.stroke;
        COLORREF tick = enabled ? style.onAccent : style.card;
        ui::Text(dc, {Px(10), 0, Px(30), r.bottom}, style.icons, ink, row->icon, DT_CENTER);
        ui::Text(dc, {Px(46), 0, r.right - Px(104), r.bottom}, style.body, ink, name);
        ui::Text(dc, {r.right - Px(100), 0, r.right - Px(68), r.bottom}, style.body, ink, checked ? L"On" : L"Off", DT_RIGHT);
        RECT rail = {r.right - Px(54), y, r.right - Px(14), y + Px(20)};
        ui::Box(dc, rail, Px(10), checked ? track : CLR_INVALID, checked ? CLR_INVALID : track);
        int size = Px(hot && enabled ? 14 : 12);
        int center = checked ? rail.right - Px(10) : rail.left + Px(10);
        int x = center - size / 2, top = (r.bottom - size) / 2;
        ui::Box(dc, {x, top, x + size, top + size}, size, checked ? tick : ink);
    } else {
        COLORREF swatch = id >= IDC_BTN_COL_LABEL && id <= IDC_BTN_COL_BG ? *swatchColors[id - IDC_BTN_COL_LABEL] : CLR_INVALID;
        style.Button(draw, style.window, id == IDC_BTN_SAVE, swatch, id == IDC_BTN_SENSOR_ELEVATE && !IsProcessElevated());
        return;
    }
    style.Focus(dc, r, button, ink);
}

static void DrawButton(const NMCUSTOMDRAW& draw) {
    int w = draw.rc.right - draw.rc.left, h = draw.rc.bottom - draw.rc.top;
    HDC buf = s_buffer.Ensure(draw.hdc, w, h);
    if (buf && draw.rc.left == 0 && draw.rc.top == 0) {
        NMCUSTOMDRAW copy = draw;
        copy.hdc = buf;
        DrawButtonBody(copy);
        BitBlt(draw.hdc, 0, 0, w, h, buf, 0, 0, SRCCOPY);
        return;
    }
    DrawButtonBody(draw);
}

static constexpr int ReadingCheckWidth = 34;

// Custom-painted controls don't need a second, native animated paint buffer.
static LRESULT CALLBACK SettingsButtonProc(HWND button,UINT msg,WPARAM wp,LPARAM lp,UINT_PTR,DWORD_PTR) {
    if (msg == WM_ERASEBKGND) return TRUE;
    if (msg == WM_PAINT || msg == WM_PRINTCLIENT) {
        PAINTSTRUCT ps;
        NMCUSTOMDRAW draw{};
        draw.hdr.hwndFrom = button;
        draw.hdr.idFrom = GetDlgCtrlID(button);
        draw.hdc = msg == WM_PAINT ? BeginPaint(button,&ps) : (HDC)wp;
        GetClientRect(button,&draw.rc);
        auto state=SendMessageW(button,BM_GETSTATE,0,0);
        if (state & BST_PUSHED) draw.uItemState |= CDIS_SELECTED;
        if (state & BST_HOT) draw.uItemState |= CDIS_HOT;
        DrawButton(draw);
        if (msg==WM_PAINT) EndPaint(button,&ps);
        return 0;
    }
    return DefSubclassProc(button,msg,wp,lp);
}

enum class ReadingState { Disabled, Pending, Available, Estimated, Unsupported, Unavailable };

struct ReadingDraft {
    MonitorConfig config;
    int first;
    std::array<ReadingState,Series::Count> states{};
    DWORD selected = 0;
};

static ReadingDraft& Editor(HWND dlg) {
    return *reinterpret_cast<ReadingDraft*>(GetWindowLongPtrW(dlg,GWLP_USERDATA));
}

static COLORREF StateColor(const ui::Style& colors, ReadingState state) {
    if (colors.highContrast) return colors.text;
    COLORREF color = colors.secondary;
    if (state == ReadingState::Available) color = colors.dark ? RGB(108,203,144) : RGB(15,112,54);
    if (state == ReadingState::Estimated) color = colors.dark ? RGB(255,205,92) : RGB(137,79,0);
    if (state == ReadingState::Unsupported || state == ReadingState::Unavailable)
        color = colors.dark ? RGB(255,153,140) : RGB(165,47,37);
    return Readable(color,ui::Luminance(colors.card));
}

static void DrawStateDot(HDC dc, RECT r, const ui::Style& colors, ReadingState state) {
    int size = colors.px(7);
    int top = (r.top+r.bottom-size)/2;
    COLORREF dot = StateColor(colors,state);
    ui::Box(dc,{r.left,top,r.left+size,top+size},size,state == ReadingState::Disabled ? CLR_INVALID : dot,dot);
}

static void DrawOptionBody(HDC dc, HWND combo, UINT itemID, UINT itemState, RECT r, const ui::Style& colors, bool list) {
    if (itemID == (UINT)-1 || (itemState & ODS_COMBOBOXEDIT)) return;
    wchar_t label[128] = {};
    SendMessageW(combo, list ? LB_GETTEXT : CB_GETLBTEXT, itemID, (LPARAM)label);
    bool selected = itemState & ODS_SELECTED;
    ui::Fill(dc, r, list ? colors.card : colors.control);
    if (selected) {
        InflateRect(&r, -colors.px(3), -1);
        ui::Box(dc, r, colors.px(4), colors.selected);
        ui::Box(dc, {r.left, r.top + colors.px(7), r.left + colors.px(3), r.bottom - colors.px(7)}, colors.px(2), colors.accent);
        if (list && (itemState & ODS_FOCUS)) colors.Focus(dc,r,combo,colors.highContrast ? colors.onAccent : colors.text);
        InflateRect(&r, colors.px(3), 1);
    }
    if (list && itemID < Series::Count) {
        const auto& draft = Editor(GetParent(combo));
        int id = int(SendMessageW(combo,LB_GETITEMDATA,itemID,0));
        if (id < 0 || id >= Series::Count) return;
        bool on = draft.config.Shown(id);
        int top = (r.top+r.bottom-colors.px(18))/2;
        RECT box{r.left+colors.px(11),top,r.left+colors.px(29),top+colors.px(18)};
        COLORREF ink = selected && colors.highContrast ? colors.onAccent : colors.accent;
        ui::Box(dc,box,colors.px(4),on ? ink : CLR_INVALID,on ? CLR_INVALID : (selected && colors.highContrast ? ink : colors.stroke));
        if (on) ui::Text(dc,box,colors.symbols,selected && colors.highContrast ? colors.accent : colors.onAccent,L"\xe73e",DT_CENTER);
        auto state = draft.states[id];
        if (state != ReadingState::Disabled && !colors.highContrast)
            DrawStateDot(dc,{r.right-colors.px(19),r.top,r.right,r.bottom},colors,state);
        r.right -= colors.px(24);
        if (draft.config.visuals.favorites & Series::bit(id)) {
            ui::Text(dc,{r.right-colors.px(17),r.top,r.right,r.bottom},colors.symbols,ink,L"\xe735",DT_CENTER);
            r.right -= colors.px(18);
        }
    }
    r.left += colors.px(list ? ReadingCheckWidth+3 : 12);
    ui::Text(dc, r, colors.body, selected && colors.highContrast ? colors.onAccent : colors.text, label);
}

static void DrawOption(const DRAWITEMSTRUCT& draw, const ui::Style& colors = style) {
    if (draw.itemID == (UINT)-1 || (draw.itemState & ODS_COMBOBOXEDIT)) return;
    RECT dst = draw.rcItem;
    int w = dst.right - dst.left, h = dst.bottom - dst.top;
    HDC buf = s_buffer.Ensure(draw.hDC, w, h);
    if (buf) {
        DrawOptionBody(buf, draw.hwndItem, draw.itemID, draw.itemState, {0, 0, w, h}, colors, draw.CtlType == ODT_LISTBOX);
        BitBlt(draw.hDC, dst.left, dst.top, w, h, buf, 0, 0, SRCCOPY);
        return;
    }
        DrawOptionBody(draw.hDC, draw.hwndItem, draw.itemID, draw.itemState, dst, colors, draw.CtlType == ODT_LISTBOX);
}

static void ApplySettingsTheme(HWND hWnd, ui::Style& colors = style, HWND popup = nullptr) {
    bool useCustom = IsDlgButtonChecked(hWnd, IDC_CHK_THEME_UI) == BST_CHECKED &&
                     SendDlgItemMessageW(hWnd, IDC_COMBO_THEME, CB_GETCURSEL, 0, 0) == THEME_CUSTOM;
    if (!popup) EnableWindow(GetDlgItem(hWnd, IDC_COMBO_SETTINGSTHEME), !useCustom);
    HWND target = popup ? popup : hWnd;
    if (useCustom && !ui::HighContrast()) {
        colors.highContrast = false;
        int preset = FindThemePreset(ReadSettings(hWnd));
        COLORREF accent = (preset >= 0 && preset < int(_countof(themePresets)))
            ? themePresets[preset].accent : s_colNetDown;
        colors.ApplyCustomPalette(target, s_colBg, s_colLabel, s_colValue, s_colNetUp, s_colNetDown, s_colDivider, accent);
    } else {
        colors.SetTheme(target, g_settingsThemeMode);
    }
}

static bool EditColor(HWND owner, COLORREF& color, const wchar_t* name);

static void PickColor(HWND hWnd, COLORREF& targetColor, int btnId) {
    if (EditColor(hWnd,targetColor,swatches[btnId-IDC_BTN_COL_LABEL])) {
        SendDlgItemMessageW(hWnd, IDC_COMBO_PRESET, CB_SETCURSEL, PresetIndex(ReadSettings(hWnd)), 0);
        if (IsDlgButtonChecked(hWnd, IDC_CHK_THEME_UI) == BST_CHECKED) ApplySettingsTheme(hWnd);
        else InvalidateRect(GetDlgItem(hWnd, btnId), NULL, FALSE);
        InvalidatePreview(hWnd);
    }
}

static void UpdateColorPickerAvailability(HWND hWnd) {
    int selected = (int)SendMessageW(GetDlgItem(hWnd, IDC_COMBO_THEME), CB_GETCURSEL, 0, 0);
    bool custom = selected == THEME_CUSTOM;
    for (int id = IDC_BTN_COL_LABEL; id <= IDC_BTN_COL_BG; ++id) {
        EnableWindow(GetDlgItem(hWnd, id), custom);
    }
    EnableWindow(GetDlgItem(hWnd, IDC_CHK_THEME_UI), custom);
    SetWindowTextW(GetDlgItem(hWnd, IDC_LBL_COLOR_NOTE),
                   custom ? L"Choose a swatch to set its color, or pick a preset above."
                          : L"Select Custom or pick a preset to edit individual colors.");
}

static void RefreshAutostartControls(HWND hWnd, bool updateCheckboxAndSnapshot) {
    HWND hCheckbox = GetDlgItem(hWnd, IDC_CHK_AUTOSTART);
    HWND hStatus = GetDlgItem(hWnd, IDC_LBL_AUTOSTART_STATUS);
    if (!hCheckbox || !hStatus) return;

    AutostartInfo info = QueryAutostartStatus();
    if (updateCheckboxAndSnapshot && !s_autostartCheckboxDirty) {
        s_autostartStatusAtOpen = info.status;
        CheckDlgButton(hWnd, IDC_CHK_AUTOSTART,
            info.status == AUTOSTART_ENABLED ? BST_CHECKED : BST_UNCHECKED);
    }

    wchar_t statusText[192] = { 0 };
    if (s_autostartCheckboxDirty) {
        swprintf(statusText, _countof(statusText), L"%ls (change pending)", GetAutostartStatusText(info));
    } else {
        wcscpy_s(statusText, _countof(statusText), GetAutostartStatusText(info));
    }
    SetWindowTextW(hStatus, statusText);
    EnableWindow(hCheckbox, !info.isPolicyManaged);
}

static bool NeedsCpuDriver(const HardwareSensorStatus& status) {
    return status.running && status.directCpuSupported && !status.driverInstalled;
}

static void UpdateSensorStatus(HWND hWnd) {
    HardwareSensorStatus status = GetHardwareSensorStatus();
    wchar_t text[512];
    bool sensorsEnabled = g_config.useLibreHardware;
    bool usable = sensorsEnabled && status.checked && status.running &&
                  (status.temperatures.cpu >= 0 || status.temperatures.gpu >= 0);
    if (!sensorsEnabled) {
        s_sensorCheckPending = false;
        wcscpy_s(text, L"Using estimates (~). To measure temperatures, select Use built-in hardware sensors and click Apply.");
    } else if (!status.checked) {
        wcscpy_s(text, s_sensorCheckPending ? L"Reading built-in hardware sensors..."
                                         : L"The built-in sensor engine starts automatically.");
    } else {
        s_sensorCheckPending = false;
        if (status.running) {
            wchar_t cpu[32], gpu[32];
            FormatTemperature(status.temperatures.cpu, false, cpu, _countof(cpu));
            FormatTemperature(status.temperatures.gpu, false, gpu, _countof(gpu));
            const wchar_t* detail = L"Measured readings; ~ marks a load-based estimate.";
            if (status.temperatures.cpu >= 90)
                detail = L"Measured CPU is 90+ C. Verify cooling; this is not an estimate.";
            else if (NeedsCpuDriver(status))
                detail = L"Install the signed driver for direct readings.";
            else if (status.cpuSource == L"Acer NitroSense telemetry" || status.gpuSource == L"Acer NitroSense telemetry")
                detail = L"NitroSense telemetry covers sensors Windows cannot expose; ~ marks an estimate.";
            else if (!status.administrator && (status.temperatures.cpu < 0 || (status.driverInstalled && !status.directCpu)))
                detail = L"Enable sensor access applies settings, then requests UAC.";
            else if (status.temperatures.cpu < 0)
                detail = L"This system did not expose a CPU reading.";
            swprintf(text, _countof(text), L"CPU %ls (%ls)\nGPU %ls (%ls)\n%ls", cpu,
                     status.cpuSource.empty() ? L"sensor unavailable" : status.cpuSource.c_str(), gpu,
                     status.gpuSource.empty() ? L"sensor unavailable" : status.gpuSource.c_str(), detail);
        } else {
            swprintf(text, _countof(text), L"Embedded sensor backend could not start (0x%08lX).\n.NET Framework 4.7.2 or later is required. Native readings and estimates remain available.",
                     static_cast<unsigned long>(status.error));
        }
    }
    SetDlgItemTextW(hWnd, IDC_LBL_SENSOR_STATUS, text);
    EnableWindow(GetDlgItem(hWnd, IDC_BTN_SENSOR_USE), usable);
    HWND elevation = GetDlgItem(hWnd, IDC_BTN_SENSOR_ELEVATE);
    bool elevated = IsProcessElevated();
    bool pending = ElevationRestartPending();
    bool installDriver = NeedsCpuDriver(status);
    bool missing = status.temperatures.cpu < 0 || status.temperatures.gpu < 0 ||
                   (status.driverInstalled && !status.directCpu);
    EnableWindow(elevation, sensorsEnabled && status.checked && !pending && (installDriver || (!elevated && missing)));
    const wchar_t* action = L"Enable sensor access";
    if (pending) action = L"Restarting with permission...";
    else if (installDriver) action = L"Install sensor driver";
    else if (elevated) action = L"Administrator access enabled";
    SetWindowTextW(elevation, action);
    EnableWindow(GetDlgItem(hWnd, IDC_BTN_SENSOR_TEST), sensorsEnabled && !s_sensorCheckPending);
}

void RefreshHardwareSensorStatus() {
    if (g_currentTab == 5 && IsWindow(g_hSettingsWnd)) UpdateSensorStatus(g_hSettingsWnd);
}

void ShowTemperatureSettings() {
    if (g_hSettingsWnd && IsWindow(g_hSettingsWnd)) {
        ShowTabControls(g_hSettingsWnd, 5);
        if (g_config.useLibreHardware && !GetHardwareSensorStatus().checked) {
            s_sensorCheckPending = RequestHardwareSensorRefresh();
            UpdateSensorStatus(g_hSettingsWnd);
        }
        InvalidateRect(g_hSettingsWnd, NULL, FALSE);
    }
}

static bool ValidLimits(HWND owner,const MonitorConfig& c);

static bool ApplyCurrentSettings(HWND hWnd) {
    MonitorConfig previous = g_config;
    bool requestedAutostart = (IsDlgButtonChecked(hWnd, IDC_CHK_AUTOSTART) == BST_CHECKED);
    bool initialAutostartEnabled = s_autostartStatusAtOpen == AUTOSTART_ENABLED;

    auto draft = ReadSettings(hWnd);
    if (!ValidLimits(hWnd,draft)) return false;
    g_config = draft;
    for (int i = 0; i < 3; ++i) wcscpy_s(profileNames[i], g_config.profileNames[i]);
    CommitProfileName(hWnd, selectedProfile);
    SetDlgItemInt(hWnd, IDC_EDIT_SPACING, (UINT)g_config.itemSpacing, FALSE);
    SetDlgItemInt(hWnd, IDC_EDIT_FONTSIZE, (UINT)g_config.fontSize, FALSE);
    SetDlgItemInt(hWnd, IDC_EDIT_RATE, (UINT)g_config.refreshRateMs, FALSE);
    for (size_t i = 0; i < Alert::Count; ++i) SetDlgItemInt(hWnd, alertIds[i], g_config.alerts[i], FALSE);
    SetDlgItemInt(hWnd, IDC_ALERT_COOLDOWN, g_config.alertCooldownSec, FALSE);

    const bool changeKeys = IsWindow(g_hOwnerWnd) && (g_config.hotkeysEnabled != previous.hotkeysEnabled ||
        g_config.automation.toggle != previous.automation.toggle || g_config.automation.cycle != previous.automation.cycle);
    if (changeKeys && g_config.hotkeysEnabled && SendMessageW(g_hOwnerWnd, WM_APPLY_HOTKEYS, TRUE, 0)) {
        g_config = previous;
        if (previous.hotkeysEnabled) SendMessageW(g_hOwnerWnd,WM_APPLY_HOTKEYS,TRUE,0);
        return false;
    }
    bool themesChanged = themes != savedThemes;
    if (!SaveConfig(hWnd, themesChanged ? EncodeThemes(themes).c_str() : nullptr)) {
        g_config = previous;
        if (changeKeys) SendMessageW(g_hOwnerWnd,WM_APPLY_HOTKEYS,previous.hotkeysEnabled,0);
        return false;
    }
    if (themesChanged) savedThemes = themes;
    if (changeKeys && !g_config.hotkeysEnabled) SendMessageW(g_hOwnerWnd, WM_APPLY_HOTKEYS, FALSE, 0);

    bool startupSaved = true;
    if (requestedAutostart != initialAutostartEnabled) {
        if (!SetAutostart(requestedAutostart)) {
            startupSaved = false;
            MessageBoxW(hWnd,
                L"Windows did not accept the startup change. Review Windows Startup Apps and try again if needed.",
                L"TaskbarMonitor Startup", MB_OK | MB_ICONWARNING);
        }
    }
    g_config.runAtStartup = IsAutostartEnabled();
    s_autostartCheckboxDirty = !startupSaved;
    RefreshAutostartControls(hWnd, true);

    if (g_hOwnerWnd && IsWindow(g_hOwnerWnd)) {
        LONG_PTR exStyle = GetWindowLongPtr(g_hOwnerWnd, GWL_EXSTYLE);
        if (g_config.clickThrough) exStyle |= WS_EX_TRANSPARENT;
        else exStyle &= ~WS_EX_TRANSPARENT;
        SetWindowLongPtr(g_hOwnerWnd, GWL_EXSTYLE, exStyle);

        SendMessageW(g_hOwnerWnd,WM_APPLY_MONITORING,0,0);
        KillTimer(g_hOwnerWnd,TIMER_ROTATE);
        if (appearance.mode == Rotating) SetTimer(g_hOwnerWnd,TIMER_ROTATE,appearance.rotationSec*1000,nullptr);
        UpdateThemeColors();
        UpdateAllMetrics();
        SyncWithTaskbar(g_hOwnerWnd);
        InvalidateRect(g_hOwnerWnd, NULL, FALSE);
    }
    return startupSaved;
}

static RECT PopupBounds(HWND dlg, HWND child) {
    RECT r{};
    GetWindowRect(child,&r);
    MapWindowPoints(nullptr,dlg,reinterpret_cast<POINT*>(&r),2);
    return r;
}

static bool PopupEditBox(HWND dlg, HWND field, const ui::Style& colors, RECT& box) {
    wchar_t cls[32];
    GetClassNameW(field,cls,_countof(cls));
    if (_wcsicmp(cls,L"Edit") || GetDlgCtrlID(field) == IDC_LOG) return false;
    box = PopupBounds(dlg,field);
    InflateRect(&box,colors.px(9),colors.px(6));
    return true;
}

static LRESULT CALLBACK ShortcutProc(HWND field,UINT msg,WPARAM wp,LPARAM lp,UINT_PTR,DWORD_PTR data) {
    if (msg == WM_PAINT || msg == WM_PRINTCLIENT) {
        const auto& colors=*reinterpret_cast<const ui::Style*>(data);
        PAINTSTRUCT ps;
        HDC dc=msg==WM_PAINT ? BeginPaint(field,&ps) : (HDC)wp;
        RECT r; GetClientRect(field,&r);
        ui::Fill(dc,r,colors.card);
        bool focus=GetFocus()==field;
        ui::Box(dc,r,colors.px(4),colors.control,focus ? colors.accent : colors.edge,focus ? colors.px(2) : 1);
        auto code=SendMessageW(field,HKM_GETHOTKEY,0,0);
        std::wstring name;
        if (HIBYTE(code)&HOTKEYF_CONTROL) name+=L"Ctrl + ";
        if (HIBYTE(code)&HOTKEYF_ALT) name+=L"Alt + ";
        if (HIBYTE(code)&HOTKEYF_SHIFT) name+=L"Shift + ";
        wchar_t key[64]{};
        if (LOBYTE(code)) GetKeyNameTextW(MapVirtualKeyW(LOBYTE(code),MAPVK_VK_TO_VSC)<<16,key,_countof(key));
        name+=key;
        ui::Text(dc,r,colors.body,colors.text,name.empty()?L"Press shortcut":name.c_str(),DT_CENTER);
        if (msg==WM_PAINT) EndPaint(field,&ps);
        return 0;
    }
    auto result=DefSubclassProc(field,msg,wp,lp);
    if ((msg>=WM_KEYFIRST && msg<=WM_KEYLAST) || msg==WM_SETFOCUS || msg==WM_KILLFOCUS || msg==HKM_SETHOTKEY)
        InvalidateRect(field,nullptr,FALSE);
    return result;
}

static void PopupFonts(HWND dlg, ui::Style& colors) {
    colors.SetDpi(dlg,ui::WindowDpi(dlg),24);
    SendDlgItemMessageW(dlg,IDC_DIALOG_TITLE,WM_SETFONT,(WPARAM)colors.title,FALSE);
    for (int id : {IDC_READING_LABEL,IDC_SECTION_TITLE,IDC_READING_NAME})
        SendDlgItemMessageW(dlg,id,WM_SETFONT,(WPARAM)colors.strong,FALSE);
    for (int id : {IDC_DIALOG_NOTE,IDC_SECTION_NOTE,IDC_READING_HINT,IDC_READING_COUNT,IDC_LAYOUT_LABEL,IDC_POINT})
        SendDlgItemMessageW(dlg,id,WM_SETFONT,(WPARAM)colors.caption,FALSE);
    for (HWND child = GetWindow(dlg,GW_CHILD); child; child = GetWindow(child,GW_HWNDNEXT)) {
        wchar_t cls[32];
        GetClassNameW(child,cls,_countof(cls));
        if (GetDlgCtrlID(child) == IDC_THEME_NAME || GetDlgCtrlID(child) == IDC_SHORT_LABEL || GetDlgCtrlID(child) == IDC_FIND) {
            SetWindowSubclass(child,CueProc,1,(DWORD_PTR)&colors);
        } else if (!_wcsicmp(cls,HOTKEY_CLASSW)) {
            SetWindowSubclass(child,ShortcutProc,1,(DWORD_PTR)&colors);
        } else if (!_wcsicmp(cls,L"ComboBox")) {
            SetWindowSubclass(child,ComboProc,1,(DWORD_PTR)&colors);
            SendMessageW(child,CB_SETITEMHEIGHT,0,colors.px(32));
            SendMessageW(child,CB_SETITEMHEIGHT,-1,colors.px(32)-6);
        } else if (!_wcsicmp(cls,L"ListBox")) {
            RECT r;
            GetClientRect(child,&r);
            const int rows = std::max(1, MulDiv(r.bottom,1,colors.px(32)));
            SendMessageW(child,LB_SETITEMHEIGHT,0,(r.bottom+rows-1)/rows);
        }
    }
}

static void PaintPopup(HWND dlg, HDC dc, const ui::Style& colors, UINT_PTR kind) {
    auto px = [&](int n) { return colors.px(n); };
    auto bounds = [&](int id) { return PopupBounds(dlg,GetDlgItem(dlg,id)); };
    RECT client;
    GetClientRect(dlg,&client);
    ui::Fill(dc,client,colors.window);
    RECT title = bounds(IDC_DIALOG_TITLE), ok = bounds(IDOK);
    const wchar_t* glyph = kind == IDD_COLOR || kind == IDD_THEMES || kind == IDD_RANGES || kind == IDD_STYLE ? L"\xe790" :
                           kind == IDD_AUTOMATION ? L"\xe713" :
                           kind == IDD_READINGS ? L"\xe9d5" : kind == IDD_STATISTICS ? L"\xe9d2" :
                           kind == IDD_RULES ? L"\xe9d9" : kind == IDD_UNSAVED ? L"\xe7ba" : L"\xe81c";
    const int margin = client.right - (GetDlgItem(dlg,IDCANCEL) ? bounds(IDCANCEL).right : ok.right);
    ui::Text(dc,{margin,title.top,title.left-px(8),title.bottom},colors.icons,colors.text,glyph,DT_CENTER);
    RECT body{margin,title.bottom+px(6),client.right-margin,ok.top-px(24)};
    if (kind == IDD_READINGS) body.bottom = bounds(IDC_LAYOUT_LABEL).top-px(7);
    else ui::Fill(dc,{body.left,ok.top-px(12),body.right,ok.top-px(12)+1},colors.edge);
    if (kind == IDD_UNSAVED) return;
    auto panel = [&](RECT r) { ui::Box(dc,r,px(6),colors.card,colors.dark && !colors.highContrast ? CLR_INVALID : colors.edge); };
    auto divide = [&](int left,int right,int y) { ui::Fill(dc,{left,y,right,y+1},colors.edge); };
    if (kind == IDD_READINGS) {
        int split = (bounds(IDC_TOOLTIPS).bottom + bounds(IDC_READING_NAME).top)/2;
        int column = (bounds(IDC_READING).right + bounds(IDC_VISIBLE).left)/2;
        panel({body.left,body.top,body.right,split-px(4)});
        panel({body.left,split+px(4),column-px(4),body.bottom});
        panel({column+px(4),split+px(4),body.right,body.bottom});
        divide(bounds(IDC_THRESHOLD_UNIT).left,body.right-px(16),(bounds(IDC_INK).bottom+bounds(IDC_THRESHOLD_UNIT).top)/2);
    } else if (kind == IDD_RULES) {
        RECT checks = bounds(IDC_RECOVER);
        panel({body.left,body.top,body.right,checks.top-px(14)});
        panel({body.left,checks.top-px(6),body.right,checks.bottom+px(6)});
        panel({body.left,checks.bottom+px(14),body.right,body.bottom});
    } else if (kind != IDD_EVENTS && kind != IDD_STATISTICS) {
        panel(body);
        if (kind == IDD_THEMES) divide(body.left+px(16),body.right-px(16),
            (bounds(IDC_THEME_ADD).bottom+bounds(IDC_THEME_LIST).top)/2);
    } else {
        panel(body);
        int y = kind == IDD_EVENTS ? (bounds(IDC_MUTE).bottom + bounds(IDC_LOG).top)/2 :
                                    (bounds(IDC_POINT).bottom + bounds(IDC_SUMMARY).top)/2;
        divide(body.left+px(16),body.right-px(16),y);
    }
    for (HWND field = GetWindow(dlg,GW_CHILD); field; field = GetWindow(field,GW_HWNDNEXT)) {
        RECT box;
        if (!PopupEditBox(dlg,field,colors,box)) continue;
        bool focused = GetFocus() == field;
        ui::Box(dc,box,px(4),IsWindowEnabled(field) ? colors.control : colors.card,colors.edge);
        ui::Fill(dc,{box.left+px(2),box.bottom-(focused ? px(2) : 1),box.right-px(2),box.bottom},
                 focused ? colors.accent : colors.stroke);
    }
}

struct ColorEdit {
    COLORREF color;
    const wchar_t* name;
    bool updating = false;
};

struct RangeEdit { ColorScale scale; int id; };

struct ThemeEdit {
    Palette current;
    ThemeLibrary items;
    int selected = -1;
};

static void DrawPalette(HWND dlg, const DRAWITEMSTRUCT& draw, const ui::Style& colors, bool single) {
    ui::Fill(draw.hDC,draw.rcItem,colors.card);
    auto data = GetWindowLongPtrW(dlg,DWLP_USER);
    if (!data) return;
    if (single) {
        ui::Box(draw.hDC,draw.rcItem,colors.px(5),reinterpret_cast<ColorEdit*>(data)->color,colors.stroke);
        return;
    }
    const auto& edit = *reinterpret_cast<ThemeEdit*>(data);
    if (draw.CtlID == IDC_THEME_PREVIEW && edit.selected < 0) {
        ui::Text(draw.hDC,draw.rcItem,colors.caption,colors.secondary,L"Save or import a theme to see its colors.");
        return;
    }
    const auto& palette = draw.CtlID == IDC_COLOR_PREVIEW ? edit.current : edit.items[edit.selected].colors;
    RECT r = draw.rcItem;
    int width = r.right-r.left+colors.px(5);
    for (int i=0; i<int(palette.size()); ++i) {
        r.left = width*i/6;
        r.right = width*(i+1)/6-colors.px(5);
        ui::Box(draw.hDC,r,colors.px(4),palette[i],colors.stroke);
    }
}

static LRESULT CALLBACK PopupProc(HWND dlg, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR kind, DWORD_PTR data) {
    auto& colors = *reinterpret_cast<ui::Style*>(data);
    switch (msg) {
    case WM_DPICHANGED: {
        LRESULT result = DefSubclassProc(dlg,msg,wp,lp);
        PopupFonts(dlg,colors);
        RedrawWindow(dlg,nullptr,nullptr,RDW_INVALIDATE | RDW_ALLCHILDREN);
        return result;
    }
    case WM_SETTINGCHANGE:
    case WM_THEMECHANGED:
    case WM_SYSCOLORCHANGE:
    case WM_DWMCOLORIZATIONCOLORCHANGED:
        ApplySettingsTheme(g_hSettingsWnd,colors,dlg);
        break;
    case WM_ERASEBKGND: return TRUE;
    case WM_LBUTTONDOWN: {
        POINT point{short(LOWORD(lp)),short(HIWORD(lp))};
        for (HWND field = GetWindow(dlg,GW_CHILD); field; field = GetWindow(field,GW_HWNDNEXT)) {
            RECT box;
            if (PopupEditBox(dlg,field,colors,box) && IsWindowEnabled(field) && PtInRect(&box,point)) {
                SetFocus(field);
                SendMessageW(field,EM_SETSEL,0,-1);
                return 0;
            }
        }
        break;
    }
    case WM_PRINTCLIENT:
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = msg == WM_PAINT ? BeginPaint(dlg,&ps) : (HDC)wp;
        PaintPopup(dlg,dc,colors,kind);
        if (msg == WM_PAINT) EndPaint(dlg,&ps);
        return 0;
    }
    case WM_CTLCOLORSTATIC: {
        int id = GetDlgCtrlID((HWND)lp);
        bool outside = kind == IDD_UNSAVED || id == IDC_DIALOG_TITLE || id == IDC_DIALOG_NOTE || id == IDC_LAYOUT_LABEL || id == IDC_READING_COUNT;
        bool note = id == IDC_DIALOG_NOTE || id == IDC_SECTION_NOTE || id == IDC_READING_HINT || id == IDC_READING_COUNT || id == IDC_LAYOUT_LABEL;
        return ui::Background((HDC)wp,outside ? colors.window : colors.card,
            !IsWindowEnabled((HWND)lp) ? colors.disabled : note ? colors.secondary : colors.text);
    }
    case WM_CTLCOLOREDIT: return ui::Background((HDC)wp,colors.control,colors.text);
    case WM_CTLCOLORLISTBOX:
        return ui::Background((HDC)wp,kind == IDD_READINGS && (HWND)lp == GetDlgItem(dlg,IDC_READING) ? colors.card : colors.control,colors.text);
    case WM_DRAWITEM: {
        const auto& draw = *reinterpret_cast<DRAWITEMSTRUCT*>(lp);
        if (draw.CtlID == IDC_SENSOR_STATE) {
            RECT r = draw.rcItem;
            ui::Fill(draw.hDC,r,colors.card);
            auto state = ReadingState(GetWindowLongPtrW(draw.hwndItem,GWLP_USERDATA));
            DrawStateDot(draw.hDC,r,colors,state);
            r.left += colors.px(14);
            wchar_t text[128];
            GetWindowTextW(draw.hwndItem,text,_countof(text));
            ui::Text(draw.hDC,r,colors.caption,colors.text,text);
        } else if (draw.CtlID == IDC_STYLE_PREVIEW || draw.CtlID == IDC_THEME_SAMPLE) {
            auto ptr = GetWindowLongPtrW(dlg,DWLP_USER);
            if (!ptr) return TRUE;
            auto sample = draw.CtlID == IDC_STYLE_PREVIEW ? *reinterpret_cast<MonitorConfig*>(ptr) : ReadSettings(g_hSettingsWnd);
            if (draw.CtlID == IDC_THEME_SAMPLE) {
                const auto& edit = *reinterpret_cast<ThemeEdit*>(ptr);
                const auto& p = edit.selected < 0 ? edit.current : edit.items[edit.selected].colors;
                sample.themeMode = THEME_CUSTOM;
                sample.transparentBg = false;
                sample.colLabel=p[0]; sample.colValue=p[1]; sample.colNetUp=p[2]; sample.colNetDown=p[3]; sample.colDivider=p[4]; sample.colBackground=p[5];
            }
            ui::Fill(draw.hDC,draw.rcItem,colors.card);
            RenderPreview(g_hOwnerWnd,draw.hDC,draw.rcItem,sample);
        } else if (draw.CtlID == IDC_COLOR_PREVIEW || draw.CtlID == IDC_THEME_PREVIEW) {
            DrawPalette(dlg,draw,colors,kind == IDD_COLOR);
        } else if (draw.CtlID == IDC_UNSAVED) {
            DrawUnsavedLabel(draw,colors);
        } else if (draw.CtlID == IDC_READING_PREVIEW || draw.CtlID == IDC_LAYOUT_PREVIEW) {
            const auto& draft = Editor(dlg).config;
            bool detail = draw.CtlID == IDC_READING_PREVIEW;
            int id = detail ? int(GetWindowLongPtrW(dlg,DWLP_USER)) : -1;
            HDC dc = draw.hDC;
            RECT r = draw.rcItem;
            ui::Fill(dc,r,detail ? colors.card : colors.window);
            int saved = SaveDC(dc);
            int diameter = colors.px(10);
            BeginPath(dc);
            RoundRect(dc,r.left,r.top,r.right+1,r.bottom+1,diameter,diameter);
            EndPath(dc);
            SelectClipPath(dc,RGN_AND);
            auto size = RenderPreview(g_hOwnerWnd,dc,r,draft,id,IsDlgButtonChecked(dlg,IDC_LIVE));
            if (!size.rows) {
                ui::Fill(dc,r,colors.card);
                ui::Text(dc,r,colors.body,colors.secondary,L"Check a reading to show it here.",DT_CENTER);
            }
            RestoreDC(dc,saved);
        } else if (draw.CtlID == IDC_CHART || draw.CtlID == IDC_SUMMARY) {
            int id = int(SendDlgItemMessageW(dlg,IDC_READING,CB_GETCURSEL,0,0));
            if (id >= 0 && id < Series::Count) {
                if (draw.CtlID == IDC_CHART) DrawReadingChart(draw.hDC,draw.rcItem,colors,id,int(SendDlgItemMessageW(dlg,IDC_COMPARE,CB_GETCURSEL,0,0))-1);
                else DrawReadingSummary(draw.hDC,draw.rcItem,colors,id);
            }
        } else DrawOption(draw,colors);
        return TRUE;
    }
    case WM_NOTIFY: {
        auto& draw = *reinterpret_cast<NMCUSTOMDRAW*>(lp);
        if (draw.hdr.code != NM_CUSTOMDRAW || draw.dwDrawStage != CDDS_PREPAINT) break;
        HWND button = draw.hdr.hwndFrom;
        int id = GetDlgCtrlID(button);
        if ((GetWindowLongPtrW(button,GWL_STYLE) & BS_TYPEMASK) == BS_AUTOCHECKBOX) DrawCheckbox(draw,colors,id == IDC_LIVE ? colors.window : colors.card);
        else {
            COLORREF swatch = CLR_INVALID;
            if (id >= IDC_BAND && id < IDC_BAND+4)
                swatch = reinterpret_cast<RangeEdit*>(GetWindowLongPtrW(dlg,DWLP_USER))->scale.colors[id-IDC_BAND];
            if (id == IDC_INK || id == IDC_LABEL_INK) {
                auto& draft = Editor(dlg).config;
                int reading = int(GetWindowLongPtrW(dlg,DWLP_USER));
                if (reading >= 0 && reading < Series::Count) swatch = id == IDC_INK ? draft.appearance.reading[reading].color : draft.visuals.scale[reading].label;
            }
            bool footer = id == IDOK || id == IDCANCEL || id == IDNO || id == IDC_RESET_STATS || id == IDC_PAUSE ||
                          id == IDC_THEME_DONE || id == IDC_MORE_COLORS || id == IDC_UNDO;
            colors.Button(draw,footer ? colors.window : colors.card,id == IDOK,swatch);
        }
        return CDRF_SKIPDEFAULT;
    }
    case WM_COMMAND:
        if (HIWORD(wp) == EN_SETFOCUS || HIWORD(wp) == EN_KILLFOCUS || LOWORD(wp) == IDC_MODE)
            InvalidateRect(dlg,nullptr,FALSE);
        if (lp && (HIWORD(wp) == CBN_SELCHANGE || HIWORD(wp) == CBN_CLOSEUP)) InvalidateRect((HWND)lp,nullptr,FALSE);
        break;
    case WM_NCDESTROY:
        RemoveWindowSubclass(dlg,PopupProc,kind);
        colors.ClearFonts();
        delete &colors;
        break;
    }
    return DefSubclassProc(dlg,msg,wp,lp);
}

static void StylePopup(HWND dlg, int kind) {
    auto* colors = new (std::nothrow) ui::Style;
    if (!colors || !SetWindowSubclass(dlg,PopupProc,kind,(DWORD_PTR)colors)) {
        delete colors;
        return;
    }
    ApplySettingsTheme(g_hSettingsWnd,*colors,dlg);
    PopupFonts(dlg,*colors);
}

static void SyncColor(HWND dlg, ColorEdit& edit, int source) {
    if (edit.updating) return;
    edit.updating = true;
    bool valid = true;
    if (source == IDC_HEX) {
        wchar_t text[32];
        GetDlgItemTextW(dlg,source,text,_countof(text));
        valid = ParseHex(text,edit.color);
    } else if (source) {
        int rgb[3]{};
        for (int i=0; i<3; ++i) {
            wchar_t text[16];
            int n = GetDlgItemTextW(dlg,IDC_RED+i,text,_countof(text));
            if (!n || n > 3 || wcsspn(text,L"0123456789") != size_t(n) || (rgb[i] = _wtoi(text)) > 255) valid = false;
        }
        if (valid) edit.color = RGB(rgb[0],rgb[1],rgb[2]);
    }
    if (valid) {
        if (source != IDC_HEX) SetDlgItemTextW(dlg,IDC_HEX,HexColor(edit.color).c_str());
        if (!source || source == IDC_HEX) {
            SetDlgItemInt(dlg,IDC_RED,GetRValue(edit.color),FALSE);
            SetDlgItemInt(dlg,IDC_GREEN,GetGValue(edit.color),FALSE);
            SetDlgItemInt(dlg,IDC_BLUE,GetBValue(edit.color),FALSE);
        }
        InvalidateRect(GetDlgItem(dlg,IDC_COLOR_PREVIEW),nullptr,FALSE);
    }
    SetDlgItemTextW(dlg,IDC_SECTION_NOTE,valid ? L"Enter #RRGGBB or RGB values from 0 to 255." :
                    source == IDC_HEX ? L"Use six hex digits, for example #168ADB." : L"Each RGB value must be between 0 and 255.");
    EnableWindow(GetDlgItem(dlg,IDOK),valid);
    edit.updating = false;
}

static INT_PTR CALLBACK ColorProc(HWND dlg,UINT msg,WPARAM wp,LPARAM lp) {
    if (msg == WM_INITDIALOG) {
        SetWindowLongPtrW(dlg,DWLP_USER,lp);
        auto& edit = *reinterpret_cast<ColorEdit*>(lp);
        StylePopup(dlg,IDD_COLOR);
        SetDlgItemTextW(dlg,IDC_DIALOG_TITLE,(std::wstring(L"Edit color: ")+edit.name).c_str());
        SyncColor(dlg,edit,0);
        return TRUE;
    }
    if (msg != WM_COMMAND) return FALSE;
    auto& edit = *reinterpret_cast<ColorEdit*>(GetWindowLongPtrW(dlg,DWLP_USER));
    int id = LOWORD(wp);
    if (HIWORD(wp) == EN_CHANGE) SyncColor(dlg,edit,id);
    else if (id == IDCANCEL || (id == IDOK && IsWindowEnabled(GetDlgItem(dlg,IDOK)))) EndDialog(dlg,id);
    else if (id == IDC_MORE_COLORS) {
        static COLORREF custom[16]{};
        CHOOSECOLORW cc{sizeof(cc)};
        cc.hwndOwner = dlg;
        cc.lpCustColors = custom;
        cc.rgbResult = edit.color;
        cc.Flags = CC_FULLOPEN | CC_RGBINIT;
        if (ChooseColorW(&cc)) { edit.color = cc.rgbResult; SyncColor(dlg,edit,0); }
    } else return FALSE;
    return TRUE;
}

static bool EditColor(HWND owner, COLORREF& color, const wchar_t* name) {
    ColorEdit edit{color,name};
    if (DialogBoxParamW(GetModuleHandleW(nullptr),MAKEINTRESOURCEW(IDD_COLOR),owner,ColorProc,(LPARAM)&edit) != IDOK) return false;
    color = edit.color;
    return true;
}

static void SelectTheme(HWND dlg, ThemeEdit& edit, int index) {
    HWND list = GetDlgItem(dlg,IDC_THEME_LIST);
    edit.selected = std::min(index,int(edit.items.size())-1);
    bool any = edit.selected >= 0;
    SendMessageW(list,CB_SETCURSEL,edit.selected,0);
    SetDlgItemTextW(dlg,IDC_THEME_NAME,any ? edit.items[edit.selected].name.c_str() : L"");
    for (int id : {IDC_THEME_LIST,IDC_THEME_RENAME,IDC_THEME_DELETE,IDC_THEME_EXPORT,IDOK})
        EnableWindow(GetDlgItem(dlg,id),any);
    InvalidateRect(GetDlgItem(dlg,IDC_THEME_PREVIEW),nullptr,FALSE);
    InvalidateRect(GetDlgItem(dlg,IDC_THEME_SAMPLE),nullptr,FALSE);
    SetDlgItemTextW(dlg,IDC_SECTION_NOTE,L"Click Done or Use theme, then Apply in Settings to save changes.");
}

static void RefreshThemes(HWND dlg, ThemeEdit& edit, int index) {
    HWND list = GetDlgItem(dlg,IDC_THEME_LIST);
    SendMessageW(list,CB_RESETCONTENT,0,0);
    for (const auto& theme : edit.items) SendMessageW(list,CB_ADDSTRING,0,(LPARAM)theme.name.c_str());
    SelectTheme(dlg,edit,index);
}

static INT_PTR CALLBACK ThemesProc(HWND dlg,UINT msg,WPARAM wp,LPARAM lp) {
    if (msg == WM_INITDIALOG) {
        SetWindowLongPtrW(dlg,DWLP_USER,lp);
        StylePopup(dlg,IDD_THEMES);
        auto& edit = *reinterpret_cast<ThemeEdit*>(lp);
        SendDlgItemMessageW(dlg,IDC_THEME_NAME,EM_LIMITTEXT,MaxThemeName,0);
        SendDlgItemMessageW(dlg,IDC_THEME_NAME,EM_SETCUEBANNER,FALSE,(LPARAM)L"Enter a theme name");
        RefreshThemes(dlg,edit,std::max(0,edit.selected));
        return TRUE;
    }
    if (msg != WM_COMMAND) return FALSE;
    auto& edit = *reinterpret_cast<ThemeEdit*>(GetWindowLongPtrW(dlg,DWLP_USER));
    const int id = LOWORD(wp);
    int index = edit.selected;
    auto note = [dlg](const wchar_t* text) { SetDlgItemTextW(dlg,IDC_SECTION_NOTE,text); };
    if (id == IDCANCEL || id == IDC_THEME_DONE || (id == IDOK && index >= 0)) {
        EndDialog(dlg,id);
    } else if (id == IDC_THEME_LIST && HIWORD(wp) == CBN_SELCHANGE) {
        SelectTheme(dlg,edit,int(SendDlgItemMessageW(dlg,id,CB_GETCURSEL,0,0)));
    } else if (id == IDC_THEME_DELETE && index >= 0) {
        edit.items.erase(edit.items.begin()+index);
        RefreshThemes(dlg,edit,index);
        note(L"Theme removed. Cancel to discard changes to your themes.");
    } else if (id == IDC_THEME_ADD || id == IDC_THEME_IMPORT || id == IDC_THEME_EXPORT || (id == IDC_THEME_RENAME && index >= 0)) {
        CustomTheme next{L"",edit.current};
        if (id == IDC_THEME_IMPORT || id == IDC_THEME_EXPORT) {
            bool save = id == IDC_THEME_EXPORT;
            if (save && index < 0) return TRUE;
            wchar_t path[MAX_PATH]{};
            OPENFILENAMEW dialog{sizeof(dialog)};
            dialog.hwndOwner = dlg;
            dialog.lpstrFilter = L"TaskbarMonitor theme (*.tbmtheme)\0*.tbmtheme\0";
            dialog.lpstrDefExt = L"tbmtheme";
            dialog.lpstrFile = path;
            dialog.nMaxFile = _countof(path);
            dialog.Flags = OFN_EXPLORER | OFN_NOCHANGEDIR | OFN_DONTADDTORECENT | OFN_PATHMUSTEXIST |
                           (save ? OFN_OVERWRITEPROMPT : OFN_FILEMUSTEXIST);
            if (!(save ? GetSaveFileNameW(&dialog) : GetOpenFileNameW(&dialog))) {
                if (CommDlgExtendedError()) note(L"Windows couldn't open the file dialog. Try again.");
                return TRUE;
            }
            if (save) {
                note(WriteThemeFile(path,edit.items[index]) ? L"Theme exported." : L"Couldn't save this file. Choose a different location.");
                return TRUE;
            }
            if (!ReadThemeFile(path,next)) { note(L"Can't read this theme. Choose a valid TaskbarMonitor theme file."); return TRUE; }
        } else {
            wchar_t name[MaxThemeName+1];
            GetDlgItemTextW(dlg,IDC_THEME_NAME,name,_countof(name));
            next.name = name;
        }
        bool rename = id == IDC_THEME_RENAME;
        if (!ValidThemeName(edit.items,next.name,rename ? index : -1)) {
            note(id == IDC_THEME_IMPORT ? L"That name is already in use. Rename the existing theme first." :
                 L"Enter a unique name without leading or trailing spaces.");
            SetFocus(GetDlgItem(dlg,IDC_THEME_NAME));
            return TRUE;
        }
        if (rename) edit.items[index].name = next.name;
        else {
            if (edit.items.size() >= MaxThemes) { note(L"You can save 64 themes. Remove one to add another."); return TRUE; }
            index = int(edit.items.size());
            edit.items.push_back(next);
        }
        RefreshThemes(dlg,edit,index);
    } else return FALSE;
    return TRUE;
}

static void UsePalette(HWND hwnd, const Palette& palette, int index) {
    for (size_t i=0; i<palette.size(); ++i) *swatchColors[i] = palette[i];
    SendDlgItemMessageW(hwnd,IDC_COMBO_THEME,CB_SETCURSEL,THEME_CUSTOM,0);
    SendDlgItemMessageW(hwnd,IDC_COMBO_PRESET,CB_SETCURSEL,index,0);
    UpdateColorPickerAvailability(hwnd);
    ApplySettingsTheme(hwnd);
    InvalidatePreview(hwnd);
}

static void ManageThemes(HWND hwnd) {
    auto draft = ReadSettings(hwnd);
    ThemeEdit edit{CurrentPalette(),themes,PresetIndex(draft)-int(_countof(themePresets))-1};
    if (draft.themeMode != THEME_CUSTOM) {
        COLORREF surface;
        auto c = ResolveTheme(draft,surface);
        edit.current = {c.label,c.value,c.upload,c.download,c.divider,c.background};
    }
    auto action = DialogBoxParamW(GetModuleHandleW(nullptr),MAKEINTRESOURCEW(IDD_THEMES),hwnd,ThemesProc,(LPARAM)&edit);
    if (action != IDOK && action != IDC_THEME_DONE) return;
    themes = std::move(edit.items);
    PopulatePresets(hwnd,PresetIndex(draft));
    if (action == IDOK) UsePalette(hwnd,themes[edit.selected].colors,int(_countof(themePresets))+1+edit.selected);
}

static INT_PTR CALLBACK RangesProc(HWND dlg,UINT msg,WPARAM wp,LPARAM lp) {
    if (msg == WM_INITDIALOG) {
        SetWindowLongPtrW(dlg,DWLP_USER,lp);
        auto& edit = *reinterpret_cast<RangeEdit*>(lp);
        StylePopup(dlg,IDD_RANGES);
        CheckDlgButton(dlg,IDC_DYNAMIC,edit.scale.enabled);
        SetDlgItemTextW(dlg,IDC_RANGE_UNIT,(std::wstring(L"Starts at (")+Series::units[edit.id]+L")").c_str());
        for (int i=0;i<3;++i) SetDlgItemInt(dlg,IDC_BOUND+i,edit.scale.limits[i],FALSE);
        for (int i=0;i<4;++i) SetDlgItemTextW(dlg,IDC_BAND+i,HexColor(edit.scale.colors[i]).c_str());
        return TRUE;
    }
    if (msg != WM_COMMAND) return FALSE;
    auto& scale = reinterpret_cast<RangeEdit*>(GetWindowLongPtrW(dlg,DWLP_USER))->scale;
    int id = LOWORD(wp);
    if (id >= IDC_BAND && id < IDC_BAND+4) {
        auto& color = scale.colors[id-IDC_BAND];
        if (EditColor(dlg,color,L"Range")) SetDlgItemTextW(dlg,id,HexColor(color).c_str());
    } else if (id == IDOK) {
        scale.enabled = IsDlgButtonChecked(dlg,IDC_DYNAMIC);
        for (int i=0;i<3;++i) {
            BOOL valid;
            UINT n = GetDlgItemInt(dlg,IDC_BOUND+i,&valid,FALSE);
            if (!valid || n > INT_MAX || (i && int(n) <= scale.limits[i-1])) {
                SetDlgItemTextW(dlg,IDC_DIALOG_NOTE,L"Enter three increasing limits.");
                SetFocus(GetDlgItem(dlg,IDC_BOUND+i));
                return TRUE;
            }
            scale.limits[i]=int(n);
        }
        EndDialog(dlg,IDOK);
    } else if (id == IDCANCEL) EndDialog(dlg,id);
    else return FALSE;
    return TRUE;
}

static void LoadStyle(HWND dlg,const MonitorConfig& c) {
    CheckDlgButton(dlg,IDC_CHK_STYLE_TRANSPARENT,c.transparentBg);
    CheckDlgButton(dlg,IDC_GRADIENT,c.visuals.gradient);
    SetDlgItemInt(dlg,IDC_OPACITY,c.visuals.opacity,FALSE);
    SetDlgItemInt(dlg,IDC_RADIUS,c.visuals.radius,FALSE);
    for (int id : {IDC_RADIUS,IDC_OPACITY}) EnableWindow(GetDlgItem(dlg,id),!c.transparentBg);
    InvalidateRect(GetDlgItem(dlg,IDC_STYLE_PREVIEW),nullptr,FALSE);
}

static INT_PTR CALLBACK StyleProc(HWND dlg,UINT msg,WPARAM wp,LPARAM lp) {
    if (msg == WM_INITDIALOG) {
        StylePopup(dlg,IDD_STYLE);
        LoadStyle(dlg,*reinterpret_cast<MonitorConfig*>(lp));
        SetWindowLongPtrW(dlg,DWLP_USER,lp);
        SetDlgItemTextW(dlg,IDC_SECTION_NOTE,L"Presets include colors, fonts, spacing and individual reading styles.");
        return TRUE;
    }
    if (msg != WM_COMMAND || !GetWindowLongPtrW(dlg,DWLP_USER)) return FALSE;
    auto& c = *reinterpret_cast<MonitorConfig*>(GetWindowLongPtrW(dlg,DWLP_USER));
    int id = LOWORD(wp);
    if (id == IDCANCEL) { EndDialog(dlg,id); return TRUE; }
    if (HIWORD(wp) != EN_CHANGE && HIWORD(wp) != BN_CLICKED) return FALSE;
    BOOL validA,validB;
    auto opacity = GetDlgItemInt(dlg,IDC_OPACITY,&validA,FALSE), radius = GetDlgItemInt(dlg,IDC_RADIUS,&validB,FALSE);
    bool valid = validA && validB && opacity <= 100 && radius <= 24;
    c.transparentBg = IsDlgButtonChecked(dlg,IDC_CHK_STYLE_TRANSPARENT);
    c.visuals.gradient = IsDlgButtonChecked(dlg,IDC_GRADIENT);
    for (int field : {IDC_OPACITY,IDC_RADIUS}) EnableWindow(GetDlgItem(dlg,field),!c.transparentBg);
    for (int button : {IDOK,IDC_STYLE_EXPORT}) EnableWindow(GetDlgItem(dlg,button),valid || c.transparentBg);
    if (valid) { c.visuals.opacity = opacity; c.visuals.radius = radius; }
    SetDlgItemTextW(dlg,IDC_SECTION_NOTE,!valid && !c.transparentBg ? L"Use 0 to 100 for opacity and 0 to 24 for corner radius." :
        L"Presets include colors, fonts, spacing and individual reading styles.");
    if (id == IDOK && (valid || c.transparentBg)) { EndDialog(dlg,IDOK); return TRUE; }
    if (id == IDC_STYLE_IMPORT || id == IDC_STYLE_EXPORT) {
        bool save = id == IDC_STYLE_EXPORT;
        wchar_t path[MAX_PATH]{};
        OPENFILENAMEW dialog{sizeof(dialog)};
        dialog.hwndOwner=dlg; dialog.lpstrFile=path; dialog.nMaxFile=_countof(path);
        dialog.lpstrFilter=L"TaskbarMonitor appearance (*.tbmstyle)\0*.tbmstyle\0";
        dialog.lpstrDefExt=L"tbmstyle";
        dialog.Flags=OFN_EXPLORER|OFN_NOCHANGEDIR|OFN_DONTADDTORECENT|OFN_PATHMUSTEXIST|(save?OFN_OVERWRITEPROMPT:OFN_FILEMUSTEXIST);
        if (!(save ? GetSaveFileNameW(&dialog) : GetOpenFileNameW(&dialog))) return TRUE;
        bool ok = save ? WriteAppearanceFile(path,c) : ReadAppearanceFile(path,c);
        if (ok && !save) {
            SetWindowLongPtrW(dlg,DWLP_USER,0);
            LoadStyle(dlg,c);
            SetWindowLongPtrW(dlg,DWLP_USER,(LONG_PTR)&c);
        }
        SetDlgItemTextW(dlg,IDC_SECTION_NOTE,ok ? (save ? L"Appearance exported." : L"Previewing imported appearance. Click OK to keep it.") :
            (save ? L"Couldn't write the file. Try another location." : L"Invalid or unreadable appearance file. Nothing changed."));
    }
    InvalidateRect(GetDlgItem(dlg,IDC_STYLE_PREVIEW),nullptr,FALSE);
    return TRUE;
}

static INT_PTR CALLBACK UnsavedProc(HWND dlg, UINT msg, WPARAM wp, LPARAM) {
    if (msg == WM_INITDIALOG) {
        StylePopup(dlg, IDD_UNSAVED);
        if (GetWindow(dlg, GW_OWNER) != g_hSettingsWnd) {
            SetDlgItemTextW(dlg, IDC_DIALOG_BODY, L"Keep these changes in Settings? Click Apply there to save them.");
            SetDlgItemTextW(dlg, IDOK, L"Keep changes");
        }
        return TRUE;
    }
    if (msg == WM_COMMAND && (LOWORD(wp) == IDOK || LOWORD(wp) == IDNO || LOWORD(wp) == IDCANCEL)) {
        EndDialog(dlg, LOWORD(wp));
        return TRUE;
    }
    return FALSE;
}

static INT_PTR ConfirmUnsaved(HWND owner) {
    return DialogBoxW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(IDD_UNSAVED), owner, UnsavedProc);
}

static void CancelEditor(HWND dlg, bool changed) {
    INT_PTR answer = changed ? ConfirmUnsaved(dlg) : IDNO;
    if (answer == IDNO) EndDialog(dlg, IDCANCEL);
    else if (answer == IDOK) SendMessageW(dlg, WM_COMMAND, IDOK, 0);
}

static void SetReadingVisible(MonitorConfig& c, int id, bool visible) {
    const auto bit = Series::bit(id);
    if (id >= Series::CpuClock) {
        if (visible) c.selection |= bit;
        else c.selection &= ~bit;
        return;
    }
    constexpr int group[] = {1,2,5,6,0,0,3,3,7,7,4,8};
    auto& on = c.*readings[group[id]].visible;
    if (!(bit & Series::pairs)) { on = visible; return; }
    const DWORD pair = bit | Series::bit(id ^ 1);
    if (!on) c.selection &= ~pair;
    if (visible) c.selection |= bit;
    else c.selection &= ~bit;
    on = (c.selection & pair) != 0;
    if (!on) c.selection |= pair;
}

static bool UpdateReadingStates(HWND dlg, const MonitorConfig& c) {
    MonitorConfig sampled;
    ULONGLONG time;
    auto latest = GetLatestMetrics(&sampled,&time);
    auto values = ReadingSnapshot(latest,time);
    auto stateOf = [&](int id) {
        if (!c.Shown(id) || (id >= Series::Vram && !c.useLibreHardware)) return ReadingState::Disabled;
        if (!time || !sampled.Shown(id) || ((id >= Series::Vram || Series::Temperature(id)) && c.useLibreHardware != sampled.useLibreHardware))
            return ReadingState::Pending;
        if ((id == Series::Battery || id == Series::Remaining || id == Series::Discharge) && !latest.hasBattery)
            return ReadingState::Unsupported;
        if ((id == Series::Remaining || id == Series::Discharge) && latest.batteryCharging) return ReadingState::Unavailable;
        if (!std::isfinite(values[id]) || values[id] < 0)
            return id >= Series::Vram && GetHardwareSensorStatus().running ? ReadingState::Unsupported : ReadingState::Unavailable;
        if ((id == Series::CpuTemp && latest.cpuTempEstimated) || (id == Series::GpuTemp && latest.gpuTempEstimated) ||
            id == Series::Remaining) return ReadingState::Estimated;
        return ReadingState::Available;
    };
    HWND list = GetDlgItem(dlg,IDC_READING);
    auto& states = Editor(dlg).states;
    bool changed = false;
    for (int id=0;id<Series::Count;++id) {
        auto state = stateOf(id);
        if (states[id] != state) {
            states[id] = state;
            changed = true;
        }
    }
    if (changed) InvalidateRect(list,nullptr,FALSE);
    int id = int(GetWindowLongPtrW(dlg,DWLP_USER));
    if (id < 0 || id >= Series::Count) return changed;
    auto state = stateOf(id);
    const wchar_t* text = L"Available";
    if (state == ReadingState::Disabled) text = !c.Shown(id) ? L"Disabled. Check Show on the taskbar to enable it." :
        L"Disabled. Enable built-in sensors in Temperatures.";
    if (state == ReadingState::Pending) text = !g_config.Shown(id) || c.useLibreHardware != g_config.useLibreHardware ?
        L"Pending. Click OK, then Apply to start monitoring." : L"Waiting for the first reading.";
    if (state == ReadingState::Estimated) text = id == Series::Remaining ? L"Estimated by Windows." : L"Estimated from load. Temperature alerts require a sensor.";
    if (state == ReadingState::Unsupported) text = id == Series::Battery || id == Series::Remaining || id == Series::Discharge ?
        L"Unsupported. No battery detected." : L"Unsupported. The current sensor source reports no value.";
    if (state == ReadingState::Unavailable) text =
        (id == Series::Remaining || id == Series::Discharge) && latest.batteryCharging ? L"Unavailable while charging. Disconnect power to measure discharge." :
        id == Series::Wifi ? L"Unavailable. Check your Wi-Fi connection and location permissions." :
        id == Series::Latency ? L"Unavailable. Check your connection and gateway." :
        id >= Series::Vram ? L"Unavailable. Try Refresh sensors in Temperatures." : L"Unavailable. Check the source or wait for the next sample.";
    HWND label = GetDlgItem(dlg,IDC_SENSOR_STATE);
    wchar_t current[128];
    GetWindowTextW(label,current,_countof(current));
    if (wcscmp(current,text)) {
        SetWindowLongPtrW(label,GWLP_USERDATA,int(state));
        SetWindowTextW(label,text);
        InvalidateRect(label,nullptr,FALSE);
    }
    return changed;
}

static void RefreshReadingPreviews(HWND dlg, const MonitorConfig& c, bool visibilityChanged) {
    ShowUnsavedLabel(dlg, !SameSettings(c, ReadSettings(g_hSettingsWnd)));
    if (visibilityChanged) {
        UpdateReadingStates(dlg,c);
        int count = 0;
        for (int i=0; i<Series::Count; ++i) if (c.Shown(i)) ++count;
        std::wstring summary = std::to_wstring(count) + L" of " + std::to_wstring(Series::Count) + L" enabled";
        SetDlgItemTextW(dlg,IDC_READING_COUNT,summary.c_str());
        InvalidateRect(GetDlgItem(dlg,IDC_READING),nullptr,FALSE);
    }
    InvalidateRect(GetDlgItem(dlg,IDC_READING_PREVIEW),nullptr,FALSE);
    InvalidateRect(GetDlgItem(dlg,IDC_LAYOUT_PREVIEW),nullptr,FALSE);
}

static void LoadReading(HWND dlg, const MonitorConfig& c, int id) {
    DWORD mask = Editor(dlg).selected;
    int count = 0;
    for (DWORD bits=mask; bits; bits &= bits-1) ++count;
    bool many = count > 1;
    const auto& r = c.appearance.reading[id];
    // Setting edit text sends synchronous EN_CHANGE notifications.
    SetWindowLongPtrW(dlg,DWLP_USER,-1);
    SetDlgItemTextW(dlg,IDC_READING_NAME,!count ? L"No matches" : many ? (std::to_wstring(count)+L" readings selected").c_str() : Series::titles[id]);
    for (int item : {IDC_PIN,IDC_FAVORITE,IDC_VISIBLE,IDC_LABEL_MODE,IDC_HIDE_UNITS,IDC_INK,IDC_LABEL_INK,IDC_USE_THEME,IDC_RESET_STYLE,IDC_RANGES})
        EnableWindow(GetDlgItem(dlg,item),count != 0);
    CheckDlgButton(dlg,IDC_PIN,(c.visuals.pinned & Series::bit(id)) != 0);
    CheckDlgButton(dlg,IDC_FAVORITE,(c.visuals.favorites & Series::bit(id)) != 0);
    CheckDlgButton(dlg,IDC_VISIBLE,c.Shown(id));
    SetDlgItemTextW(dlg,IDC_SHORT_LABEL,r.label);
    SendDlgItemMessageW(dlg,IDC_SHORT_LABEL,EM_SETCUEBANNER,FALSE,(LPARAM)Series::labels[id]);
    EnableWindow(GetDlgItem(dlg,IDC_SHORT_LABEL),count == 1 && r.labelMode != 2);
    for (int item : {IDC_WARNING,IDC_BELOW}) EnableWindow(GetDlgItem(dlg,item),count == 1);
    SendDlgItemMessageW(dlg,IDC_LABEL_MODE,CB_SETCURSEL,r.labelMode,0);
    SendDlgItemMessageW(dlg,IDC_PRECISION,CB_SETCURSEL,r.decimals+1,0);
    EnableWindow(GetDlgItem(dlg,IDC_PRECISION),many || (count && id != Series::Remaining && id != Series::Uptime));
    CheckDlgButton(dlg,IDC_HIDE_UNITS,r.hideUnits);
    CheckDlgButton(dlg,IDC_BELOW,r.low);
    SetDlgItemInt(dlg,IDC_WARNING,r.warning,FALSE);
    std::wstring label = std::wstring(L"Highlight (") + Series::units[id] + L")";
    SetDlgItemTextW(dlg,IDC_THRESHOLD_UNIT,label.c_str());
    for (int item : {IDC_LABEL_INK,IDC_INK}) InvalidateRect(GetDlgItem(dlg,item),nullptr,FALSE);
    SetDlgItemTextW(dlg,IDC_READING_HINT,!count ? L"Clear the search or change filters to see readings." :
        many ? L"Changes apply to all selected readings. Preview shows the focused one." :
        id >= Series::Vram ? L"Check Temperatures for sensor access. Hardware support varies." :
        id == Series::Latency ? L"Some routers ignore requests to the default IPv4 gateway." :
        id == Series::Wifi ? L"Windows may require location access for Wi-Fi signal strength." :
        id == Series::Received || id == Series::Sent ? L"Changing the network adapter resets the session total." :
        L"Set the highlight to 0 to turn it off. Configure notifications in Activity.");
    SetWindowLongPtrW(dlg,DWLP_USER,id);
    for (int item : {IDC_SENSOR_STATE,IDC_READING_PREVIEW}) ShowWindow(GetDlgItem(dlg,item),count ? SW_SHOWNA : SW_HIDE);
    RefreshReadingPreviews(dlg,c,true);
}

static void SelectReadings(HWND dlg) {
    auto& draft = Editor(dlg);
    HWND list = GetDlgItem(dlg,IDC_READING);
    int current = int(SendMessageW(list,LB_GETCARETINDEX,0,0));
    int id = -1;
    draft.selected = 0;
    int count = int(SendMessageW(list,LB_GETCOUNT,0,0));
    for (int i=0;i<count;++i) if (SendMessageW(list,LB_GETSEL,i,0) > 0) {
        int reading = int(SendMessageW(list,LB_GETITEMDATA,i,0));
        draft.selected |= Series::bit(reading);
        if (id < 0 || i == current) id = reading;
    }
    LoadReading(dlg,draft.config,std::max(0,id));
}

static void FilterReadings(HWND dlg, DWORD preferred) {
    auto& draft = Editor(dlg);
    auto& c = draft.config;
    HWND list = GetDlgItem(dlg,IDC_READING);
    wchar_t query[65];
    GetDlgItemTextW(dlg,IDC_FIND,query,_countof(query));
    CharLowerBuffW(query,DWORD(wcslen(query)));
    int group = int(SendDlgItemMessageW(dlg,IDC_GROUP,CB_GETCURSEL,0,0));
    int filter = int(SendDlgItemMessageW(dlg,IDC_FILTER,CB_GETCURSEL,0,0));
    constexpr int groups[] = {1,2,1,2,4,4,3,3,5,5,6,7,1,5,5,4,4,4,6,4,2,2,1,2,2,5,6,6};
    static_assert(_countof(groups)==Series::Count);
    SendMessageW(list,WM_SETREDRAW,FALSE,0);
    SendMessageW(list,LB_RESETCONTENT,0,0);
    int first = -1, count = 0;
    for (int id=0;id<Series::Count;++id) {
        auto state = draft.states[id];
        if ((group && group != groups[id]) || (filter == 1 && !c.Shown(id)) ||
            (filter == 2 && state != ReadingState::Available && state != ReadingState::Estimated) ||
            (filter == 3 && !(c.visuals.favorites & Series::bit(id)))) continue;
        std::wstring key = std::wstring(Series::titles[id])+L" "+Series::labels[id]+L" "+c.appearance.reading[id].label;
        CharLowerBuffW(key.data(),DWORD(key.size()));
        if (key.find(query)==std::wstring::npos) continue;
        int index = int(SendMessageW(list,LB_ADDSTRING,0,(LPARAM)Series::titles[id]));
        if (index < 0) continue;
        ++count;
        SendMessageW(list,LB_SETITEMDATA,index,id);
        if (preferred & Series::bit(id)) {
            SendMessageW(list,LB_SETSEL,TRUE,index);
            if (first < 0) first = index;
        }
    }
    if (count) {
        if (first < 0) { first = 0; SendMessageW(list,LB_SETSEL,TRUE,0); }
        SendMessageW(list,LB_SETCARETINDEX,first,FALSE);
        SendMessageW(list,LB_SETANCHORINDEX,first,0);
    }
    SendMessageW(list,WM_SETREDRAW,TRUE,0);
    ShowWindow(list,count ? SW_SHOWNA : SW_HIDE);
    ShowWindow(GetDlgItem(dlg,IDC_EMPTY),count ? SW_HIDE : SW_SHOWNA);
    for (int id : {IDC_SELECT_ALL,IDC_DESELECT_ALL}) EnableWindow(GetDlgItem(dlg,id),count != 0);
    SelectReadings(dlg);
}

static LRESULT CALLBACK ReadingListProc(HWND list,UINT msg,WPARAM wp,LPARAM lp,UINT_PTR,DWORD_PTR data) {
    auto toggle = [list]() {
        HWND dlg = GetParent(list);
        CheckDlgButton(dlg,IDC_VISIBLE,!IsDlgButtonChecked(dlg,IDC_VISIBLE));
        SendMessageW(dlg,WM_COMMAND,MAKEWPARAM(IDC_VISIBLE,BN_CLICKED),(LPARAM)GetDlgItem(dlg,IDC_VISIBLE));
    };
    if (msg == WM_KEYDOWN && wp == VK_SPACE) {
        if (!(lp & (1L<<30))) toggle();
        return 0;
    }
    if (msg == WM_CHAR && wp == L' ') return 0;
    if (msg == WM_LBUTTONDOWN && short(LOWORD(lp)) < reinterpret_cast<ui::Style*>(data)->px(ReadingCheckWidth)) {
        auto hit = SendMessageW(list,LB_ITEMFROMPOINT,0,lp);
        if (!HIWORD(hit) && LOWORD(hit) < Series::Count) {
            SetFocus(list);
            SendMessageW(list,LB_SETSEL,FALSE,-1);
            SendMessageW(list,LB_SETSEL,TRUE,LOWORD(hit));
            SendMessageW(list,LB_SETCARETINDEX,LOWORD(hit),FALSE);
            SendMessageW(list,LB_SETANCHORINDEX,LOWORD(hit),0);
            SendMessageW(GetParent(list),WM_COMMAND,MAKEWPARAM(IDC_READING,LBN_SELCHANGE),(LPARAM)list);
            toggle();
            return 0;
        }
    }
    return DefSubclassProc(list,msg,wp,lp);
}

static void UpdateRotation(HWND dlg, const Appearance& a) {
    KillTimer(dlg,TIMER_ROTATE);
    EnableWindow(GetDlgItem(dlg,IDC_SECONDS),a.mode == Rotating);
    if (a.mode == Rotating) SetTimer(dlg,TIMER_ROTATE,a.rotationSec*1000,nullptr);
}

static void LoadReadingOptions(HWND dlg, const MonitorConfig& c, int id) {
    SetWindowLongPtrW(dlg,DWLP_USER,-1);
    SendDlgItemMessageW(dlg,IDC_MODE,CB_SETCURSEL,c.appearance.mode,0);
    CheckDlgButton(dlg,IDC_TOOLTIPS,c.appearance.tooltips);
    CheckDlgButton(dlg,IDC_FAHRENHEIT,c.appearance.fahrenheit);
    SetDlgItemInt(dlg,IDC_SECONDS,c.appearance.rotationSec,FALSE);
    UpdateRotation(dlg,c.appearance);
    UpdateReadingStates(dlg,c);
    FilterReadings(dlg,Series::bit(id));
}

static INT_PTR CALLBACK ReadingsProc(HWND dlg,UINT msg,WPARAM wp,LPARAM lp) {
    if (msg == WM_INITDIALOG) {
        auto& draft = *reinterpret_cast<ReadingDraft*>(lp);
        SetWindowLongPtrW(dlg,GWLP_USERDATA,lp);
        SetWindowLongPtrW(dlg,DWLP_USER,-1);
        StylePopup(dlg,IDD_READINGS);
        DWORD_PTR data = 0;
        if (GetWindowSubclass(dlg,PopupProc,IDD_READINGS,&data))
            SetWindowSubclass(GetDlgItem(dlg,IDC_READING),ReadingListProc,1,data);
        const auto& c = draft.config;
        for (auto name : {L"All groups",L"CPU",L"GPU",L"Memory",L"Network",L"Storage",L"Power",L"System"})
            SendDlgItemMessageW(dlg,IDC_GROUP,CB_ADDSTRING,0,(LPARAM)name);
        for (auto name : {L"All",L"Enabled",L"Available",L"Favorites"})
            SendDlgItemMessageW(dlg,IDC_FILTER,CB_ADDSTRING,0,(LPARAM)name);
        for (int control : {IDC_GROUP,IDC_FILTER}) SendDlgItemMessageW(dlg,control,CB_SETCURSEL,0,0);
        SendDlgItemMessageW(dlg,IDC_FIND,EM_LIMITTEXT,64,0);
        SendDlgItemMessageW(dlg,IDC_FIND,EM_SETCUEBANNER,FALSE,(LPARAM)L"Search readings");
        for (auto name : {L"Classic",L"Compact",L"Mini graphs",L"Rotating pairs"}) SendDlgItemMessageW(dlg,IDC_MODE,CB_ADDSTRING,0,(LPARAM)name);
        for (auto name : {L"Automatic",L"Text",L"Icon",L"Icon and text"}) SendDlgItemMessageW(dlg,IDC_LABEL_MODE,CB_ADDSTRING,0,(LPARAM)name);
        for (auto name : {L"Auto",L"0",L"1",L"2",L"3"}) SendDlgItemMessageW(dlg,IDC_PRECISION,CB_ADDSTRING,0,(LPARAM)name);
        SendDlgItemMessageW(dlg,IDC_SHORT_LABEL,EM_LIMITTEXT,12,0);
        SendDlgItemMessageW(dlg,IDC_WARNING,EM_LIMITTEXT,9,0);
        LoadReadingOptions(dlg,c,draft.first);
        SetTimer(dlg,1,1000,nullptr);
        return TRUE;
    }
    if (msg == WM_TIMER && wp == 1) {
        auto& draft = Editor(dlg);
        if (UpdateReadingStates(dlg,draft.config) && SendDlgItemMessageW(dlg,IDC_FILTER,CB_GETCURSEL,0,0)==2)
            FilterReadings(dlg,draft.selected);
        if (IsDlgButtonChecked(dlg,IDC_LIVE)) RefreshReadingPreviews(dlg,draft.config,false);
        return TRUE;
    }
    if (msg == WM_TIMER && wp == TIMER_ROTATE) {
        InvalidateRect(GetDlgItem(dlg,IDC_LAYOUT_PREVIEW),nullptr,FALSE);
        return TRUE;
    }
    if (msg != WM_COMMAND) return FALSE;
    int cmd = LOWORD(wp);
    int id = int(GetWindowLongPtrW(dlg,DWLP_USER));
    if (id < 0 || id >= Series::Count) return FALSE;
    const int event = HIWORD(wp);
    if (event != BN_CLICKED && event != CBN_SELCHANGE && event != EN_CHANGE) return FALSE;
    auto& draft = Editor(dlg);
    auto& c = draft.config;
    auto selected = [&](int control) { return int(SendDlgItemMessageW(dlg,control,CB_GETCURSEL,0,0)); };
    if (cmd == IDC_READING) { SelectReadings(dlg); return TRUE; }
    if (cmd == IDC_FIND || cmd == IDC_FILTER || cmd == IDC_GROUP) { FilterReadings(dlg,draft.selected); return TRUE; }
    if (cmd == IDC_SELECT_ALL || cmd == IDC_DESELECT_ALL) {
        int count = int(SendDlgItemMessageW(dlg,IDC_READING,LB_GETCOUNT,0,0));
        for (int i=0;i<count;++i) SetReadingVisible(c,int(SendDlgItemMessageW(dlg,IDC_READING,LB_GETITEMDATA,i,0)),cmd==IDC_SELECT_ALL);
        UpdateReadingStates(dlg,c);
        FilterReadings(dlg,draft.selected);
        return TRUE;
    }
    if (cmd == IDC_UNDO) {
        c = ReadSettings(g_hSettingsWnd);
        LoadReadingOptions(dlg,c,id);
        return TRUE;
    }
    if (cmd == IDCANCEL) {
        CancelEditor(dlg, !SameSettings(c, ReadSettings(g_hSettingsWnd)));
        return TRUE;
    }
    auto& r = c.appearance.reading[id];
    if (cmd == IDC_LIVE) SetDlgItemTextW(dlg,IDC_LAYOUT_LABEL,IsDlgButtonChecked(dlg,cmd) ? L"Current readings" : L"Sample preview");
    auto& a = c.appearance;
    a.mode = selected(IDC_MODE);
    a.fahrenheit = IsDlgButtonChecked(dlg,IDC_FAHRENHEIT);
    a.tooltips = IsDlgButtonChecked(dlg,IDC_TOOLTIPS);
    a.rotationSec = std::clamp(int(GetDlgItemInt(dlg,IDC_SECONDS,nullptr,FALSE)),1,300);
    if (cmd == IDC_MODE || cmd == IDC_SECONDS) UpdateRotation(dlg,a);
    if (cmd == IDOK) {
        EndDialog(dlg,IDOK);
        return TRUE;
    }
    COLORREF color = CLR_INVALID;
    RangeEdit range{c.visuals.scale[id],id};
    if (cmd == IDC_RANGES && DialogBoxParamW(GetModuleHandleW(nullptr),MAKEINTRESOURCEW(IDD_RANGES),dlg,RangesProc,(LPARAM)&range) != IDOK) return TRUE;
    if (cmd == IDC_INK || cmd == IDC_LABEL_INK) {
        COLORREF surface;
        auto palette = ResolveTheme(c,surface);
        color = r.color != CLR_INVALID ? r.color : id == Series::Upload ? palette.upload :
                          id == Series::Download ? palette.download : palette.value;
        if (cmd == IDC_LABEL_INK) color = c.visuals.scale[id].label == CLR_INVALID ? palette.label : c.visuals.scale[id].label;
        if (!EditColor(dlg,color,Series::titles[id])) return TRUE;
    }
    for (int i=0;i<Series::Count;++i) if (draft.selected & Series::bit(i)) {
        auto& item = a.reading[i];
        auto& scale = c.visuals.scale[i];
        switch (cmd) {
        case IDC_SHORT_LABEL: GetDlgItemTextW(dlg,cmd,item.label,_countof(item.label)); break;
        case IDC_VISIBLE: SetReadingVisible(c,i,IsDlgButtonChecked(dlg,cmd) != 0); break;
        case IDC_FAVORITE: case IDC_PIN: {
            auto& bits = cmd == IDC_PIN ? c.visuals.pinned : c.visuals.favorites;
            if (IsDlgButtonChecked(dlg,cmd)) bits |= Series::bit(i); else bits &= ~Series::bit(i);
            break;
        }
        case IDC_PRECISION: if (i != Series::Remaining && i != Series::Uptime) item.decimals = selected(cmd)-1; break;
        case IDC_LABEL_MODE: item.labelMode = selected(cmd); break;
        case IDC_HIDE_UNITS: item.hideUnits = IsDlgButtonChecked(dlg,cmd); break;
        case IDC_BELOW: item.low = IsDlgButtonChecked(dlg,cmd); break;
        case IDC_WARNING: item.warning = GetDlgItemInt(dlg,cmd,nullptr,FALSE); break;
        case IDC_RESET_STYLE: item = {}; scale = {}; break;
        case IDC_USE_THEME: item.color = scale.label = CLR_INVALID; scale.enabled = 0; break;
        case IDC_INK: item.color = color; break;
        case IDC_LABEL_INK: scale.label = color; break;
        case IDC_RANGES: {
            COLORREF label = scale.label;
            scale = range.scale;
            scale.label = label;
            break;
        }
        }
    }
    if ((cmd == IDC_VISIBLE || cmd == IDC_FAVORITE) && selected(IDC_FILTER)) {
        UpdateReadingStates(dlg,c);
        FilterReadings(dlg,draft.selected);
    } else if (cmd == IDC_SHORT_LABEL || cmd == IDC_WARNING || cmd == IDC_SECONDS || cmd == IDC_LIVE)
        RefreshReadingPreviews(dlg,c,false);
    else LoadReading(dlg,c,id);
    return TRUE;
}

static void EditReadings(HWND hwnd, int reading) {
    ReadingDraft draft{ReadSettings(hwnd),reading};
    if (DialogBoxParamW(GetModuleHandleW(nullptr),MAKEINTRESOURCEW(IDD_READINGS),hwnd,ReadingsProc,(LPARAM)&draft) != IDOK) return;
    appearance = draft.config.appearance;
    visuals = draft.config.visuals;
    selection = draft.config.selection;
    for (const auto& item : readings) CheckDlgButton(hwnd,item.id,draft.config.*item.visible);
    UpdateMetricControls(hwnd);
    UpdateUnsavedLabel(hwnd);
    InvalidatePreview(hwnd);
}

static void ToggleCharts(HWND owner) {
    SetChartsPaused(!ChartsPaused());
    const wchar_t* text = ChartsPaused() ? L"Resume" : L"Pause";
    SetDlgItemTextW(owner,IDC_PAUSE,text);
    if (owner != g_hSettingsWnd) SetDlgItemTextW(g_hSettingsWnd,IDC_PAUSE,text);
    InvalidateRect(g_hSettingsWnd,nullptr,FALSE);
}

static void InspectChart(HWND dlg,double fraction = -1) {
    int id = int(SendDlgItemMessageW(dlg,IDC_READING,CB_GETCURSEL,0,0));
    int compare = int(SendDlgItemMessageW(dlg,IDC_COMPARE,CB_GETCURSEL,0,0))-1;
    auto text = fraction >= 0 ? ChartPoint(id,compare,fraction) : std::wstring();
    if (text.empty()) text = compare < 0 ? L"Hover over the graph to inspect a sample." :
        id >= 0 && !wcscmp(Series::units[compare],Series::units[id]) ? L"Solid: reading. Dashed: comparison. Both use the same scale." :
        L"Solid: reading. Dashed: comparison. Each uses its own scale.";
    SetDlgItemTextW(dlg,IDC_POINT,text.c_str());
}

static LRESULT CALLBACK ChartProc(HWND chart,UINT msg,WPARAM wp,LPARAM lp,UINT_PTR,DWORD_PTR) {
    if (msg == WM_MOUSEMOVE) {
        RECT r; GetClientRect(chart,&r);
        int inset = MulDiv(8,ui::WindowDpi(chart),96);
        InspectChart(GetParent(chart),double(short(LOWORD(lp))-inset)/std::max(1,int(r.right)-2*inset));
        TRACKMOUSEEVENT track{sizeof(track),TME_LEAVE,chart,0};
        TrackMouseEvent(&track);
    } else if (msg == WM_MOUSELEAVE) InspectChart(GetParent(chart));
    return DefSubclassProc(chart,msg,wp,lp);
}

static INT_PTR CALLBACK StatsProc(HWND dlg,UINT msg,WPARAM wp,LPARAM lp) {
    if (msg == WM_INITDIALOG) {
        StylePopup(dlg,IDD_STATISTICS);
        int minutes = ReadSettings(GetWindow(dlg,GW_OWNER)).historyMinutes;
        std::wstring range = minutes == 60 ? L"Last hour" : minutes == 1 ? L"Last minute" : L"Last " + std::to_wstring(minutes) + L" minutes";
        SetDlgItemTextW(dlg,IDC_DIALOG_NOTE,range.c_str());
        SendDlgItemMessageW(dlg,IDC_COMPARE,CB_ADDSTRING,0,(LPARAM)L"None");
        for (auto name : Series::titles) for (int control : {IDC_READING,IDC_COMPARE})
            SendDlgItemMessageW(dlg,control,CB_ADDSTRING,0,(LPARAM)name);
        SendDlgItemMessageW(dlg,IDC_READING,CB_SETCURSEL,lp,0);
        SendDlgItemMessageW(dlg,IDC_COMPARE,CB_SETCURSEL,0,0);
        SetWindowSubclass(GetDlgItem(dlg,IDC_CHART),ChartProc,1,0);
        SetDlgItemTextW(dlg,IDC_PAUSE,ChartsPaused()? L"Resume" : L"Pause");
        InspectChart(dlg);
        SetTimer(dlg,1,1000,nullptr);
    } else if (msg == WM_COMMAND) {
        if (LOWORD(wp) == IDOK || LOWORD(wp) == IDCANCEL) { EndDialog(dlg,IDOK); return TRUE; }
        if (LOWORD(wp) == IDC_RESET_STATS) ResetSessionStats();
        if (LOWORD(wp) == IDC_PAUSE) ToggleCharts(dlg);
        if (HIWORD(wp) == CBN_SELCHANGE) InspectChart(dlg);
    } else if (msg == WM_TIMER && ChartsPaused()) return TRUE;
    else if (msg != WM_TIMER) return FALSE;
    int id = int(SendDlgItemMessageW(dlg,IDC_READING,CB_GETCURSEL,0,0));
    if (id < 0 || id >= Series::Count) return FALSE;
    // Keep a plain text equivalent for assistive technology.
    SetDlgItemTextW(dlg,IDC_SUMMARY,ReadingDetails(id).c_str());
    InvalidateRect(GetDlgItem(dlg,IDC_SUMMARY),nullptr,FALSE);
    InvalidateRect(GetDlgItem(dlg,IDC_CHART),nullptr,FALSE);
    return TRUE;
}

static bool ValidLimits(HWND owner,const MonitorConfig& c) {
    for (int i=0; i<Alert::Count; ++i) {
        int warning = c.alerts[i], critical = c.rules.critical[i];
        if (!critical || !warning || (Alert::lowThreshold(i) ? critical < warning : critical > warning)) continue;
        std::wstring msg = Alert::titles[i];
        msg += Alert::lowThreshold(i) ? L": the critical limit must be lower than the warning limit." : L": the critical limit must be higher than the warning limit.";
        MessageBoxW(owner,msg.c_str(),L"Alert rules",MB_OK | MB_ICONWARNING);
        return false;
    }
    return true;
}

static bool RulesChanged(HWND dlg) {
    if (IsDlgButtonChecked(dlg,IDC_RECOVER) != rules.recovery ||
        IsDlgButtonChecked(dlg,IDC_SENSOR_LOSS) != rules.sensorLoss) return true;
    for (int i=0; i<=Alert::Count; ++i) {
        BOOL valid;
        bool sustain = i == Alert::Count;
        int value = GetDlgItemInt(dlg,sustain ? IDC_SUSTAIN : IDC_CRITICAL+i,&valid,FALSE);
        if (!valid || value != (sustain ? rules.sustain : rules.critical[i])) return true;
    }
    for (int id : {IDC_QUIET_START,IDC_QUIET_END}) {
        int minutes = id == IDC_QUIET_START ? rules.quietStart : rules.quietEnd;
        wchar_t expected[12], actual[12];
        swprintf_s(expected,L"%02d:%02d",minutes/60,minutes%60);
        GetDlgItemTextW(dlg,id,actual,_countof(actual));
        if (wcscmp(actual,expected)) return true;
    }
    return false;
}

static INT_PTR CALLBACK RulesProc(HWND dlg,UINT msg,WPARAM wp,LPARAM lp) {
    if (msg == WM_INITDIALOG || (msg == WM_COMMAND && LOWORD(wp) == IDC_UNDO)) {
        if (msg == WM_INITDIALOG) StylePopup(dlg,IDD_RULES);
        else {
            lp = GetWindowLongPtrW(dlg,DWLP_USER);
            SetWindowLongPtrW(dlg,DWLP_USER,0);
            reinterpret_cast<MonitorConfig*>(lp)->rules = rules;
            ShowUnsavedLabel(dlg,false);
        }
        const auto& rule = reinterpret_cast<MonitorConfig*>(lp)->rules;
        for (int i=0; i<Alert::Count; ++i) SetDlgItemInt(dlg,IDC_CRITICAL+i,rule.critical[i],FALSE);
        SetDlgItemInt(dlg,IDC_SUSTAIN,rule.sustain,FALSE);
        CheckDlgButton(dlg,IDC_RECOVER,rule.recovery);
        CheckDlgButton(dlg,IDC_SENSOR_LOSS,rule.sensorLoss);
        for (int id : {IDC_QUIET_START,IDC_QUIET_END}) {
            int minutes = id == IDC_QUIET_START ? rule.quietStart : rule.quietEnd;
            wchar_t time[12];
            swprintf_s(time,L"%02d:%02d",minutes/60,minutes%60);
            SetDlgItemTextW(dlg,id,time);
            SendDlgItemMessageW(dlg,id,EM_LIMITTEXT,5,0);
        }
        SetWindowLongPtrW(dlg,DWLP_USER,lp);
        return TRUE;
    }
    if (msg != WM_COMMAND || !GetWindowLongPtrW(dlg,DWLP_USER)) return FALSE;
    if (LOWORD(wp) == IDCANCEL) { CancelEditor(dlg, RulesChanged(dlg)); return TRUE; }
    if (LOWORD(wp) != IDOK) {
        if (HIWORD(wp) == EN_CHANGE || HIWORD(wp) == BN_CLICKED) ShowUnsavedLabel(dlg, RulesChanged(dlg));
        return FALSE;
    }
    auto& c = *reinterpret_cast<MonitorConfig*>(GetWindowLongPtrW(dlg,DWLP_USER));
    auto& rule = c.rules;
    for (int i=0; i<=Alert::Count; ++i) {
        int id = i == Alert::Count ? IDC_SUSTAIN : IDC_CRITICAL+i;
        UINT maximum = i == Alert::Count ? 3600 : Alert::maximum[i];
        BOOL valid;
        UINT value = GetDlgItemInt(dlg,id,&valid,FALSE);
        if (!valid || value > maximum) {
            std::wstring text = L"Enter a number from 0 to " + std::to_wstring(maximum) + L".";
            MessageBoxW(dlg,text.c_str(),L"Alert rules",MB_OK | MB_ICONWARNING);
            SetFocus(GetDlgItem(dlg,id));
            return TRUE;
        }
        if (i == Alert::Count) rule.sustain = value;
        else rule.critical[i] = value;
    }
    if (!ValidLimits(dlg,c)) return TRUE;
    for (int id : {IDC_QUIET_START,IDC_QUIET_END}) {
        wchar_t time[8];
        int h,m;
        if (GetDlgItemTextW(dlg,id,time,_countof(time)) != 5 || time[2] != L':' ||
            swscanf(time,L"%2d:%2d",&h,&m) != 2 || h < 0 || h >= 24 || m < 0 || m >= 60 ||
            wcsspn(time,L"0123456789") != 2 || wcsspn(time+3,L"0123456789") != 2) {
            MessageBoxW(dlg,L"Use a 24-hour time such as 22:30.",L"Quiet hours",MB_OK | MB_ICONWARNING);
            SetFocus(GetDlgItem(dlg,id));
            return TRUE;
        }
        (id == IDC_QUIET_START ? rule.quietStart : rule.quietEnd) = 60*h + m;
    }
    rule.recovery = IsDlgButtonChecked(dlg,IDC_RECOVER);
    rule.sensorLoss = IsDlgButtonChecked(dlg,IDC_SENSOR_LOSS);
    EndDialog(dlg,IDOK);
    return TRUE;
}

static INT_PTR CALLBACK EventsProc(HWND dlg,UINT msg,WPARAM wp,LPARAM) {
    if (msg == WM_INITDIALOG) {
        StylePopup(dlg,IDD_EVENTS);
        for (auto name : {L"On",L"Mute for 15 minutes",L"Mute for 1 hour",L"Mute until restart"})
            SendDlgItemMessageW(dlg,IDC_MUTE,CB_ADDSTRING,0,(LPARAM)name);
        SetTimer(dlg,1,1000,nullptr);
    } else if (msg == WM_COMMAND) {
        if (LOWORD(wp) == IDC_MUTE && HIWORD(wp) == CBN_SELCHANGE)
            MuteNotifications(int(SendDlgItemMessageW(dlg,IDC_MUTE,CB_GETCURSEL,0,0)));
        if (LOWORD(wp) == IDOK || LOWORD(wp) == IDCANCEL) EndDialog(dlg,IDOK);
        return TRUE;
    } else if (msg != WM_TIMER) return FALSE;
    if (!SendDlgItemMessageW(dlg,IDC_MUTE,CB_GETDROPPEDSTATE,0,0))
        SendDlgItemMessageW(dlg,IDC_MUTE,CB_SETCURSEL,NotificationMute(),0);
    auto log = AlertLog();
    std::wstring previous(log.size()+1,L'\0');
    int length = GetDlgItemTextW(dlg,IDC_LOG,previous.data(),int(previous.size()));
    if (log.compare(0,log.size(),previous.data(),length)) SetDlgItemTextW(dlg,IDC_LOG,log.c_str());
    return TRUE;
}

static INT_PTR CALLBACK AutomationProc(HWND dlg,UINT msg,WPARAM wp,LPARAM lp) {
    if (msg == WM_INITDIALOG) {
        StylePopup(dlg,IDD_AUTOMATION);
        SetWindowLongPtrW(dlg,DWLP_USER,lp);
        const auto& c = *reinterpret_cast<MonitorConfig*>(lp);
        const auto& a = c.automation;
        for (int i=0;i<5;++i) {
            HWND combo=GetDlgItem(dlg,IDC_AUTO_GAME+i);
            SendMessageW(combo,CB_ADDSTRING,0,(LPARAM)L"Manual");
            for (auto& name : c.profileNames) SendMessageW(combo,CB_ADDSTRING,0,(LPARAM)name);
            SendMessageW(combo,CB_SETCURSEL,a.profiles[i]+1,0);
        }
        for (int i=0;i<3;++i) {
            SetDlgItemTextW(dlg,IDC_APP_NAME+i,c.profileNames[i]);
            SendDlgItemMessageW(dlg,IDC_APP_RULES+i,EM_LIMITTEXT,127,0);
            SetDlgItemTextW(dlg,IDC_APP_RULES+i,a.appNames[i]);
        }
        CheckDlgButton(dlg,IDC_ADAPT,a.adaptive);
        CheckDlgButton(dlg,IDC_HIDE_FULL,a.hideFullscreen);
        CheckDlgButton(dlg,IDC_TO_TRAY,a.minimizeToTray);
        SetDlgItemInt(dlg,IDC_GAME_RATE,a.gameMs,FALSE);
        SetDlgItemInt(dlg,IDC_IDLE_RATE,a.idleMs,FALSE);
        SetDlgItemInt(dlg,IDC_BAT_RATE,a.batteryMs,FALSE);
        SetDlgItemInt(dlg,IDC_IDLE_TIME,a.idleSeconds,FALSE);
        SendDlgItemMessageW(dlg,IDC_HOT_TOGGLE,HKM_SETHOTKEY,a.toggle,0);
        SendDlgItemMessageW(dlg,IDC_HOT_PROFILE,HKM_SETHOTKEY,a.cycle,0);
        return TRUE;
    }
    if (msg != WM_COMMAND) return FALSE;
    if (LOWORD(wp)==IDCANCEL) { EndDialog(dlg,IDCANCEL); return TRUE; }
    if (LOWORD(wp)!=IDOK) return FALSE;
    auto& a = reinterpret_cast<MonitorConfig*>(GetWindowLongPtrW(dlg,DWLP_USER))->automation;
    for (int i=0;i<5;++i) a.profiles[i]=int(SendDlgItemMessageW(dlg,IDC_AUTO_GAME+i,CB_GETCURSEL,0,0))-1;
    for (int i=0;i<3;++i) GetDlgItemTextW(dlg,IDC_APP_RULES+i,a.appNames[i],128);
    a.adaptive = IsDlgButtonChecked(dlg,IDC_ADAPT);
    a.hideFullscreen = IsDlgButtonChecked(dlg,IDC_HIDE_FULL);
    a.minimizeToTray = IsDlgButtonChecked(dlg,IDC_TO_TRAY);
    a.gameMs = GetDlgItemInt(dlg,IDC_GAME_RATE,nullptr,FALSE);
    a.idleMs = GetDlgItemInt(dlg,IDC_IDLE_RATE,nullptr,FALSE);
    a.batteryMs = GetDlgItemInt(dlg,IDC_BAT_RATE,nullptr,FALSE);
    a.idleSeconds = GetDlgItemInt(dlg,IDC_IDLE_TIME,nullptr,FALSE);
    a.toggle = DWORD(SendDlgItemMessageW(dlg,IDC_HOT_TOGGLE,HKM_GETHOTKEY,0,0));
    a.cycle = DWORD(SendDlgItemMessageW(dlg,IDC_HOT_PROFILE,HKM_GETHOTKEY,0,0));
    if (!a.Valid()) {
        MessageBoxW(dlg,L"Use refresh rates from 100 to 10000 ms and an idle time from 5 to 3600 seconds.\n\n"
                        L"Enter app names like editor.exe, without paths. Use two different shortcuts with Ctrl or Alt and a letter, number or F1 to F11.",
                    L"Check automation settings",MB_OK | MB_ICONWARNING);
        return TRUE;
    }
    EndDialog(dlg,IDOK);
    return TRUE;
}

static void LoadSettingsControls(HWND hWnd, const MonitorConfig& initial, int page = -1) {
    auto load = [page](int id) { return page < 0 || page == id; };
    auto resetCombo = [hWnd](int id) {
        HWND combo = GetDlgItem(hWnd,id);
        SendMessageW(combo,CB_RESETCONTENT,0,0);
        return combo;
    };
    if (load(DashboardPage)) {
        for (int i=0; i<4; ++i) if (periods[i] == initial.historyMinutes)
            SendDlgItemMessageW(hWnd,IDC_PERIOD,CB_SETCURSEL,i,0);
        PreviewHistoryRange(initial.historyMinutes);
    }
    if (load(7)) {
        order = initial.order;
        profiles = initial.profiles;
        profileAlerts = initial.profileAlerts;
        activeProfileIndex = initial.activeProfile;
        for (int i = 0; i < 3; ++i) wcscpy_s(profileNames[i], initial.profileNames[i]);
        selectedProfile = std::clamp(initial.activeProfile, 0, 2);
        PopulateDisplays(GetDlgItem(hWnd, IDC_DISPLAY), initial.display);
        resetCombo(IDC_PROFILE);
        for (int i = 0; i < 3; ++i)
            SendDlgItemMessageW(hWnd, IDC_PROFILE, CB_ADDSTRING, 0, (LPARAM)profileNames[i]);
        SendDlgItemMessageW(hWnd, IDC_PROFILE, CB_SETCURSEL, selectedProfile, 0);
        SendDlgItemMessageW(hWnd, IDC_PROFILE_NAME, EM_LIMITTEXT, _countof(profileNames[0]) - 1, 0);
        SetDlgItemTextW(hWnd, IDC_PROFILE_NAME, profileNames[selectedProfile]);
    }
    if (load(6)) {
        rules = initial.rules;
        for (size_t i = 0; i < Alert::Count; ++i) {
            SetDlgItemInt(hWnd, alertIds[i], initial.alerts[i], FALSE);
            SendDlgItemMessageW(hWnd, alertIds[i], EM_LIMITTEXT, i == Alert::DiskFree ? 5 : 3, 0);
        }
        SetDlgItemInt(hWnd, IDC_ALERT_COOLDOWN, initial.alertCooldownSec, FALSE);
        SendDlgItemMessageW(hWnd, IDC_ALERT_COOLDOWN, EM_LIMITTEXT, 4, 0);
    }
    if (load(5)) {
        CheckDlgButton(hWnd, IDC_CHK_HARDWARE_SENSORS, initial.useLibreHardware);
        s_sensorCheckPending = false;
    }
    if (load(0)) {
        appearance = initial.appearance;
        visuals.favorites = initial.visuals.favorites;
        visuals.pinned = initial.visuals.pinned;
        visuals.scale = initial.visuals.scale;
        selection = initial.selection;
        HWND hComboDrive = resetCombo(IDC_COMBO_DRIVE);
        HWND hComboNetU = resetCombo(IDC_COMBO_NETUNIT);
        for (const auto& item : readings)
            CheckDlgButton(hWnd, item.id, initial.*item.visible ? BST_CHECKED : BST_UNCHECKED);

        DWORD drives = GetLogicalDrives();
        for (int i = 0; i < 26; ++i) {
            bool online = (drives & (1u << i)) != 0;
            bool selected = initial.targetDrive[0] == L'A' + i;
            if (!online && !selected) continue;
            wchar_t drive[24];
            swprintf_s(drive, L"%lc:\\%ls", L'A' + i, online ? L"" : L" offline");
            LRESULT index = SendMessageW(hComboDrive, CB_ADDSTRING, 0, (LPARAM)drive);
            if (selected) SendMessageW(hComboDrive, CB_SETCURSEL, index, 0);
        }

        SendMessageW(hComboNetU, CB_ADDSTRING, 0, (LPARAM)L"Bytes per second");
        SendMessageW(hComboNetU, CB_ADDSTRING, 0, (LPARAM)L"Bits per second");
        SendMessageW(hComboNetU, CB_SETCURSEL, initial.netUnit, 0);
        UpdateMetricControls(hWnd);
    }
    if (load(1)) {
        HWND hComboRows = resetCombo(IDC_COMBO_ROWS);
        CheckDlgButton(hWnd, IDC_CHK_DIVIDERS, initial.showDividers);
        UpdatePositionControls(hWnd, initial.alignment);

        SendMessageW(hComboRows, CB_ADDSTRING, 0, (LPARAM)L"Automatic");
        SendMessageW(hComboRows, CB_ADDSTRING, 0, (LPARAM)L"One row");
        SendMessageW(hComboRows, CB_ADDSTRING, 0, (LPARAM)L"Two rows");
        SendMessageW(hComboRows, CB_SETCURSEL, initial.rowMode, 0);

        SetDlgItemInt(hWnd,IDC_EDIT_OFFSETX,initial.offsetX,TRUE);
        SetDlgItemInt(hWnd,IDC_EDIT_OFFSETY,initial.offsetY,TRUE);
        SetDlgItemInt(hWnd,IDC_EDIT_SPACING,initial.itemSpacing,FALSE);
    }
    if (load(2)) {
        HWND hComboFont = resetCombo(IDC_COMBO_FONT);
        HWND hComboWeight = resetCombo(IDC_COMBO_FONTWEIGHT);
        SetDlgItemInt(hWnd,IDC_EDIT_FONTSIZE,initial.fontSize,FALSE);
        const wchar_t* popularFonts[] = {
            L"Segoe UI Variable Display", L"Segoe UI Variable Text", L"Segoe UI", 
            L"Cascadia Code", L"Consolas", L"Bahnschrift", L"Calibri", 
            L"Arial", L"Tahoma", L"Lucida Console"
        };
        for (const auto* font : popularFonts) {
            SendMessageW(hComboFont, CB_ADDSTRING, 0, (LPARAM)font);
        }
        int curFontIdx = (int)SendMessageW(hComboFont, CB_FINDSTRINGEXACT, -1, (LPARAM)initial.fontFamily);
        if (curFontIdx != CB_ERR) {
            SendMessageW(hComboFont, CB_SETCURSEL, curFontIdx, 0);
        } else {
            SetDlgItemTextW(hWnd, IDC_COMBO_FONT, initial.fontFamily);
        }

        SendMessageW(hComboWeight, CB_ADDSTRING, 0, (LPARAM)L"Normal");
        SendMessageW(hComboWeight, CB_ADDSTRING, 0, (LPARAM)L"Medium");
        SendMessageW(hComboWeight, CB_ADDSTRING, 0, (LPARAM)L"Semi-bold");
        SendMessageW(hComboWeight, CB_ADDSTRING, 0, (LPARAM)L"Bold");
        int wSel = (initial.fontWeight == FW_BOLD) ? 3 : (initial.fontWeight == FW_SEMIBOLD ? 2 : (initial.fontWeight == FW_MEDIUM ? 1 : 0));
        SendMessageW(hComboWeight, CB_SETCURSEL, wSel, 0);
    }
    if (load(3)) {
        visuals.opacity = initial.visuals.opacity;
        visuals.radius = initial.visuals.radius;
        visuals.gradient = initial.visuals.gradient;
        s_colLabel = initial.colLabel;
        s_colValue = initial.colValue;
        s_colNetUp = initial.colNetUp;
        s_colNetDown = initial.colNetDown;
        s_colDivider = initial.colDivider;
        s_colBg = initial.colBackground;
        CheckDlgButton(hWnd, IDC_CHK_TRANS_BG, initial.transparentBg);
        CheckDlgButton(hWnd, IDC_CHK_AUTOCONTRAST, initial.autoContrast);
        CheckDlgButton(hWnd, IDC_CHK_THEME_UI, initial.themeSettingsUi);
        HWND hComboTheme = resetCombo(IDC_COMBO_THEME);
        SendMessageW(hComboTheme, CB_ADDSTRING, 0, (LPARAM)L"Follow Windows");
        SendMessageW(hComboTheme, CB_ADDSTRING, 0, (LPARAM)L"Dark");
        SendMessageW(hComboTheme, CB_ADDSTRING, 0, (LPARAM)L"Light");
        SendMessageW(hComboTheme, CB_ADDSTRING, 0, (LPARAM)L"Custom");
        SendMessageW(hComboTheme, CB_SETCURSEL, initial.themeMode, 0);

        PopulatePresets(hWnd,PresetIndex(initial));

        UpdateColorPickerAvailability(hWnd);
    }
    if (load(4)) {
        automation = initial.automation;
        g_settingsThemeMode = initial.settingsTheme;
        HWND hComboSettingsTheme = resetCombo(IDC_COMBO_SETTINGSTHEME);
        PopulateAdapters(GetDlgItem(hWnd, IDC_COMBO_NETADAPTER), initial.netAdapter);
        SetDlgItemInt(hWnd,IDC_EDIT_RATE,initial.refreshRateMs,FALSE);
        CheckDlgButton(hWnd, IDC_CHK_CLICKTHROUGH, initial.clickThrough);
        CheckDlgButton(hWnd, IDC_CHK_AUTOUPDATE, initial.autoUpdate);
        CheckDlgButton(hWnd, IDC_CHK_HOTKEYS, initial.hotkeysEnabled);
        s_autostartCheckboxDirty = false;
        SendMessageW(hComboSettingsTheme, CB_ADDSTRING, 0, (LPARAM)L"Follow Windows");
        SendMessageW(hComboSettingsTheme, CB_ADDSTRING, 0, (LPARAM)L"Dark");
        SendMessageW(hComboSettingsTheme, CB_ADDSTRING, 0, (LPARAM)L"Light");
        SendMessageW(hComboSettingsTheme, CB_SETCURSEL, g_settingsThemeMode, 0);

        RefreshAutostartControls(hWnd, true);
    }
    if (load(3) || load(4)) ApplySettingsTheme(hWnd);
}

static LRESULT HandleSettingsMessage(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
    case WM_CREATE: {
        themes = savedThemes = LoadThemes();
        ui::FitWindow(hWnd, 824, 560);
        CreateControls(hWnd);
        LayoutSettingsControls(hWnd, ui::WindowDpi(hWnd));
        LoadSettingsControls(hWnd,g_config);
        ShowTabControls(hWnd,g_lastPage>=0 && g_lastPage<=AboutPage ? g_lastPage : DashboardPage);
        break;
    }

    case WM_GETMINMAXINFO: {
        auto* info = reinterpret_cast<MINMAXINFO*>(lParam);
        UINT dpi = ui::WindowDpi(hWnd);
        RECT r{0,0,MulDiv(760,dpi,96),MulDiv(424,dpi,96)};
        AdjustWindowRectEx(&r,DWORD(GetWindowLongPtrW(hWnd,GWL_STYLE)),FALSE,DWORD(GetWindowLongPtrW(hWnd,GWL_EXSTYLE)));
        info->ptMinTrackSize = {r.right-r.left,r.bottom-r.top};
        return 0;
    }
    case WM_SYSCOMMAND:
        if ((wParam & 0xfff0)==SC_MINIMIZE && g_config.automation.minimizeToTray) {
            ShowWindow(hWnd,SW_HIDE);
            SetDashboardPage(nullptr);
            SetDlgItemTextW(hWnd,IDC_PAUSE,L"Pause");
            return 0;
        }
        return DefWindowProcW(hWnd,msg,wParam,lParam);
    case WM_SIZE:
        if (!changingDpi && wParam != SIZE_MINIMIZED && hWnd == g_hSettingsWnd && GetDlgItem(hWnd,IDC_PAGE_TITLE)) {
            LayoutSettingsControls(hWnd,ui::WindowDpi(hWnd));
            if (g_currentTab==DashboardPage) SetDashboardPage(hWnd,DashboardBounds(hWnd));
        }
        return 0;

    case WM_ACTIVATE:
        if (LOWORD(wParam) != WA_INACTIVE) {
            RefreshAutostartControls(hWnd, !s_autostartCheckboxDirty);
        }
        return DefWindowProcW(hWnd, msg, wParam, lParam);

    case WM_TIMER:
        if (wParam == TileTimer) AdvanceTiles(hWnd);
        if (wParam == 3 && g_currentTab == AboutPage && IsWindowVisible(hWnd)) ShowDiagnostics(hWnd);
        if (wParam == SavedTimer) {
            KillTimer(hWnd,SavedTimer);
            ShowWindow(GetDlgItem(hWnd,IDC_SAVED),SW_HIDE);
        }
        return 0;
    case WM_DISPLAYCHANGE:
        PopulateDisplays(GetDlgItem(hWnd, IDC_DISPLAY), ReadSettings(hWnd).display);
        return 0;
    case WM_TASKBAR_SYNC:
        UpdatePositionControls(hWnd, int(SendDlgItemMessageW(hWnd, IDC_COMBO_ALIGN, CB_GETCURSEL, 0, 0)));
        LayoutSettingsControls(hWnd, style.dpi);
        ShowTabControls(hWnd, g_currentTab);
        return 0;
    case WM_DPICHANGED: {
        RECT rect = *reinterpret_cast<RECT*>(lParam);
        changingDpi = true;
        SetWindowPos(hWnd, NULL, rect.left, rect.top, rect.right - rect.left, rect.bottom - rect.top,
                     SWP_NOZORDER | SWP_NOACTIVATE);
        changingDpi = false;
        LayoutSettingsControls(hWnd, HIWORD(wParam));
        if (g_currentTab == DashboardPage) SetDashboardPage(hWnd, DashboardBounds(hWnd));
        return 0;
    }
    case WM_THEMECHANGED:
    case WM_SETTINGCHANGE:
    case WM_SYSCOLORCHANGE:
    case WM_DWMCOLORIZATIONCOLORCHANGED:
        ApplySettingsTheme(hWnd);
        return DefWindowProcW(hWnd, msg, wParam, lParam);
    case WM_ERASEBKGND:
        return TRUE;
    case WM_MOUSEMOVE:
    case WM_MOUSELEAVE:
        if (g_currentTab == DashboardPage) {
            double fraction;
            int hit = msg == WM_MOUSELEAVE ? -1 : DashboardHit({short(LOWORD(lParam)),short(HIWORD(lParam))},fraction);
            auto text = hit < 0 ? std::wstring() : ChartPoint(hit,-1,fraction);
            if (text.empty()) text = pages[DashboardPage].description;
            wchar_t old[256]; GetDlgItemTextW(hWnd,IDC_PAGE_DESCRIPTION,old,_countof(old));
            if (text != old) SetDlgItemTextW(hWnd,IDC_PAGE_DESCRIPTION,text.c_str());
            if (hit >= 0) {
                SetCursor(LoadCursorW(nullptr,IDC_HAND));
                TRACKMOUSEEVENT track{sizeof(track),TME_LEAVE,hWnd,0};
                TrackMouseEvent(&track);
            }
        }
        return 0;
    case WM_LBUTTONDOWN: {
        if (g_currentTab == DashboardPage) {
            double fraction;
            int id = DashboardHit({short(LOWORD(lParam)),short(HIWORD(lParam))},fraction);
            if (id >= 0) {
                DialogBoxParamW(GetModuleHandleW(nullptr),MAKEINTRESOURCEW(IDD_STATISTICS),hWnd,StatsProc,id);
                return 0;
            }
        }
        RECT search = SearchBox();
        if (PtInRect(&search, {LOWORD(lParam),HIWORD(lParam)})) {
            SetFocus(GetDlgItem(hWnd,IDC_SEARCH));
            return 0;
        }
        RECT client;
        GetClientRect(hWnd, &client);
        const int left = Px(224), right = PaneRight(client.right - Px(28), g_currentTab);
        for (const auto& row : rows) {
            if (row.page != g_currentTab || !IsTextField(row.id)) continue;
            int rowLeft = left, rowRight = right;
            RowBounds(row, left, right, rowLeft, rowRight);
            RECT box = NumberBox(rowRight, row);
            if (PtInRect(&box, {LOWORD(lParam), HIWORD(lParam)})) {
                SetFocus(GetDlgItem(hWnd, row.id));
                SendDlgItemMessageW(hWnd, row.id, EM_SETSEL, 0, -1);
                return 0;
            }
        }
        return DefWindowProcW(hWnd, msg, wParam, lParam);
    }
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(hWnd, &ps);
        RECT bounds = DashboardBounds(hWnd);
        if (g_currentTab == DashboardPage && EqualRect(&ps.rcPaint, &bounds)) {
            DrawDashboard(dc, bounds, style);
        } else {
            RECT client;
            GetClientRect(hWnd, &client);
            HDC buf = s_buffer.Ensure(dc, client.right, client.bottom);
            if (buf) {
                DrawPage(hWnd, buf, &ps.rcPaint);
                BitBlt(dc, ps.rcPaint.left, ps.rcPaint.top,
                       ps.rcPaint.right - ps.rcPaint.left, ps.rcPaint.bottom - ps.rcPaint.top,
                       buf, ps.rcPaint.left, ps.rcPaint.top, SRCCOPY);
            } else {
                DrawPage(hWnd, dc, &ps.rcPaint);
            }
        }
        EndPaint(hWnd, &ps);
        return 0;
    }
    case WM_PRINTCLIENT:
        DrawPage(hWnd, (HDC)wParam);
        return 0;
    case WM_CTLCOLORSTATIC: {
        int id = GetDlgCtrlID((HWND)lParam);
        bool note = id == IDC_SEARCH_EMPTY || id == IDC_PAGE_DESCRIPTION || id == IDC_LBL_PREVIEW_SIZE || id == IDC_LBL_AUTOSTART_STATUS ||
                    id == IDC_LBL_COLOR_NOTE || id == IDC_LBL_SENSOR_NOTE || id == IDC_ALERT_NOTE;
        bool card = id == IDC_VERSION || id == IDC_DIAGNOSTICS || id == IDC_LBL_SENSOR_STATUS || id == IDC_LBL_AUTOSTART_STATUS || id == IDC_LBL_ROWS ||
                    id == IDC_LBL_NETADAPTER || id == IDC_LBL_PROFILE_NAME || id == IDC_LBL_PRESET ||
                    (id >= IDC_LBL_DRIVE && id <= IDC_LBL_SETTINGSTHEME) || (id >= 1132 && id <= 1141);
        return ui::Background((HDC)wParam, card ? style.card : style.window, note ? style.secondary : style.text);
    }
    case WM_CTLCOLOREDIT:
    case WM_CTLCOLORLISTBOX:
        return ui::Background((HDC)wParam, GetDlgCtrlID((HWND)lParam) == IDC_SEARCH_RESULTS ? style.window : style.control, style.text);
    case WM_NOTIFY: {
        auto* hdr = (NMHDR*)lParam;
        if (hdr->code == NM_CUSTOMDRAW && ((NMCUSTOMDRAW*)hdr)->dwDrawStage == CDDS_PREPAINT) {
            DrawButton(*(NMCUSTOMDRAW*)hdr);
            return CDRF_SKIPDEFAULT;
        }
        break;
    }
    case WM_MEASUREITEM:
        ((MEASUREITEMSTRUCT*)lParam)->itemHeight = Px(32);
        return TRUE;
    case WM_DRAWITEM: {
        const auto& draw = *reinterpret_cast<DRAWITEMSTRUCT*>(lParam);
        if (draw.CtlID == IDC_UNSAVED || draw.CtlID == IDC_SAVED) DrawUnsavedLabel(draw,style);
        else if (draw.CtlID == IDC_SEARCH_RESULTS) DrawSearchHit(draw);
        else DrawOption(draw);
        return TRUE;
    }

    case WM_COMMAND: {
        int id = LOWORD(wParam);
        if (id == IDC_SEARCH || id == IDC_SEARCH_CLEAR || id == IDC_SEARCH_RESULTS) {
            if (id == IDC_SEARCH_CLEAR && HIWORD(wParam) == BN_CLICKED) {
                SetDlgItemTextW(hWnd,IDC_SEARCH,L"");
                SetFocus(GetDlgItem(hWnd,IDC_SEARCH));
            } else if (id == IDC_SEARCH && HIWORD(wParam) == EN_CHANGE) SearchSettings(hWnd);
            RECT box = SearchBox();
            InvalidateRect(hWnd,&box,FALSE);
            return 0;
        }
        if (id == IDC_PERIOD && HIWORD(wParam) == CBN_SELCHANGE) {
            PreviewHistoryRange(ReadSettings(hWnd).historyMinutes);
            InvalidateRect(hWnd,nullptr,FALSE);
            return 0;
        }
        if (id == IDC_CUSTOMIZE) {
            EditReadings(hWnd,0);
            return 0;
        }
        if (id == IDC_PAUSE) { ToggleCharts(hWnd); return 0; }
        if (id == IDC_UPDATE) {
            if (HasUnsavedChanges(hWnd)) SetDlgItemTextW(hWnd,IDC_PAGE_DESCRIPTION,L"Apply or undo your changes before checking for updates.");
            else if (IsProcessElevated()) ShellExecuteW(hWnd,L"open",L"https://github.com/kuy124/TaskbarMonitor/releases/latest",nullptr,nullptr,SW_SHOW);
            else SetDlgItemTextW(hWnd,IDC_PAGE_DESCRIPTION,CheckForUpdates(true) ? L"Update check started. Windows will show the result." : L"Could not start another check. Try again or open Changelog.");
            return 0;
        }
        if (id == IDC_GITHUB || id == IDC_CHANGELOG) {
            const wchar_t* url = id == IDC_GITHUB ? L"https://github.com/kuy124/TaskbarMonitor" : L"https://github.com/kuy124/TaskbarMonitor/releases";
            if ((INT_PTR)ShellExecuteW(hWnd,L"open",url,nullptr,nullptr,SW_SHOW)<=32)
                SetDlgItemTextW(hWnd,IDC_PAGE_DESCRIPTION,L"Unable to open the browser. Check your default browser settings.");
            return 0;
        }
        if (id == IDC_AUTOMATION) {
            auto draft = ReadSettings(hWnd);
            INITCOMMONCONTROLSEX init{sizeof(init),ICC_HOTKEY_CLASS};
            InitCommonControlsEx(&init);
            if (DialogBoxParamW(GetModuleHandleW(nullptr),MAKEINTRESOURCEW(IDD_AUTOMATION),hWnd,AutomationProc,(LPARAM)&draft)==IDOK)
                automation = draft.automation;
            return 0;
        }
        if (id == IDC_STATISTICS) {
            DialogBoxW(GetModuleHandleW(nullptr),MAKEINTRESOURCEW(IDD_STATISTICS),hWnd,StatsProc);
            return 0;
        }
        if (id == IDC_RULES) {
            auto draft = ReadSettings(hWnd);
            if (DialogBoxParamW(GetModuleHandleW(nullptr),MAKEINTRESOURCEW(IDD_RULES),hWnd,RulesProc,(LPARAM)&draft) == IDOK)
                rules = draft.rules;
            return 0;
        }
        if (id == IDC_EVENTS) {
            DialogBoxW(GetModuleHandleW(nullptr),MAKEINTRESOURCEW(IDD_EVENTS),hWnd,EventsProc);
            return 0;
        }
        if (id == IDC_PROFILE && HIWORD(wParam) == CBN_SELCHANGE) {
            int next = int(SendDlgItemMessageW(hWnd, IDC_PROFILE, CB_GETCURSEL, 0, 0));
            if (next >= 0 && next < 3 && next != selectedProfile) {
                CommitProfileName(hWnd, selectedProfile);
                selectedProfile = next;
                SetDlgItemTextW(hWnd, IDC_PROFILE_NAME, profileNames[selectedProfile]);
            }
            InvalidateRect((HWND)lParam, NULL, FALSE);
            return 0;
        }
        if (id == IDC_PROFILE_NAME && HIWORD(wParam) == EN_KILLFOCUS) {
            CommitProfileName(hWnd, selectedProfile);
            InvalidateFieldBox(hWnd, id);
            return 0;
        }
        if (id == IDC_LOAD_PROFILE || id == IDC_STORE_PROFILE) {
            int index = int(SendDlgItemMessageW(hWnd, IDC_PROFILE, CB_GETCURSEL, 0, 0));
            if (index < 0 || index >= (int)profiles.size()) return 0;
            CommitProfileName(hWnd, index);
            auto& p = profiles[index];
            if (id == IDC_STORE_PROFILE) {
                auto config = ReadSettings(hWnd);
                if (!ValidLimits(hWnd,config)) return 0;
                p = {0, DWORD(config.rowMode), DWORD(config.refreshRateMs), order};
                p.selection = config.selection;
                p.critical = config.rules.critical;
                for (int i = 0; i < _countof(readings); ++i) if (config.*readings[i].visible) p.visible |= 1u << i;
                profileAlerts[index] = config.alerts;
                activeProfileIndex = index;
                SetDlgItemTextW(hWnd, IDC_PAGE_DESCRIPTION, L"Current settings and alert limits copied to this profile. Click Apply to save.");
            } else {
                auto draft = ReadSettings(hWnd);
                if (!ApplyProfileToConfig(draft, index)) return 0;
                ShowProfileValues(hWnd, draft);
                SetDlgItemTextW(hWnd, IDC_PAGE_DESCRIPTION, L"Profile loaded. Click Apply to use this layout and its alerts.");
            }
            return 0;
        }
        if (IsTextField(id) && (HIWORD(wParam) == EN_SETFOCUS || HIWORD(wParam) == EN_KILLFOCUS)) {
            InvalidateFieldBox(hWnd, id);
            return 0;
        }
        if (HIWORD(wParam) == CBN_SELCHANGE || HIWORD(wParam) == CBN_CLOSEUP ||
            HIWORD(wParam) == CBN_SETFOCUS || HIWORD(wParam) == CBN_KILLFOCUS)
            InvalidateRect((HWND)lParam, NULL, FALSE);

        if (id == IDC_CHK_AUTOSTART && HIWORD(wParam) == BN_CLICKED) {
            s_autostartCheckboxDirty = (IsDlgButtonChecked(hWnd, id) == BST_CHECKED) !=
                                       (s_autostartStatusAtOpen == AUTOSTART_ENABLED);
            RefreshAutostartControls(hWnd, false);
            return 0;
        }

        if (id >= IDC_TAB_0 && id <= IDC_TAB_LAST && HIWORD(wParam) == BN_CLICKED) {
            if (id - IDC_TAB_BTN_BASE != g_currentTab) ShowTabControls(hWnd, id - IDC_TAB_BTN_BASE);
            return 0;
        }

        if (g_currentTab <= 3 && (HIWORD(wParam) == BN_CLICKED || HIWORD(wParam) == CBN_SELCHANGE ||
                                  HIWORD(wParam) == CBN_EDITCHANGE || HIWORD(wParam) == EN_CHANGE)) {
            if (id >= IDC_BTN_ESSENTIALS && id <= IDC_BTN_ALL_READINGS) {
                selection = Series::base;
                for (const auto& item : readings) {
                    bool on = id == IDC_BTN_ESSENTIALS ? item.essentials : id == IDC_BTN_PERFORMANCE ? item.performance : true;
                    CheckDlgButton(hWnd, item.id, on ? BST_CHECKED : BST_UNCHECKED);
                }
            }
            if (g_currentTab == 0 && HIWORD(wParam) == BN_CLICKED) UpdateMetricControls(hWnd);
            InvalidatePreview(hWnd);
        }

        if (id == IDC_BTN_SENSOR_NOTICES) {
            HardwareSensorStatus status = GetHardwareSensorStatus();
            const wchar_t* path = status.noticesPath.empty() ? L"" : status.noticesPath.c_str();
            if (path[0] == L'\0' || (INT_PTR)ShellExecuteW(hWnd, L"open", path, NULL, NULL, SW_SHOWNORMAL) <= 32)
                MessageBoxW(hWnd, L"Could not open the component licenses.", L"TaskbarMonitor", MB_OK | MB_ICONWARNING);
            return 0;
        }
        if (id == IDC_BTN_SENSOR_TEST || id == IDC_BTN_SENSOR_USE) {
            if (id == IDC_BTN_SENSOR_TEST) {
                s_sensorCheckPending = RequestHardwareSensorRefresh();
                UpdateSensorStatus(hWnd);
            } else {
                HardwareSensorStatus status = GetHardwareSensorStatus();
                if (!status.checked || !status.running ||
                    (status.temperatures.cpu < 0 && status.temperatures.gpu < 0)) return 0;
                CheckDlgButton(hWnd, IDC_CHK_HARDWARE_SENSORS, BST_CHECKED);
                if (status.temperatures.cpu >= 0) CheckDlgButton(hWnd, IDC_CHK_CPUTEMP, BST_CHECKED);
                if (status.temperatures.gpu >= 0) CheckDlgButton(hWnd, IDC_CHK_GPUTEMP, BST_CHECKED);
                ApplyCurrentSettings(hWnd);
            }
            return 0;
        }
        if (id == IDC_BTN_SENSOR_ELEVATE) {
            bool installDriver = NeedsCpuDriver(GetHardwareSensorStatus());
            if (IsWindowEnabled(GetDlgItem(hWnd, id)) && ApplyCurrentSettings(hWnd) && g_config.useLibreHardware)
                PostMessageW(g_hOwnerWnd, WM_REQUEST_ELEVATION, installDriver, 0);
            return 0;
        }

        if (id == IDC_COMBO_SETTINGSTHEME && HIWORD(wParam) == CBN_SELCHANGE) {
            g_settingsThemeMode = (int)SendMessageW(GetDlgItem(hWnd, IDC_COMBO_SETTINGSTHEME), CB_GETCURSEL, 0, 0);
            ApplySettingsTheme(hWnd);
            return 0;
        }

        if (id == IDC_COMBO_THEME && HIWORD(wParam) == CBN_SELCHANGE) {
            auto draft = ReadSettings(hWnd);
            SendDlgItemMessageW(hWnd, IDC_COMBO_PRESET, CB_SETCURSEL,
                                 PresetIndex(draft), 0);
            UpdateColorPickerAvailability(hWnd);
            if (IsDlgButtonChecked(hWnd, IDC_CHK_THEME_UI) == BST_CHECKED) ApplySettingsTheme(hWnd);
            InvalidatePreview(hWnd);
            return 0;
        }

        if (id == IDC_MANAGE_THEMES) {
            ManageThemes(hWnd);
            return 0;
        }
        if (id == IDC_STYLE) {
            auto draft = ReadSettings(hWnd);
            if (DialogBoxParamW(GetModuleHandleW(nullptr),MAKEINTRESOURCEW(IDD_STYLE),hWnd,StyleProc,(LPARAM)&draft)==IDOK) {
                SendMessageW(hWnd,WM_SETREDRAW,FALSE,0);
                for (int page : {0,1,2,3}) LoadSettingsControls(hWnd,draft,page);
                g_settingsThemeMode = draft.settingsTheme;
                SendDlgItemMessageW(hWnd,IDC_COMBO_SETTINGSTHEME,CB_SETCURSEL,g_settingsThemeMode,0);
                ApplySettingsTheme(hWnd);
                SendMessageW(hWnd,WM_SETREDRAW,TRUE,0);
                RedrawWindow(hWnd,nullptr,nullptr,RDW_INVALIDATE|RDW_ALLCHILDREN);
            }
            return 0;
        }
        if (id == IDC_COMBO_PRESET && HIWORD(wParam) == CBN_SELCHANGE) {
            int preset = int(SendDlgItemMessageW(hWnd, IDC_COMBO_PRESET, CB_GETCURSEL, 0, 0)) - 1;
            int custom = preset - int(_countof(themePresets));
            if (custom >= 0 && custom < int(themes.size())) UsePalette(hWnd,themes[custom].colors,preset+1);
            else if (preset >= 0 && preset < int(_countof(themePresets))) {
                const auto& p = themePresets[preset];
                UsePalette(hWnd,{p.label,p.value,p.upload,p.download,p.divider,p.background},preset+1);
            }
            return 0;
        }

        if (id == IDC_CHK_THEME_UI && HIWORD(wParam) == BN_CLICKED) {
            ApplySettingsTheme(hWnd);
            return 0;
        }

        if (id >= IDC_BTN_COL_LABEL && id <= IDC_BTN_COL_BG) {
            PickColor(hWnd,*swatchColors[id-IDC_BTN_COL_LABEL],id);
        } else if (id == IDC_BTN_DEFAULTS || id == IDC_RESET_PAGE || id == IDC_UNDO) {
            MonitorConfig defaults;
            SetDefaults(defaults);
            if (id == IDC_UNDO) themes = savedThemes;
            if (id == IDC_BTN_DEFAULTS) defaults.useLibreHardware = g_config.useLibreHardware;
            SendMessageW(hWnd,WM_SETREDRAW,FALSE,0);
            LoadSettingsControls(hWnd,id == IDC_UNDO ? g_config : defaults,id == IDC_RESET_PAGE ? g_currentTab : -1);
            ShowTabControls(hWnd,id == IDC_BTN_DEFAULTS ? DashboardPage : g_currentTab);
            SendMessageW(hWnd,WM_SETREDRAW,TRUE,0);
            RedrawWindow(hWnd,nullptr,nullptr,RDW_INVALIDATE | RDW_ALLCHILDREN);
        } else if (id == IDC_BTN_APPLY) {
            if (ApplyCurrentSettings(hWnd) && !HasUnsavedChanges(hWnd)) {
                HWND saved = GetDlgItem(hWnd,IDC_SAVED);
                ShowUnsavedLabel(hWnd,false);
                ShowWindow(saved,SW_SHOWNA);
                NotifyWinEvent(EVENT_OBJECT_LIVEREGIONCHANGED,saved,OBJID_CLIENT,CHILDID_SELF);
                SetTimer(hWnd,SavedTimer,2400,nullptr);
            }
        } else if (id == IDC_BTN_SAVE) {
            if (ApplyCurrentSettings(hWnd)) DestroyWindow(hWnd);
        } else if (id == IDC_BTN_CANCEL || id == IDCANCEL) {
            SendMessageW(hWnd, WM_CLOSE, 0, 0);
        }
        break;
    }

    case WM_CLOSE:
        if (!IsWindowEnabled(hWnd)) {
            SetForegroundWindow(GetLastActivePopup(hWnd));
            return 0;
        }
        if (HasUnsavedChanges(hWnd)) {
            if (IsIconic(hWnd)) ShowWindow(hWnd, SW_RESTORE);
            INT_PTR answer = ConfirmUnsaved(hWnd);
            if (answer != IDNO && (answer != IDOK || !ApplyCurrentSettings(hWnd))) return 0;
        }
        DestroyWindow(hWnd);
        break;

    case WM_DESTROY:
        RememberPage(g_currentTab);
        StopTileMotion(hWnd);
        PreviewHistoryRange(0);
        SetDashboardPage(nullptr);
        g_currentTab = DashboardPage;
        g_hSettingsWnd = NULL;
        break;
    case WM_NCDESTROY:
        if (s_logo) DestroyIcon(s_logo);
        s_logo = nullptr;
        s_buffer.Clear();
        style.ClearFonts();
        s_autostartCheckboxDirty = false;
        s_autostartStatusAtOpen = AUTOSTART_UNAVAILABLE;
        return DefWindowProcW(hWnd,msg,wParam,lParam);

    default:
        return DefWindowProcW(hWnd, msg, wParam, lParam);
    }
    return 0;
}

static LRESULT CALLBACK SettingsWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    const int event = HIWORD(wp);
    const bool edit = msg == WM_COMMAND && (event == BN_CLICKED || event == EN_CHANGE ||
        event == CBN_SELCHANGE || event == CBN_EDITCHANGE || event == CBN_CLOSEUP);
    // Apply and profile changes send nested edit notifications while fields are being populated.
    static bool handlingEdit = false;
    if (hwnd != g_hSettingsWnd || handlingEdit || (!edit && msg != WM_CLOSE))
        return HandleSettingsMessage(hwnd, msg, wp, lp);
    handlingEdit = true;
    LRESULT result = HandleSettingsMessage(hwnd, msg, wp, lp);
    handlingEdit = false;
    if (hwnd == g_hSettingsWnd) UpdateUnsavedLabel(hwnd);
    return result;
}

void SetSettingsOwner(HWND owner) { g_hOwnerWnd = owner; }

void ShowReadingMenu(HWND monitor, POINT point, int id) {
    if (id < 0 || id >= Series::Count || (g_hSettingsWnd && !IsWindowEnabled(g_hSettingsWnd))) return;
    enum { Stats=1, Edit, Alerts, Pin, Hide };
    HMENU menu = CreatePopupMenu();
    if (!menu) return;
    auto draft = g_hSettingsWnd ? ReadSettings(g_hSettingsWnd) : g_config;
    auto bit = Series::bit(id);
    int alert = -1;
    for (int i=0;i<Alert::Count;++i) if (Alert::series[i]==id) alert=i;
    AppendMenuW(menu,MF_DISABLED|MF_STRING,0,Series::titles[id]);
    AppendMenuW(menu,MF_SEPARATOR,0,nullptr);
    AppendMenuW(menu,MF_STRING,Stats,L"View statistics");
    AppendMenuW(menu,MF_STRING,Edit,L"Edit appearance");
    AppendMenuW(menu,MF_STRING,Alerts,alert < 0 ? L"Manage alerts" : L"Configure alert");
    AppendMenuW(menu,MF_SEPARATOR,0,nullptr);
    AppendMenuW(menu,MF_STRING,Pin,draft.visuals.pinned & bit ? L"Unpin reading" : L"Pin reading");
    AppendMenuW(menu,MF_STRING,Hide,L"Hide reading");
    SetForegroundWindow(monitor);
    int action = TrackPopupMenu(menu,TPM_RETURNCMD | TPM_RIGHTBUTTON | TPM_NONOTIFY,point.x,point.y,0,monitor,nullptr);
    DestroyMenu(menu);
    if (!action) return;
    if (action == Hide && g_autoProfile >= 0) {
        // Change just the active automatic profile, leaving the normal layout intact.
        auto active = MonitoringConfig();
        SetReadingVisible(active,id,false);
        auto& p = draft.profiles[g_autoProfile];
        p.visible = 0;
        for (int i=0;i<_countof(readings);++i) if (active.*readings[i].visible) p.visible |= 1u<<i;
        p.selection = active.selection;
    }
    if (action == Pin || action == Hide) {
        if (action == Pin) draft.visuals.pinned ^= bit;
        else if (g_autoProfile < 0) SetReadingVisible(draft,id,false);
        bool pending = g_hSettingsWnd && HasUnsavedChanges(g_hSettingsWnd);
        if (!pending) {
            auto old = g_config;
            g_config = draft;
            if (!SaveConfig(monitor)) { g_config = old; return; }
            UpdateAllMetrics();
            InvalidateRect(monitor,nullptr,FALSE);
        }
        if (g_hSettingsWnd) {
            profiles = draft.profiles;
            LoadSettingsControls(g_hSettingsWnd,draft,0);
            if (g_currentTab==7) LayoutTiles(g_hSettingsWnd);
            UpdateUnsavedLabel(g_hSettingsWnd);
            InvalidatePreview(g_hSettingsWnd);
        }
        if (!pending) return;
    }
    OpenSettingsWindow(GetModuleHandleW(nullptr),monitor);
    HWND hwnd=g_hSettingsWnd;
    if (!hwnd) return;
    SetDlgItemTextW(hwnd,IDC_SEARCH,L"");
    ShowTabControls(hwnd,action == Stats ? DashboardPage : action == Alerts ? 6 : 0);
    if (action == Stats) DialogBoxParamW(GetModuleHandleW(nullptr),MAKEINTRESOURCEW(IDD_STATISTICS),hwnd,StatsProc,id);
    if (action == Edit) EditReadings(hwnd,id);
    if (action == Alerts && alert >= 0) {
        HWND limit=GetDlgItem(hwnd,alertIds[alert]);
        SetFocus(limit);
        SendMessageW(limit,EM_SETSEL,0,-1);
    }
}

void OpenSettingsWindow(HINSTANCE hInstance, HWND hParentWnd) {
    g_hOwnerWnd = hParentWnd;

    if (g_hSettingsWnd && IsWindow(g_hSettingsWnd)) {
        RefreshAutostartControls(g_hSettingsWnd, !s_autostartCheckboxDirty);
        if (IsIconic(g_hSettingsWnd) || !IsWindowVisible(g_hSettingsWnd)) {
            ShowWindow(g_hSettingsWnd,SW_RESTORE);
            if (g_currentTab==DashboardPage) SetDashboardPage(g_hSettingsWnd,DashboardBounds(g_hSettingsWnd));
        }
        SetForegroundWindow(g_hSettingsWnd);
        return;
    }

    WNDCLASSEXW swc = { sizeof(WNDCLASSEXW) };
    swc.lpfnWndProc = SettingsWndProc;
    swc.hInstance = hInstance;
    swc.lpszClassName = L"TaskbarMonitorSettings";
    swc.hCursor = LoadCursor(NULL, IDC_ARROW);
    swc.hIcon = LoadIconW(hInstance, MAKEINTRESOURCEW(IDI_TASKBARMONITOR));
    swc.hIconSm = (HICON)LoadImageW(hInstance, MAKEINTRESOURCEW(IDI_TASKBARMONITOR),
                                   IMAGE_ICON, GetSystemMetrics(SM_CXSMICON),
                                   GetSystemMetrics(SM_CYSMICON), LR_SHARED);
    RegisterClassExW(&swc);

    g_hSettingsWnd = CreateWindowExW(WS_EX_COMPOSITED, swc.lpszClassName, L"TaskbarMonitor Settings",
        WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
        0, 0, 824, 560, NULL, NULL, hInstance, nullptr);
    if (!g_hSettingsWnd) return;
    UpdateUnsavedLabel(g_hSettingsWnd);
    // Show explicitly. WS_VISIBLE in the creation style is not honoured when
    // the process was started hidden, and an unshown settings window cannot
    // be reached by the user.
    ShowWindow(g_hSettingsWnd, SW_SHOW);
    SetForegroundWindow(g_hSettingsWnd);
}

void CloseSettingsWindow() {
    if (g_hSettingsWnd && IsWindow(g_hSettingsWnd)) {
        DestroyWindow(g_hSettingsWnd);
        g_hSettingsWnd = NULL;
    }
}
