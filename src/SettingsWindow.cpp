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
#include <string>
#include "TaskbarSync.h"
#include "Resource.h"
#include "WindowsUI.h"

// Tab Button IDs
#define IDC_TAB_BTN_BASE    1200
#define IDC_TAB_0           (IDC_TAB_BTN_BASE + 0) // Metrics
#define IDC_TAB_1           (IDC_TAB_BTN_BASE + 1) // Layout
#define IDC_TAB_2           (IDC_TAB_BTN_BASE + 2) // Typography
#define IDC_TAB_3           (IDC_TAB_BTN_BASE + 3) // Colors and Theme
#define IDC_TAB_4           (IDC_TAB_BTN_BASE + 4) // Advanced
#define IDC_TAB_LAST        (IDC_TAB_BTN_BASE + 8)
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
static int g_currentTab = DashboardPage;
static int g_settingsThemeMode = 0;
static AutostartStatus s_autostartStatusAtOpen = AUTOSTART_UNAVAILABLE;
static bool s_autostartCheckboxDirty = false;
static bool s_sensorCheckPending = false;

static COLORREF s_colLabel, s_colValue, s_colNetUp, s_colNetDown, s_colDivider, s_colBg;
static HICON s_logo = nullptr;
static ui::Style style;
static int Px(int value) { return style.px(value); }
// On a short work area, reduce vertical gaps before reducing type or hit targets.
static int pageHeight;
static int Y(int value) { return MulDiv(value, pageHeight, 560); }

struct Page { const wchar_t *title, *icon, *description; };
static const Page pages[] = {
    {L"Metrics", L"\xe9d5", L"Start with a preset or select readings below. ~ marks an estimate."},
    {L"Position", L"\xe7c2", L"Automatic uses one row on short taskbars when space allows."},
    {L"Text", L"\xe8d2", L"Choose a font for taskbar labels and values."},
    {L"Colors", L"\xe790", L"Choose a color scheme for the taskbar monitor."},
    {L"System", L"\xe713", L"Manage startup, updates, and how the monitor responds to clicks."},
    {L"Temperatures", L"\xe9ca", L"Check the sensors that measure CPU and GPU temperatures."},
    {L"Activity", L"\xe9d9", L"Windows alerts fire when a reading reaches its limit. Set 0 to turn one off."},
    {L"Profiles", L"\xe8fd", L"Profiles store readings, their order, row count and refresh interval."},
    {L"Dashboard", L"\xe9d2", L"Live readings for the last 60 seconds. ~ marks an estimated temperature."}
};
// Creation order also controls arrow-key navigation in the radio group.
static constexpr int sidebar[] = {DashboardPage, 0, 1, 2, 3, 4, 5, 6, 7};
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
static std::vector<std::wstring> displays;

static MonitorConfig ReadSettings(HWND hwnd);
static constexpr UINT_PTR TileTimer = 1;
static struct {
    RECT slots[Series::Count]{}; // Fixed hit targets, even while their buttons are moving.
    POINT from[Series::Count]{}, grab{};
    int dragged = -1, drop = -1;
    ULONGLONG started = 0;
    BOOL animate = FALSE;
    bool composing = false;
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
    if (!tiles.composing) return;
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
    SetWindowLongPtrW(hwnd, GWL_EXSTYLE, GetWindowLongPtrW(hwnd, GWL_EXSTYLE) & ~WS_EX_COMPOSITED);
    tiles.composing = false;
}

static void LayoutTiles(HWND hwnd) {
    StopTileMotion(hwnd);
    auto c = ReadSettings(hwnd);
    const bool enabled[] = {c.showCPU,c.showGPU,c.showCPUTemp,c.showGPUTemp,c.showNet,c.showNet,
                            c.showRAM,c.showRAM,c.showDisk,c.showDisk,c.showBattery,c.showUptime};
    static_assert(_countof(enabled) == Series::Count);
    int n = int(std::count(std::begin(enabled), std::end(enabled), true));
    RECT bounds = DraftBounds(hwnd);
    bool side = IsSideTaskbar(g_taskbarEdge);
    bool paired = !side && (c.rowMode == ROW_TWO || (c.rowMode == ROW_AUTO && PreviewRows(g_hOwnerWnd, c) == 2));
    int columns = paired ? (n + 1) / 2 : std::min(n, 6);
    int gap = Px(5), width = std::min(Px(140), int(bounds.right - bounds.left + gap) / std::max(columns, 1));
    int i = 0;
    for (auto id : order) {
        HWND tile = GetDlgItem(hwnd, IDC_TILE + id);
        RECT& slot = tiles.slots[id];
        SetRectEmpty(&slot);
        if (enabled[id]) {
            int x = paired ? i / 2 : i % columns, y = paired ? i % 2 : i / columns;
            slot = {0, 0, width - gap, Y(58)};
            OffsetRect(&slot, bounds.left + x * width, Y(296 + y * 62));
            MoveWindow(tile, slot.left, slot.top, width - gap, Y(58), FALSE);
            ++i;
        }
        ShowWindow(tile, enabled[id] ? SW_SHOWNA : SW_HIDE);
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
        // Composite the overlapping native controls only for the duration of the drag.
        SetWindowLongPtrW(hwnd, GWL_EXSTYLE, GetWindowLongPtrW(hwnd, GWL_EXSTYLE) | WS_EX_COMPOSITED);
        tiles.composing = true;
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
        else pt.y += (wp == VK_UP ? -1 : 1) * Y(62);
        SwapTiles(order, id, TileAt(pt, id));
        LayoutTiles(hwnd);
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
        LONG y = std::clamp(pt.y - tiles.grab.y, LONG(Y(296)), LONG(Y(358)));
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
struct Row {
    int page, top, label, id;
    const wchar_t *name, *icon;
    int width; // A switch uses the entire row.
    int height() const {
        if (page == 0) return 50;
        if (page == 1 || page == 3) return 46;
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
    {3, 142, 0, IDC_CHK_TRANS_BG, L"Transparent taskbar background", L"\xe81e", 0},
    {3, 192, 0, IDC_CHK_AUTOCONTRAST, L"Adjust text contrast automatically", L"\xe793", 0},
    {4, 96, IDC_LBL_RATE, IDC_EDIT_RATE, L"Refresh interval (ms)", L"\xe823", 112},
    {4, 160, IDC_LBL_SETTINGSTHEME, IDC_COMBO_SETTINGSTHEME, L"Settings theme", L"\xe706", 196},
    {4, 224, 0, IDC_CHK_AUTOSTART, L"Start with Windows", L"\xe7e8", 0},
    {4, 308, 0, IDC_CHK_CLICKTHROUGH, L"Let clicks pass through to the taskbar", L"\xe962", 0},
    {4, 372, 0, IDC_CHK_AUTOUPDATE, L"Check for updates automatically", L"\xe72c", 0},
    {5, 314, 0, IDC_CHK_HARDWARE_SENSORS, L"Use built-in hardware sensors", L"\xe9d9", 0},
    {6, 92, 1132, IDC_ALERT_CPU, L"CPU usage limit (%)", L"\xe950", 112},
    {6, 156, 1133, IDC_ALERT_GPU, L"GPU usage limit (%)", L"\xe7f4", 112},
    {6, 220, 1134, IDC_ALERT_CPU_TEMP, L"CPU temperature limit (\u00b0C)", L"\xe9ca", 112},
    {6, 284, 1135, IDC_ALERT_GPU_TEMP, L"GPU temperature limit (\u00b0C)", L"\xe9ca", 112},
    {7, 92, 1136, IDC_DISPLAY, L"Taskbar display", L"\xe7f4", 236},
    {7, 156, 1137, IDC_PROFILE, L"Profile", L"\xe8fd", 236}
};
static const wchar_t* swatches[] = {L"Labels", L"Values", L"Upload", L"Download", L"Dividers", L"Background"};
static const COLORREF* swatchColors[] = {&s_colLabel, &s_colValue, &s_colNetUp, &s_colNetDown, &s_colDivider, &s_colBg};

static bool IsNumberField(int id) {
    return id == IDC_EDIT_OFFSETX || id == IDC_EDIT_OFFSETY || id == IDC_EDIT_SPACING ||
           id == IDC_EDIT_FONTSIZE || id == IDC_EDIT_RATE || (id >= IDC_ALERT_CPU && id <= IDC_ALERT_GPU_TEMP);
}

static void DrawField(HDC dc, HWND combo) {
    RECT r;
    GetClientRect(combo, &r);
    const bool editable = GetDlgCtrlID(combo) == IDC_COMBO_FONT;
    const bool focused = GetFocus() == combo || IsChild(combo, GetFocus());
    ui::Fill(dc, r, style.card);
    bool enabled = IsWindowEnabled(combo);
    ui::Box(dc, r, Px(4), enabled ? style.control : style.card, focused ? style.accent : style.edge, focused ? Px(2) : 1);
    RECT arrow = {r.right - Px(32), 0, r.right, r.bottom};
    ui::Text(dc, arrow, style.symbols, enabled ? style.secondary : style.disabled, L"\xe70d", DT_CENTER);
    if (!editable) {
        wchar_t label[128] = {};
        GetWindowTextW(combo, label, _countof(label));
        r.left += Px(12);
        r.right -= Px(32);
        ui::Text(dc, r, style.body, enabled ? style.text : style.disabled, label);
    }
}

// Keep the native combo's list, editable text, accessibility and keyboard behavior.
static LRESULT CALLBACK ComboProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR, DWORD_PTR) {
    if (msg == WM_PAINT || msg == WM_PRINTCLIENT) {
        PAINTSTRUCT ps;
        HDC dc = msg == WM_PAINT ? BeginPaint(hwnd, &ps) : (HDC)wp;
        DrawField(dc, hwnd);
        if (msg == WM_PAINT) EndPaint(hwnd, &ps);
        return 0;
    }
    if (msg == WM_ERASEBKGND) return TRUE;
    LRESULT result = DefSubclassProc(hwnd, msg, wp, lp);
    if (msg == WM_SETFOCUS || msg == WM_KILLFOCUS || msg == WM_ENABLE || msg == CB_SETCURSEL || msg == CB_SHOWDROPDOWN ||
        msg == WM_LBUTTONUP || msg == WM_LBUTTONDOWN || msg == WM_KEYDOWN)
        InvalidateRect(hwnd, NULL, FALSE);
    return result;
}

static void CreateControls(HWND hwnd) {
    auto add = [hwnd](int id, const wchar_t* type, const wchar_t* name, DWORD flags) {
        return CreateWindowExW(0, type, name, WS_CHILD | flags, 0, 0, 0, 0, hwnd, (HMENU)(INT_PTR)id, NULL, NULL);
    };
    auto label = [&](int id, const wchar_t* name) { add(id, L"STATIC", name, SS_NOPREFIX | SS_CENTERIMAGE); };
    auto button = [&](int id, const wchar_t* name) { add(id, L"BUTTON", name, WS_TABSTOP | BS_PUSHBUTTON); };
    label(IDC_PAGE_TITLE, L"");
    label(IDC_PAGE_DESCRIPTION, L"");
    for (int i : sidebar)
        add(IDC_TAB_BTN_BASE + i, L"BUTTON", pages[i].title, BS_AUTORADIOBUTTON | (i == DashboardPage ? WS_GROUP | WS_TABSTOP : 0));
    add(IDC_BTN_ESSENTIALS, L"BUTTON", L"Essentials", WS_GROUP | WS_TABSTOP | BS_PUSHBUTTON);
    button(IDC_BTN_PERFORMANCE, L"Performance");
    button(IDC_BTN_ALL_READINGS, L"All readings");
    for (const auto& item : readings)
        add(item.id, L"BUTTON", item.name, BS_AUTOCHECKBOX | WS_TABSTOP | (item.id == IDC_CHK_NET ? WS_GROUP : 0));
    for (const auto& row : rows) {
        if (!row.label) {
            add(row.id, L"BUTTON", row.name, BS_AUTOCHECKBOX | WS_TABSTOP);
            continue;
        }
        label(row.label, row.name);
        if (IsNumberField(row.id)) {
            bool signedValue = row.id == IDC_EDIT_OFFSETX || row.id == IDC_EDIT_OFFSETY;
            add(row.id, L"EDIT", L"", WS_TABSTOP | ES_AUTOHSCROLL | (signedValue ? 0 : ES_NUMBER));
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
    label(IDC_ALERT_NOTE, L"Temperature alerts require measured readings. Enable sensors in Temperatures.");
    button(IDC_LOAD_PROFILE, L"Load profile");
    button(IDC_STORE_PROFILE, L"Store current");
    label(IDC_ORDER_LABEL, L"");
    for (int i = 0; i < Series::Count; ++i) {
        HWND tile = add(IDC_TILE + i, L"BUTTON", Series::titles[i], WS_TABSTOP | BS_PUSHBUTTON | WS_CLIPSIBLINGS);
        SetWindowSubclass(tile, TileProc, 1, 0);
    }
    button(IDC_BTN_DEFAULTS, L"Reset to defaults");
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
    return {Px(224), Y(92), client.right - Px(28), Y(480)};
}

static void LayoutSettingsControls(HWND hwnd, UINT dpi) {
    RECT client;
    GetClientRect(hwnd, &client);
    dpi = std::min({dpi, (UINT)MulDiv(client.right, 96, 760), (UINT)MulDiv(client.bottom, 96, 424)});
    style.SetDpi(hwnd, dpi, 28);
    if (s_logo) DestroyIcon(s_logo);
    s_logo = nullptr;
    LoadIconWithScaleDown(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(IDI_TASKBARMONITOR), Px(40), Px(40), &s_logo);
    pageHeight = std::min(Px(560), int(client.bottom));
    SendDlgItemMessageW(hwnd, IDC_PAGE_TITLE, WM_SETFONT, (WPARAM)style.title, FALSE);
    SendDlgItemMessageW(hwnd, IDC_LBL_PREVIEW, WM_SETFONT, (WPARAM)style.strong, FALSE);
    for (int id : {IDC_LBL_AUTOSTART_STATUS, IDC_LBL_COLOR_NOTE, IDC_LBL_SENSOR_NOTE, IDC_LBL_PREVIEW_SIZE})
        SendDlgItemMessageW(hwnd, id, WM_SETFONT, (WPARAM)style.caption, FALSE);
    const int left = Px(224), end = client.right - Px(28);
    const int right = PaneRight(end, 0), w = right - left;
    auto place = [hwnd](int id, int x, int y, int width, int height) {
        MoveWindow(GetDlgItem(hwnd, id), x, y, width, height, FALSE);
    };
    place(IDC_PAGE_TITLE, left, Y(80) - Px(60), end - left, Px(60) - Px(22));
    place(IDC_PAGE_DESCRIPTION, left, Y(80) - Px(22), end - left, Px(22));
    for (int i = 0; i < _countof(sidebar); ++i)
        place(IDC_TAB_BTN_BASE + sidebar[i], Px(12), Y(96 + i * 40), Px(188), Y(36));
    int presetStep = (w + Px(8)) / 3;
    for (int i = 0; i < 3; ++i)
        place(IDC_BTN_ESSENTIALS + i, left + i * presetStep, Y(108) - Px(16), presetStep - Px(8), Px(32));
    int step = (Y(346) - Y(132)) / 5, target = std::min(Px(36), step);
    for (int i = 0; i < _countof(readings); ++i)
        place(readings[i].id, left + Px(10) + (i / 5) * (w / 2),
              Y(132) + (step - target) / 2 + (i % 5) * step, w / 2 - Px(20), target);
    for (const auto& row : rows) {
        int center = row.center();
        int rowRight = PaneRight(end, row.page);
        if (!row.label) {
            int height = std::min(Y(48), Y(row.height()) - 2);
            place(row.id, left + Px(6), center - height / 2, rowRight - left - Px(12), height);
            continue;
        }
        int width = Px(row.width);
        if (row.id == IDC_COMBO_NETUNIT && w < Px(508)) width = Px(160);
        int x = rowRight - Px(16) - width;
        int labelX = left + Px(52);
        if (row.id == IDC_COMBO_DRIVE) {
            labelX = left + Px(16);
            x = left + Px(64);
            width = std::max(Px(110), (w - Px(508)) / 2 + width);
        }
        if (row.id == IDC_COMBO_NETUNIT) labelX = x - Px(w < Px(508) ? 100 : 110);
        place(row.label, labelX, center - Px(16), x - labelX - Px(8), Px(32));
        if (IsNumberField(row.id)) {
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
    place(IDC_LBL_COLOR_NOTE, left, Y(253) - Px(9), w, Px(18));
    int swatchHeight = std::min(Px(32), Y(40));
    for (int i = 0; i < _countof(swatches); ++i)
        place(IDC_BTN_COL_LABEL + i, left + (i % 2) * (w / 2 + Px(4)), Y(288 + i / 2 * 46) - swatchHeight / 2, w / 2 - Px(4), swatchHeight);
    const int full = end - left;
    place(IDC_ALERT_NOTE, left, Y(356), full, Px(22));
    place(IDC_LOAD_PROFILE, left, Y(242)-Px(16), full/2-Px(4), Px(32));
    place(IDC_STORE_PROFILE, left+full/2+Px(4), Y(242)-Px(16), full/2-Px(4), Px(32));
    place(IDC_ORDER_LABEL, left, Y(265), full, Y(30));
    SendDlgItemMessageW(hwnd, IDC_ORDER_LABEL, WM_SETFONT, (WPARAM)style.caption, FALSE);
    if (g_currentTab == 7) LayoutTiles(hwnd);
    SendDlgItemMessageW(hwnd, IDC_ALERT_NOTE, WM_SETFONT, (WPARAM)style.caption, FALSE);
    place(IDC_LBL_AUTOSTART_STATUS, left + Px(52), Y(279), full - Px(68), Y(22));
    place(IDC_LBL_SENSOR_NOTE, left, Y(92), full, Y(28));
    place(IDC_BTN_SENSOR_NOTICES, left, Y(148) - Px(16), full / 2 - Px(4), Px(32));
    place(IDC_BTN_SENSOR_TEST, left + full / 2 + Px(4), Y(148) - Px(16), full / 2 - Px(4), Px(32));
    place(IDC_LBL_SENSOR_STATUS, left + Px(18), Y(192), full - Px(36), Y(108));
    place(IDC_BTN_SENSOR_ELEVATE, left, Y(408) - Px(16), full / 2 - Px(4), Px(32));
    place(IDC_BTN_SENSOR_USE, left + full / 2 + Px(4), Y(408) - Px(16), full / 2 - Px(4), Px(32));
    int footer = client.bottom - Y(34) - Px(16);
    place(IDC_BTN_DEFAULTS, left, footer, Px(144), Px(32));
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

static void ShowTabControls(HWND hwnd, int page) {
    if (g_currentTab == 7) StopTileMotion(hwnd);
    g_currentTab = page;
    auto show = [hwnd](int id, bool visible) { ShowWindow(GetDlgItem(hwnd, id), visible ? SW_SHOWNA : SW_HIDE); };
    SetDlgItemTextW(hwnd, IDC_PAGE_TITLE, pages[page].title);
    SetDlgItemTextW(hwnd, IDC_PAGE_DESCRIPTION, page == 1 && IsSideTaskbar(g_taskbarEdge)
        ? L"Readings stack on side taskbars. Rows apply at the top and bottom." : pages[page].description);
    for (int id : {IDC_PAGE_TITLE, IDC_PAGE_DESCRIPTION, IDC_BTN_DEFAULTS, IDC_BTN_APPLY, IDC_BTN_CANCEL, IDC_BTN_SAVE}) show(id, true);
    for (int i = 0; i < _countof(pages); ++i) show(IDC_TAB_BTN_BASE + i, true);
    CheckRadioButton(hwnd, IDC_TAB_0, IDC_TAB_LAST, IDC_TAB_BTN_BASE + page);
    show(IDC_ALERT_NOTE, page == 6);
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
    for (int id = IDC_BTN_COL_LABEL; id <= IDC_BTN_COL_BG; ++id) show(id, page == 3);
    show(IDC_LBL_AUTOSTART_STATUS, page == 4);
    for (int id : {IDC_LBL_SENSOR_NOTE, IDC_BTN_SENSOR_NOTICES, IDC_BTN_SENSOR_TEST, IDC_LBL_SENSOR_STATUS,
                   IDC_BTN_SENSOR_ELEVATE, IDC_BTN_SENSOR_USE}) show(id, page == 5);
    if (GetFocus() && IsChild(hwnd, GetFocus()) && !IsWindowVisible(GetFocus())) SetFocus(GetDlgItem(hwnd, IDC_TAB_BTN_BASE + page));
    RedrawWindow(hwnd, NULL, NULL, RDW_INVALIDATE | RDW_ALLCHILDREN);
}

static void UpdateMetricControls(HWND hwnd) {
    EnableWindow(GetDlgItem(hwnd, IDC_COMBO_DRIVE), IsDlgButtonChecked(hwnd, IDC_CHK_DISK));
    EnableWindow(GetDlgItem(hwnd, IDC_COMBO_NETUNIT), IsDlgButtonChecked(hwnd, IDC_CHK_NET));
}

static MonitorConfig ReadSettings(HWND hwnd) {
    MonitorConfig config = g_config;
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
    config.order = order;
    config.profiles = profiles;
    int display = selected(IDC_DISPLAY);
    if (display >= 0 && display < (int)displays.size()) wcscpy_s(config.display, displays[display].c_str());
    for (int i = 0; i < 4; ++i) config.alerts[i] = std::clamp(number(IDC_ALERT_CPU + i), 0, i < 2 ? 100 : 150);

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

static void DrawPreview(HWND hwnd, HDC dc, int left, int right, int end) {
    const bool side = IsSideTaskbar(g_taskbarEdge);
    RECT bounds = side ? RECT{right + Px(12), Y(92), end + Px(12), Y(480)}
                       : RECT{left, Y(430), right, Y(480)};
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
    return {right - Px(row.width + 16), y, right - Px(16), y + Px(32)};
}

static void DrawPage(HWND hwnd, HDC dc) {
    RECT client;
    GetClientRect(hwnd, &client);
    const int left = Px(224), end = client.right - Px(28), right = PaneRight(end, g_currentTab);
    // A taskbar layout change can invalidate the whole window between samples.
    // Leave the previous chart visible until the new frame is ready.
    if (g_currentTab == DashboardPage) {
        RECT r = DashboardBounds(hwnd);
        int saved = SaveDC(dc);
        if (saved) ExcludeClipRect(dc, r.left, r.top, r.right, r.bottom);
        ui::Fill(dc, client, style.window);
        if (saved) RestoreDC(dc, saved);
    } else ui::Fill(dc, client, style.window);
    HICON icon = s_logo ? s_logo : (HICON)GetClassLongPtrW(hwnd, GCLP_HICON);
    DrawIconEx(dc, Px(20), Px(26), icon, Px(40), Px(40), 0, NULL, DI_NORMAL);
    ui::Text(dc, {Px(72), Px(24), Px(208), Px(46)}, style.strong, style.text, L"TaskbarMonitor");
    ui::Text(dc, {Px(72), Px(46), Px(208), Px(66)}, style.caption, style.secondary, L"Settings");
    auto card = [&](int top, int bottom) {
        ui::Box(dc, {left, Y(top), right, Y(bottom)}, Px(5), style.card, style.highContrast ? style.edge : style.window);
    };
    if (g_currentTab == 0) card(132, 346);
    if (g_currentTab == 5) card(180, 310);
    for (const auto& row : rows) {
        if (row.page != g_currentTab) continue;
        if (row.id != IDC_COMBO_NETUNIT) card(row.top, row.top + (row.id == IDC_CHK_AUTOSTART ? 80 : row.height()));
        if (!row.label || !row.icon) continue;
        const wchar_t* glyph = row.icon;
        if (IsSideTaskbar(g_taskbarEdge) && row.id == IDC_EDIT_OFFSETX) glyph = L"\xe745";
        if (IsSideTaskbar(g_taskbarEdge) && row.id == IDC_EDIT_OFFSETY) glyph = L"\xe746";
        ui::Text(dc, {left + Px(16), Y(row.top), left + Px(36), Y(row.top + row.height())}, style.icons, style.text, glyph, DT_CENTER);
        if (IsNumberField(row.id)) {
            bool focused = GetFocus() == GetDlgItem(hwnd, row.id);
            RECT box = NumberBox(right, row);
            ui::Box(dc, box, Px(4), style.control, style.edge);
            RECT line = {box.left + Px(2), box.bottom - (focused ? Px(2) : 1), box.right - Px(2), box.bottom};
            ui::Fill(dc, line, focused ? style.accent : style.stroke);
        }
    }
    if (g_currentTab <= 3) DrawPreview(hwnd, dc, left, right, end);
    RECT preview = DraftBounds(hwnd);
    if (g_currentTab == 7 && RectVisible(dc, &preview)) {
        auto draft = ReadSettings(hwnd);
        SwapTiles(draft.order, tiles.dragged, tiles.drop);
        RenderPreview(g_hOwnerWnd, dc, preview, draft);
    }
    if (g_currentTab == DashboardPage) DrawDashboard(dc, DashboardBounds(hwnd), style);
    ui::Fill(dc, {left, client.bottom - Y(68), end, client.bottom - Y(68) + 1}, style.edge);
}

static void DrawButton(const NMCUSTOMDRAW& draw) {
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
        const wchar_t* value = values[i];
        if (SendDlgItemMessageW(GetParent(button), IDC_COMBO_NETUNIT, CB_GETCURSEL, 0, 0) == NET_UNIT_BYTES) {
            if (i == Series::Upload) value = L"317 KB/s";
            if (i == Series::Download) value = L"5.6 MB/s";
        }
        bool active = i == tiles.dragged || i == tiles.drop;
        ui::Fill(dc, r, style.window);
        ui::Box(dc, r, Px(5), active ? style.selected : hot ? style.hover : style.card,
                active ? style.accent : style.edge, active ? Px(2) : 1);
        if (active && style.highContrast) ink = style.onAccent;
        int mid = r.bottom / 2;
        ui::Text(dc, {0,mid-Px(18),r.right,mid}, style.caption, active || style.highContrast ? ink : style.secondary, names[i], DT_CENTER);
        ui::Text(dc, {0,mid,r.right,mid+Px(20)}, style.strong, ink, value, DT_CENTER);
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
        wchar_t name[100];
        GetWindowTextW(button, name, _countof(name));
        ui::Fill(dc, r, style.card);
        if (enabled && (hot || down)) ui::Box(dc, r, Px(4), style.hover);
        const int y = (r.bottom - Px(20)) / 2;
        COLORREF track = !enabled ? style.disabled : checked ? style.accent : style.stroke;
        COLORREF tick = enabled ? style.onAccent : style.card;
        auto row = std::find_if(std::begin(rows), std::end(rows), [id](const Row& row) { return row.id == id; });
        if (row == std::end(rows)) {
            RECT box = {Px(8), y, Px(28), y + Px(20)};
            ui::Box(dc, box, Px(4), checked ? track : CLR_INVALID, checked ? CLR_INVALID : track);
            if (checked) ui::Text(dc, box, style.symbols, tick, L"\xe73e", DT_CENTER);
            ui::Text(dc, {Px(38), 0, r.right, r.bottom}, style.body, ink, name);
        } else {
            ui::Text(dc, {Px(10), 0, Px(30), r.bottom}, style.icons, ink, row->icon, DT_CENTER);
            ui::Text(dc, {Px(46), 0, r.right - Px(104), r.bottom}, style.body, ink, name);
            ui::Text(dc, {r.right - Px(100), 0, r.right - Px(68), r.bottom}, style.body, ink, checked ? L"On" : L"Off", DT_RIGHT);
            RECT rail = {r.right - Px(54), y, r.right - Px(14), y + Px(20)};
            ui::Box(dc, rail, Px(10), checked ? track : CLR_INVALID, checked ? CLR_INVALID : track);
            int size = Px(hot && enabled ? 14 : 12);
            int center = checked ? rail.right - Px(10) : rail.left + Px(10);
            int x = center - size / 2, top = (r.bottom - size) / 2;
            ui::Box(dc, {x, top, x + size, top + size}, size, checked ? tick : ink);
        }
    } else {
        COLORREF swatch = id >= IDC_BTN_COL_LABEL && id <= IDC_BTN_COL_BG ? *swatchColors[id - IDC_BTN_COL_LABEL] : CLR_INVALID;
        style.Button(draw, style.window, id == IDC_BTN_SAVE, swatch, id == IDC_BTN_SENSOR_ELEVATE && !IsProcessElevated());
        return;
    }
    style.Focus(dc, r, button, ink);
}

static void DrawOption(const DRAWITEMSTRUCT& draw) {
    if (draw.itemID == (UINT)-1 || (draw.itemState & ODS_COMBOBOXEDIT)) return;
    wchar_t label[128] = {};
    SendMessageW(draw.hwndItem, CB_GETLBTEXT, draw.itemID, (LPARAM)label);
    RECT r = draw.rcItem;
    bool selected = draw.itemState & ODS_SELECTED;
    ui::Fill(draw.hDC, r, style.control);
    if (selected) {
        InflateRect(&r, -Px(3), -1);
        ui::Box(draw.hDC, r, Px(4), style.selected);
        ui::Box(draw.hDC, {r.left, r.top + Px(7), r.left + Px(3), r.bottom - Px(7)}, Px(2), style.accent);
        InflateRect(&r, Px(3), 1);
    }
    r.left += Px(12);
    ui::Text(draw.hDC, r, style.body, selected && style.highContrast ? style.onAccent : style.text, label);
}

static void PickColor(HWND hWnd, COLORREF& targetColor, int btnId) {
    static COLORREF customColors[16] = {0};
    CHOOSECOLORW cc = { sizeof(CHOOSECOLORW) };
    cc.hwndOwner = hWnd;
    cc.lpCustColors = customColors;
    cc.rgbResult = targetColor;
    cc.Flags = CC_FULLOPEN | CC_RGBINIT;

    if (ChooseColorW(&cc)) {
        targetColor = cc.rgbResult;
        InvalidateRect(GetDlgItem(hWnd, btnId), NULL, TRUE);
        InvalidateRect(hWnd, NULL, FALSE);
    }
}

static void UpdateColorPickerAvailability(HWND hWnd) {
    int selected = (int)SendMessageW(GetDlgItem(hWnd, IDC_COMBO_THEME), CB_GETCURSEL, 0, 0);
    bool custom = selected == THEME_CUSTOM;
    for (int id = IDC_BTN_COL_LABEL; id <= IDC_BTN_COL_BG; ++id) {
        EnableWindow(GetDlgItem(hWnd, id), custom);
    }
    SetWindowTextW(GetDlgItem(hWnd, IDC_LBL_COLOR_NOTE),
                   custom ? L"Choose a swatch to set its color."
                          : L"Select Custom to edit individual colors.");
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
        InvalidateRect(g_hSettingsWnd, NULL, TRUE);
    }
}

static bool ApplyCurrentSettings(HWND hWnd) {
    MonitorConfig previous = g_config;
    bool requestedAutostart = (IsDlgButtonChecked(hWnd, IDC_CHK_AUTOSTART) == BST_CHECKED);
    bool initialAutostartEnabled = s_autostartStatusAtOpen == AUTOSTART_ENABLED;

    g_config = ReadSettings(hWnd);
    SetDlgItemInt(hWnd, IDC_EDIT_SPACING, (UINT)g_config.itemSpacing, FALSE);
    SetDlgItemInt(hWnd, IDC_EDIT_FONTSIZE, (UINT)g_config.fontSize, FALSE);
    SetDlgItemInt(hWnd, IDC_EDIT_RATE, (UINT)g_config.refreshRateMs, FALSE);
    for (int i = 0; i < 4; ++i) SetDlgItemInt(hWnd, IDC_ALERT_CPU + i, g_config.alerts[i], FALSE);

    if (!SaveConfig(hWnd)) {
        g_config = previous;
        return false;
    }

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

        SetTimer(g_hOwnerWnd, TIMER_METRICS, g_config.refreshRateMs, NULL);
        UpdateThemeColors();
        UpdateAllMetrics();
        SyncWithTaskbar(g_hOwnerWnd);
        InvalidateRect(g_hOwnerWnd, NULL, TRUE);
    }
    return startupSaved;
}

static LRESULT CALLBACK SettingsWndProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
    case WM_CREATE: {
        order = g_config.order;
        profiles = g_config.profiles;
        s_colLabel   = g_config.colLabel;
        s_colValue   = g_config.colValue;
        s_colNetUp   = g_config.colNetUp;
        s_colNetDown = g_config.colNetDown;
        s_colDivider = g_config.colDivider;
        s_colBg      = g_config.colBackground;

        ui::FitWindow(hWnd, 824, 560);
        style.SetTheme(hWnd, g_settingsThemeMode);
        CreateControls(hWnd);
        LayoutSettingsControls(hWnd, ui::WindowDpi(hWnd));
        PopulateDisplays(GetDlgItem(hWnd, IDC_DISPLAY), g_config.display);
        for (auto name : {L"Gaming", L"Work", L"Battery saver"})
            SendDlgItemMessageW(hWnd, IDC_PROFILE, CB_ADDSTRING, 0, (LPARAM)name);
        SendDlgItemMessageW(hWnd, IDC_PROFILE, CB_SETCURSEL, 0, 0);
        for (int i = 0; i < 4; ++i) {
            SetDlgItemInt(hWnd, IDC_ALERT_CPU + i, g_config.alerts[i], FALSE);
            SendDlgItemMessageW(hWnd, IDC_ALERT_CPU + i, EM_LIMITTEXT, 3, 0);
        }
        HWND hComboDrive = GetDlgItem(hWnd, IDC_COMBO_DRIVE);
        HWND hComboNetU = GetDlgItem(hWnd, IDC_COMBO_NETUNIT);
        HWND hComboRows = GetDlgItem(hWnd, IDC_COMBO_ROWS);
        HWND hComboFont = GetDlgItem(hWnd, IDC_COMBO_FONT);
        HWND hComboWeight = GetDlgItem(hWnd, IDC_COMBO_FONTWEIGHT);
        HWND hComboTheme = GetDlgItem(hWnd, IDC_COMBO_THEME);
        HWND hComboSettingsTheme = GetDlgItem(hWnd, IDC_COMBO_SETTINGSTHEME);

        // Load values into controls
        for (const auto& item : readings)
            CheckDlgButton(hWnd, item.id, g_config.*item.visible ? BST_CHECKED : BST_UNCHECKED);
        CheckDlgButton(hWnd, IDC_CHK_DIVIDERS, g_config.showDividers ? BST_CHECKED : BST_UNCHECKED);
        CheckDlgButton(hWnd, IDC_CHK_TRANS_BG, g_config.transparentBg ? BST_CHECKED : BST_UNCHECKED);
        CheckDlgButton(hWnd, IDC_CHK_AUTOCONTRAST, g_config.autoContrast ? BST_CHECKED : BST_UNCHECKED);
        CheckDlgButton(hWnd, IDC_CHK_AUTOSTART, g_config.runAtStartup ? BST_CHECKED : BST_UNCHECKED);
        CheckDlgButton(hWnd, IDC_CHK_CLICKTHROUGH, g_config.clickThrough ? BST_CHECKED : BST_UNCHECKED);
        CheckDlgButton(hWnd, IDC_CHK_HARDWARE_SENSORS, g_config.useLibreHardware ? BST_CHECKED : BST_UNCHECKED);
        CheckDlgButton(hWnd, IDC_CHK_AUTOUPDATE, g_config.autoUpdate ? BST_CHECKED : BST_UNCHECKED);
        s_sensorCheckPending = false;
        s_autostartCheckboxDirty = false;

        DWORD drives = GetLogicalDrives();
        for (int i = 0; i < 26; ++i) {
            bool online = (drives & (1u << i)) != 0;
            bool selected = g_config.targetDrive[0] == L'A' + i;
            if (!online && !selected) continue;
            wchar_t drive[24];
            swprintf_s(drive, L"%lc:\\%ls", L'A' + i, online ? L"" : L" offline");
            LRESULT index = SendMessageW(hComboDrive, CB_ADDSTRING, 0, (LPARAM)drive);
            if (selected) SendMessageW(hComboDrive, CB_SETCURSEL, index, 0);
        }

        SendMessageW(hComboNetU, CB_ADDSTRING, 0, (LPARAM)L"Bytes per second");
        SendMessageW(hComboNetU, CB_ADDSTRING, 0, (LPARAM)L"Bits per second");
        SendMessageW(hComboNetU, CB_SETCURSEL, g_config.netUnit, 0);
        UpdateMetricControls(hWnd);

        UpdatePositionControls(hWnd, g_config.alignment);

        SendMessageW(hComboRows, CB_ADDSTRING, 0, (LPARAM)L"Automatic");
        SendMessageW(hComboRows, CB_ADDSTRING, 0, (LPARAM)L"One row");
        SendMessageW(hComboRows, CB_ADDSTRING, 0, (LPARAM)L"Two rows");
        SendMessageW(hComboRows, CB_SETCURSEL, g_config.rowMode, 0);

        wchar_t numBuf[32];
        swprintf(numBuf, 32, L"%d", g_config.offsetX);       SetDlgItemTextW(hWnd, IDC_EDIT_OFFSETX, numBuf);
        swprintf(numBuf, 32, L"%d", g_config.offsetY);       SetDlgItemTextW(hWnd, IDC_EDIT_OFFSETY, numBuf);
        swprintf(numBuf, 32, L"%d", g_config.itemSpacing);   SetDlgItemTextW(hWnd, IDC_EDIT_SPACING, numBuf);
        swprintf(numBuf, 32, L"%d", g_config.fontSize);      SetDlgItemTextW(hWnd, IDC_EDIT_FONTSIZE, numBuf);
        swprintf(numBuf, 32, L"%d", g_config.refreshRateMs); SetDlgItemTextW(hWnd, IDC_EDIT_RATE, numBuf);

        const wchar_t* popularFonts[] = {
            L"Segoe UI Variable Display", L"Segoe UI Variable Text", L"Segoe UI", 
            L"Cascadia Code", L"Consolas", L"Bahnschrift", L"Calibri", 
            L"Arial", L"Tahoma", L"Lucida Console"
        };
        for (const auto* font : popularFonts) {
            SendMessageW(hComboFont, CB_ADDSTRING, 0, (LPARAM)font);
        }
        int curFontIdx = (int)SendMessageW(hComboFont, CB_FINDSTRINGEXACT, -1, (LPARAM)g_config.fontFamily);
        if (curFontIdx != CB_ERR) {
            SendMessageW(hComboFont, CB_SETCURSEL, curFontIdx, 0);
        } else {
            SetDlgItemTextW(hWnd, IDC_COMBO_FONT, g_config.fontFamily);
        }

        SendMessageW(hComboWeight, CB_ADDSTRING, 0, (LPARAM)L"Normal");
        SendMessageW(hComboWeight, CB_ADDSTRING, 0, (LPARAM)L"Medium");
        SendMessageW(hComboWeight, CB_ADDSTRING, 0, (LPARAM)L"Semi-bold");
        SendMessageW(hComboWeight, CB_ADDSTRING, 0, (LPARAM)L"Bold");
        int wSel = (g_config.fontWeight == FW_BOLD) ? 3 : (g_config.fontWeight == FW_SEMIBOLD ? 2 : (g_config.fontWeight == FW_MEDIUM ? 1 : 0));
        SendMessageW(hComboWeight, CB_SETCURSEL, wSel, 0);

        SendMessageW(hComboTheme, CB_ADDSTRING, 0, (LPARAM)L"Follow Windows");
        SendMessageW(hComboTheme, CB_ADDSTRING, 0, (LPARAM)L"Dark");
        SendMessageW(hComboTheme, CB_ADDSTRING, 0, (LPARAM)L"Light");
        SendMessageW(hComboTheme, CB_ADDSTRING, 0, (LPARAM)L"Custom");
        SendMessageW(hComboTheme, CB_SETCURSEL, g_config.themeMode, 0);

        SendMessageW(hComboSettingsTheme, CB_ADDSTRING, 0, (LPARAM)L"Follow Windows");
        SendMessageW(hComboSettingsTheme, CB_ADDSTRING, 0, (LPARAM)L"Dark");
        SendMessageW(hComboSettingsTheme, CB_ADDSTRING, 0, (LPARAM)L"Light");
        SendMessageW(hComboSettingsTheme, CB_SETCURSEL, g_settingsThemeMode, 0);

        RefreshAutostartControls(hWnd, true);
        UpdateColorPickerAvailability(hWnd);
        ShowTabControls(hWnd, DashboardPage);
        break;
    }

    case WM_ACTIVATE:
        if (LOWORD(wParam) != WA_INACTIVE) {
            RefreshAutostartControls(hWnd, !s_autostartCheckboxDirty);
        }
        return DefWindowProcW(hWnd, msg, wParam, lParam);

    case WM_TIMER:
        if (wParam == TileTimer) AdvanceTiles(hWnd);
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
        SetWindowPos(hWnd, NULL, rect.left, rect.top, rect.right - rect.left, rect.bottom - rect.top,
                     SWP_NOZORDER | SWP_NOACTIVATE);
        LayoutSettingsControls(hWnd, HIWORD(wParam));
        if (g_currentTab == DashboardPage) SetDashboardPage(hWnd, DashboardBounds(hWnd));
        return 0;
    }
    case WM_THEMECHANGED:
    case WM_SETTINGCHANGE:
    case WM_SYSCOLORCHANGE:
    case WM_DWMCOLORIZATIONCOLORCHANGED:
        style.SetTheme(hWnd, g_settingsThemeMode);
        return DefWindowProcW(hWnd, msg, wParam, lParam);
    case WM_ERASEBKGND:
        return TRUE;
    case WM_LBUTTONDOWN: {
        RECT client;
        GetClientRect(hWnd, &client);
        for (const auto& row : rows) {
            if (row.page != g_currentTab || !IsNumberField(row.id)) continue;
            RECT box = NumberBox(PaneRight(client.right - Px(28), g_currentTab), row);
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
        if (g_currentTab == DashboardPage && EqualRect(&ps.rcPaint, &bounds))
            DrawDashboard(dc, bounds, style);
        else DrawPage(hWnd, dc);
        EndPaint(hWnd, &ps);
        return 0;
    }
    case WM_PRINTCLIENT:
        DrawPage(hWnd, (HDC)wParam);
        return 0;
    case WM_CTLCOLORSTATIC: {
        int id = GetDlgCtrlID((HWND)lParam);
        bool note = id == IDC_PAGE_DESCRIPTION || id == IDC_LBL_PREVIEW_SIZE || id == IDC_LBL_AUTOSTART_STATUS ||
                    id == IDC_LBL_COLOR_NOTE || id == IDC_LBL_SENSOR_NOTE || id == IDC_ALERT_NOTE;
        bool card = id == IDC_LBL_SENSOR_STATUS || id == IDC_LBL_AUTOSTART_STATUS || id == IDC_LBL_ROWS ||
                    (id >= IDC_LBL_DRIVE && id <= IDC_LBL_SETTINGSTHEME) || (id >= 1132 && id <= 1137);
        return ui::Background((HDC)wParam, card ? style.card : style.window, note ? style.secondary : style.text);
    }
    case WM_CTLCOLOREDIT:
    case WM_CTLCOLORLISTBOX:
        return ui::Background((HDC)wParam, style.control, style.text);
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
    case WM_DRAWITEM:
        DrawOption(*(DRAWITEMSTRUCT*)lParam);
        return TRUE;

    case WM_COMMAND: {
        int id = LOWORD(wParam);
        if (id == IDC_LOAD_PROFILE || id == IDC_STORE_PROFILE) {
            int index = int(SendDlgItemMessageW(hWnd, IDC_PROFILE, CB_GETCURSEL, 0, 0));
            if (index < 0 || index >= (int)profiles.size()) return 0;
            auto& p = profiles[index];
            if (id == IDC_STORE_PROFILE) {
                auto config = ReadSettings(hWnd);
                p = {0, DWORD(config.rowMode), DWORD(config.refreshRateMs), order};
                for (int i = 0; i < _countof(readings); ++i) if (config.*readings[i].visible) p.visible |= 1u << i;
                SetDlgItemTextW(hWnd, IDC_PAGE_DESCRIPTION, L"Current settings copied to this profile. Click Apply to save.");
            } else {
                for (int i = 0; i < _countof(readings); ++i)
                    CheckDlgButton(hWnd, readings[i].id, p.visible & (1u << i) ? BST_CHECKED : BST_UNCHECKED);
                SetDlgItemInt(hWnd, IDC_EDIT_RATE, p.interval, FALSE);
                SendDlgItemMessageW(hWnd, IDC_COMBO_ROWS, CB_SETCURSEL, p.rows, 0);
                order = p.order;
                LayoutTiles(hWnd);
                UpdateMetricControls(hWnd);
                SetDlgItemTextW(hWnd, IDC_PAGE_DESCRIPTION, L"Profile loaded. Click Apply to use this layout.");
            }
            return 0;
        }
        if (IsNumberField(id) && (HIWORD(wParam) == EN_SETFOCUS || HIWORD(wParam) == EN_KILLFOCUS)) {
            InvalidateRect(hWnd, NULL, FALSE);
            return 0;
        }
        if (HIWORD(wParam) == CBN_SELCHANGE || HIWORD(wParam) == CBN_CLOSEUP ||
            HIWORD(wParam) == CBN_SETFOCUS || HIWORD(wParam) == CBN_KILLFOCUS)
            InvalidateRect((HWND)lParam, NULL, FALSE);

        if (id == IDC_CHK_AUTOSTART && HIWORD(wParam) == BN_CLICKED) {
            s_autostartCheckboxDirty = true;
            RefreshAutostartControls(hWnd, false);
            return 0;
        }

        if (id >= IDC_TAB_0 && id <= IDC_TAB_LAST && HIWORD(wParam) == BN_CLICKED) {
            ShowTabControls(hWnd, id - IDC_TAB_BTN_BASE);
            return 0;
        }

        if (g_currentTab <= 3 && (HIWORD(wParam) == BN_CLICKED || HIWORD(wParam) == CBN_SELCHANGE ||
                                  HIWORD(wParam) == CBN_EDITCHANGE || HIWORD(wParam) == EN_CHANGE)) {
            if (id >= IDC_BTN_ESSENTIALS && id <= IDC_BTN_ALL_READINGS) {
                for (const auto& item : readings) {
                    bool on = id == IDC_BTN_ESSENTIALS ? item.essentials : id == IDC_BTN_PERFORMANCE ? item.performance : true;
                    CheckDlgButton(hWnd, item.id, on ? BST_CHECKED : BST_UNCHECKED);
                }
            }
            if (g_currentTab == 0 && HIWORD(wParam) == BN_CLICKED) UpdateMetricControls(hWnd);
            InvalidateRect(hWnd, NULL, FALSE);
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
            style.SetTheme(hWnd, g_settingsThemeMode);
            return 0;
        }

        if (id == IDC_COMBO_THEME && HIWORD(wParam) == CBN_SELCHANGE) {
            UpdateColorPickerAvailability(hWnd);
            return 0;
        }

        if (id == IDC_BTN_COL_LABEL) PickColor(hWnd, s_colLabel, IDC_BTN_COL_LABEL);
        else if (id == IDC_BTN_COL_VALUE) PickColor(hWnd, s_colValue, IDC_BTN_COL_VALUE);
        else if (id == IDC_BTN_COL_UP) PickColor(hWnd, s_colNetUp, IDC_BTN_COL_UP);
        else if (id == IDC_BTN_COL_DOWN) PickColor(hWnd, s_colNetDown, IDC_BTN_COL_DOWN);
        else if (id == IDC_BTN_COL_DIV) PickColor(hWnd, s_colDivider, IDC_BTN_COL_DIV);
        else if (id == IDC_BTN_COL_BG) PickColor(hWnd, s_colBg, IDC_BTN_COL_BG);
        else if (id == IDC_BTN_DEFAULTS) {
            MonitorConfig saved = g_config;
            SetDefaults();
            g_config.useLibreHardware = saved.useLibreHardware;
            g_config.temperatureChoiceMade = saved.temperatureChoiceMade;
            DestroyWindow(hWnd);
            OpenSettingsWindow((HINSTANCE)GetWindowLongPtr(g_hOwnerWnd, GWLP_HINSTANCE), g_hOwnerWnd);
            g_config = saved;
            if (g_hSettingsWnd) {
                g_settingsThemeMode = 0;
                SendMessageW(GetDlgItem(g_hSettingsWnd, IDC_COMBO_SETTINGSTHEME), CB_SETCURSEL, 0, 0);
                style.SetTheme(g_hSettingsWnd, g_settingsThemeMode);
            }
        } else if (id == IDC_BTN_APPLY) {
            ApplyCurrentSettings(hWnd);
        } else if (id == IDC_BTN_SAVE) {
            if (ApplyCurrentSettings(hWnd)) DestroyWindow(hWnd);
        } else if (id == IDC_BTN_CANCEL || id == IDCANCEL) {
            DestroyWindow(hWnd);
        }
        break;
    }

    case WM_CLOSE:
        DestroyWindow(hWnd);
        break;

    case WM_DESTROY:
        StopTileMotion(hWnd);
        SetDashboardPage(nullptr);
        g_currentTab = DashboardPage;
        if (s_logo) DestroyIcon(s_logo);
        s_logo = nullptr;
        style.ClearFonts();
        s_autostartCheckboxDirty = false;
        s_autostartStatusAtOpen = AUTOSTART_UNAVAILABLE;
        g_hSettingsWnd = NULL;
        break;

    default:
        return DefWindowProcW(hWnd, msg, wParam, lParam);
    }
    return 0;
}

void SetSettingsOwner(HWND owner) { g_hOwnerWnd = owner; }

void OpenSettingsWindow(HINSTANCE hInstance, HWND hParentWnd) {
    g_hOwnerWnd = hParentWnd;

    if (g_hSettingsWnd && IsWindow(g_hSettingsWnd)) {
        RefreshAutostartControls(g_hSettingsWnd, !s_autostartCheckboxDirty);
        if (IsIconic(g_hSettingsWnd)) ShowWindow(g_hSettingsWnd, SW_RESTORE);
        SetForegroundWindow(g_hSettingsWnd);
        return;
    }

    g_settingsThemeMode = g_config.settingsTheme;
    s_sensorCheckPending = false;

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

    g_hSettingsWnd = CreateWindowExW(0, swc.lpszClassName, L"TaskbarMonitor Settings",
        WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX | WS_CLIPCHILDREN,
        0, 0, 824, 560, NULL, NULL, hInstance, NULL);
    if (!g_hSettingsWnd) return;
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
