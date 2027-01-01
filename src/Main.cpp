#include "Common.h"
#include "Config.h"
#include <wchar.h>
#include "Theme.h"
#include "Metrics.h"
#include "Activity.h"
#include "Renderer.h"
#include "TaskbarSync.h"
#include "SettingsWindow.h"
#include "StartupDialog.h"
#include "License.h"
#include "Resource.h"
#include "Updater.h"
#include "Elevation.h"
#include "WindowsUI.h"

#include <vector>
#include <cstring>

HWND g_hWnd = NULL;
static HWND g_hHostWnd = NULL;
static bool g_initialized = false;
static bool g_deferredTemperatureChoice = false;
static SensorAccessRequest g_sensorAccessRequest = SensorAccessRequest::None;
static WheelDeltaAccumulator g_wheelDelta;
static HDC g_paintDc = NULL;
static HBITMAP g_paintBitmap = NULL;
static HGDIOBJ g_paintOldBitmap = NULL;
static void* g_paintPixels = NULL;
static SIZE g_paintSize = {};
static std::vector<DWORD> g_lastPixels;
static bool g_forcePresent = true;
static HWND readingTip = nullptr;
static int hovered = -1;
static std::wstring tipText;

static void UpdateReadingTip(HWND band, int id) {
    TOOLINFOW tool{sizeof(tool)};
    tool.hwnd = band;
    tool.uId = 1;
    tool.uFlags = TTF_TRACK | TTF_TRANSPARENT;
    if (id < 0 || g_config.clickThrough || !g_config.appearance.tooltips || !IsWindowVisible(band)) {
        if (readingTip) SendMessageW(readingTip,TTM_TRACKACTIVATE,FALSE,(LPARAM)&tool);
        hovered = -1;
        return;
    }
    auto text = ReadingDetails(id);
    if (id == hovered && text == tipText) return;
    tipText = text;
    tool.lpszText = tipText.data();
    if (!readingTip) {
        readingTip = CreateWindowExW(WS_EX_TOPMOST | WS_EX_NOACTIVATE,TOOLTIPS_CLASSW,nullptr,
            WS_POPUP | TTS_ALWAYSTIP | TTS_NOPREFIX,0,0,0,0,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
        if (!readingTip) return;
        SendMessageW(readingTip,TTM_SETMAXTIPWIDTH,0,MulDiv(520,ui::WindowDpi(band),96));
        SendMessageW(readingTip,TTM_ADDTOOLW,0,(LPARAM)&tool);
    } else SendMessageW(readingTip,TTM_UPDATETIPTEXTW,0,(LPARAM)&tool);
    if (hovered != id) {
        POINT pt;
        GetCursorPos(&pt);
        SendMessageW(readingTip,TTM_TRACKPOSITION,0,MAKELPARAM(pt.x,pt.y+18));
        SendMessageW(readingTip,TTM_TRACKACTIVATE,TRUE,(LPARAM)&tool);
    }
    hovered = id;
}
UINT g_uTaskbarCreatedMsg = 0;
NOTIFYICONDATAW g_nid = { sizeof(NOTIFYICONDATAW) };

static void ReleasePaintSurface() {
    if (g_paintDc && g_paintOldBitmap) SelectObject(g_paintDc, g_paintOldBitmap);
    if (g_paintBitmap) DeleteObject(g_paintBitmap);
    if (g_paintDc) DeleteDC(g_paintDc);
    g_paintDc = NULL;
    g_paintBitmap = NULL;
    g_paintOldBitmap = NULL;
    g_paintPixels = NULL;
    g_paintSize = {};
    g_lastPixels.clear();
    g_forcePresent = true;
}

static void AddTrayIcon() {
    if (Shell_NotifyIconW(NIM_ADD, &g_nid)) {
        g_nid.uVersion = NOTIFYICON_VERSION_4;
        if (!Shell_NotifyIconW(NIM_SETVERSION, &g_nid)) g_nid.uVersion = 0;
    }
}

static void CreateMonitorWindow(HINSTANCE hInstance);
static void RefreshTrayTooltip();
static int manualOverride = -1;

static void RefreshMonitoring(HWND monitor,bool force = false) {
    if (!monitor) return;
    const auto& a = g_config.automation;
    bool apps = *a.appNames[0] || *a.appNames[1] || *a.appNames[2];
    bool enabled = apps || a.adaptive || a.hideFullscreen || std::any_of(a.profiles.begin(),a.profiles.end(),[](int p){return p>=0;});
    if (force) {
        if (enabled) SetTimer(g_hHostWnd,8,1000,nullptr);
        else KillTimer(g_hHostWnd,8);
    }
    SYSTEM_POWER_STATUS power{};
    int ac = enabled && GetSystemPowerStatus(&power) ? power.ACLineStatus : -1;
    bool battery = ac == 0 && power.BatteryFlag != 128;
    LASTINPUTINFO last{sizeof(last)};
    bool idle = a.adaptive && GetLastInputInfo(&last) && GetTickCount()-last.dwTime >= DWORD(a.idleSeconds*1000);
    QUERY_USER_NOTIFICATION_STATE state{};
    bool gaming = enabled && SUCCEEDED(SHQueryUserNotificationState(&state)) && state==QUNS_RUNNING_D3D_FULL_SCREEN;
    HWND foreground = enabled ? GetForegroundWindow() : nullptr;
    bool full = false;
    wchar_t path[1024]{};
    if (foreground && foreground != GetDesktopWindow() && foreground != GetShellWindow() && foreground != g_hTaskbar && !IsIconic(foreground)) {
        DWORD pid=0;
        GetWindowThreadProcessId(foreground,&pid);
        if (pid != GetCurrentProcessId()) {
            MONITORINFO info{sizeof(info)};
            RECT r;
            if (GetWindowRect(foreground,&r) && GetMonitorInfoW(MonitorFromWindow(foreground,MONITOR_DEFAULTTONEAREST),&info)) {
                auto& screen = info.rcMonitor;
                full = r.left<=screen.left && r.top<=screen.top && r.right>=screen.right && r.bottom>=screen.bottom &&
                       !(GetWindowLongPtrW(foreground,GWL_STYLE) & WS_CAPTION);
            }
            if (apps) {
                HANDLE process=OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION,FALSE,pid);
                if (process) {
                    DWORD count=_countof(path);
                    if (!QueryFullProcessImageNameW(process,0,path,&count)) path[0]=0;
                    CloseHandle(process);
                }
            }
        }
    }
    const auto* slash = wcsrchr(path,L'\\');
    int profile = a.Profile(slash ? slash+1 : path,gaming,full,ac);
    if (profile != manualOverride) manualOverride = -1;
    if (profile == manualOverride) profile = -1;
    int normal = profile >= 0 ? int(g_config.profiles[profile].interval) : g_config.refreshRateMs;
    int rate = a.Rate(normal,gaming,idle,battery);
    bool hide = a.hideFullscreen && (gaming || full);
    if (!force && profile == g_autoProfile && rate == g_effectiveRate && hide == g_fullscreenHidden) return;
    bool refresh = force || profile != g_autoProfile;
    g_autoProfile = profile;
    g_effectiveRate = rate;
    g_fullscreenHidden = hide;
    SetTimer(monitor,TIMER_METRICS,rate,nullptr);
    if (refresh) UpdateAllMetrics();
    SyncWithTaskbar(monitor);
    InvalidateRect(monitor,nullptr,FALSE);
}

static void SwitchProfile(HWND monitor, int index) {
    const auto previous = g_config;
    if (!ApplyProfileToConfig(g_config, index)) return;
    if (!SaveConfig(monitor)) {
        g_config = previous;
        return;
    }
    RefreshProfileSettings();
    if (g_autoProfile >= 0) manualOverride = g_autoProfile;
    RefreshMonitoring(monitor,true);
    g_forcePresent = true;
    InvalidateRect(monitor, nullptr, FALSE);
}

static void ReleaseHotkeys(HWND host) {
    UnregisterHotKey(host, HOTKEY_TOGGLE_OVERLAY);
    UnregisterHotKey(host, HOTKEY_CYCLE_PROFILE);
}

static void OpenUserSettings(HWND owner) {
    if (g_deferredTemperatureChoice) {
        g_deferredTemperatureChoice = false;
        bool choseSensors = AskForTemperatureChoice(g_hHostWnd);
        if (choseSensors) g_sensorAccessRequest = SensorAccessRequest::JustApproved;
        UpdateAllMetrics();
        if (choseSensors) return;
    }
    OpenSettingsWindow((HINSTANCE)GetWindowLongPtrW(owner, GWLP_HINSTANCE), owner);
}

static bool ApplyWheelInput(HWND hWnd, UINT msg, WPARAM wParam) {
    const bool wasActive = ScrollOverlayActive();
    // Windows reports wheel-down as negative and horizontal right as positive.
    const bool vertical = msg == WM_MOUSEWHEEL || msg == WM_POINTERWHEEL;
    int delta = g_wheelDelta.Consume(GET_WHEEL_DELTA_WPARAM(wParam), vertical || IsSideTaskbar(g_taskbarEdge));
    if (!delta || !ScrollOverlay(delta)) return false;
    if (!wasActive) SetTimer(hWnd, TIMER_SCROLL, 16, NULL);
    InvalidateRect(hWnd, NULL, FALSE);
    return true;
}

static void RecoverMonitorWindow() {
    HWND taskbar = SelectedTaskbar();
    if (!taskbar) return;
    if (g_hWnd && IsWindow(g_hWnd)) {
        if (IsAttachedToTaskbar(g_hWnd, taskbar)) return;
        // A window that is still a popup can join the taskbar, and the sync
        // does that. Only a window that was orphaned by a taskbar that has
        // been replaced has to be replaced: a child of another process
        // cannot be moved to a different parent.
        if (!(GetWindowLongPtrW(g_hWnd, GWL_STYLE) & WS_CHILD)) return;
    }
    // Explorer replaces its taskbar now and then, and the replacement can
    // reuse the handle of the window it replaces. The monitor window is a
    // child of another process, so it survives that replacement as an orphan
    // of the dead taskbar: the handle still matches, but nothing is drawn.
    // Only the taskbar knows which children it really has, so ask it and
    // build a fresh window for the taskbar that is there now.
    if (g_hWnd && IsWindow(g_hWnd)) DestroyWindow(g_hWnd);
    g_hWnd = NULL;
    CleanupTaskbarHooks();
    CreateMonitorWindow((HINSTANCE)GetWindowLongPtrW(g_hHostWnd, GWLP_HINSTANCE));
    SetSettingsOwner(g_hWnd);
}

static LRESULT CALLBACK HostWndProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (msg == g_uTaskbarCreatedMsg) {
        AddTrayIcon();
        RecoverMonitorWindow();
        if (g_hWnd) {
            g_hTaskbar = SelectedTaskbar();
            InitTaskbarHooks(g_hWnd);
            SyncWithTaskbar(g_hWnd);
        }
        return 0;
    }
    switch (msg) {
    case WM_CREATE:
        SetTimer(hWnd, 3, 1000, NULL);
        return 0;
    case WM_TIMER:
        if (wParam == 3) RecoverMonitorWindow();
        if (wParam == 4) CheckForUpdates();
        if (wParam == 8) RefreshMonitoring(g_hWnd);
        if (wParam == TIMER_ELEVATION) { PollElevatedRestart(hWnd); RefreshHardwareSensorStatus(); }
        return 0;
    case WM_APPLY_HOTKEYS: {
        ReleaseHotkeys(hWnd);
        if (!wParam) return 0;
        auto assign = [hWnd](int id,DWORD code) {
            UINT m = HIBYTE(code);
            UINT mods = MOD_NOREPEAT | (m & HOTKEYF_CONTROL ? MOD_CONTROL : 0) |
                        (m & HOTKEYF_ALT ? MOD_ALT : 0) | (m & HOTKEYF_SHIFT ? MOD_SHIFT : 0);
            return RegisterHotKey(hWnd,id,mods,LOBYTE(code));
        };
        if (assign(HOTKEY_TOGGLE_OVERLAY,g_config.automation.toggle) && assign(HOTKEY_CYCLE_PROFILE,g_config.automation.cycle)) return 0;
        ReleaseHotkeys(hWnd);
        MessageBoxW(g_hSettingsWnd, L"A shortcut is already in use. Choose another in System > Automation and shortcuts.",
                    L"TaskbarMonitor shortcuts", MB_OK | MB_ICONWARNING);
        return 1;
    }
    case WM_HOTKEY:
        if (g_hWnd) SendMessageW(g_hWnd, msg, wParam, lParam);
        return 0;
    case WM_METRICS_READY:
        ReceiveActivity(g_nid);
        RefreshTrayTooltip();
        RefreshHardwareSensorStatus();
        RefreshOverlay(g_hWnd);
        if (g_sensorAccessRequest != SensorAccessRequest::None) {
            HardwareSensorStatus status = GetHardwareSensorStatus();
            bool missingCpu = g_config.useLibreHardware && g_config.showCPUTemp &&
                              (g_metrics.cpuTemp < 0 || g_metrics.cpuTempEstimated ||
                               (g_sensorAccessRequest == SensorAccessRequest::InstalledDriverOnly && !status.directCpu));
            bool missingGpu = g_config.useLibreHardware && g_config.showGPUTemp &&
                              (g_metrics.gpuTemp < 0 || g_metrics.gpuTempEstimated);
            CompleteSensorAccessRequest(g_sensorAccessRequest, hWnd, status, missingCpu, missingGpu);
        }
        return 0;
    case WM_SETTINGCHANGE:
    case WM_SYSCOLORCHANGE:
    case WM_DWMCOLORIZATIONCOLORCHANGED:
        // Shell broadcasts only reach top-level windows once the band is attached.
        if (g_hWnd && (GetWindowLongPtrW(g_hWnd, GWL_STYLE) & WS_CHILD))
            SendMessageW(g_hWnd, msg, wParam, lParam);
        break;
    case WM_TRAYICON:
        RecoverMonitorWindow();
        if (g_hWnd) SendMessageW(g_hWnd, msg, wParam, lParam);
        return 0;
    case WM_CLOSE:
        if (IsWindow(g_hSettingsWnd)) SendMessageW(g_hSettingsWnd,WM_CLOSE,0,0);
        if (!IsWindow(g_hSettingsWnd)) DestroyWindow(hWnd);
        return 0;
    case WM_DESTROY:
        ReleaseHotkeys(hWnd);
        KillTimer(hWnd, 3);
        KillTimer(hWnd, TIMER_ELEVATION);
        CancelElevatedRestart();
        if (g_hWnd && IsWindow(g_hWnd)) DestroyWindow(g_hWnd);
        Shell_NotifyIconW(NIM_DELETE, &g_nid);
        CleanupTaskbarHooks();
        CleanupMetrics();
        CloseSettingsWindow();
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hWnd, msg, wParam, lParam);
}

static void RefreshTrayTooltip() {
    if (!g_hWnd) return;
    wchar_t tip[128];
    if (g_config.showGPU && g_metrics.gpuUsage >= 0) {
        swprintf_s(tip, L"TaskbarMonitor | CPU %.0f%% | GPU %.0f%% | RAM %.0f%%",
                   g_metrics.cpuUsage, g_metrics.gpuUsage, g_metrics.memUsage);
    } else {
        swprintf_s(tip, L"TaskbarMonitor | CPU %.0f%% | RAM %.0f%%",
                   g_metrics.cpuUsage, g_metrics.memUsage);
    }
    if (wcscmp(tip, g_nid.szTip) == 0) return;
    wcscpy_s(g_nid.szTip, tip);
    Shell_NotifyIconW(NIM_MODIFY, &g_nid);
}

LRESULT CALLBACK WndProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
    case WM_APPLY_MONITORING:
        manualOverride = -1;
        RefreshMonitoring(hWnd,true);
        return 0;
    case WM_APPLY_HOTKEYS:
        if (!wParam && g_overlayHidden) {
            g_overlayHidden = false;
            SyncWithTaskbar(hWnd);
            InvalidateRect(hWnd, nullptr, FALSE);
        }
        return g_hHostWnd ? SendMessageW(g_hHostWnd, msg, wParam, 0) : 0;
    case WM_HOTKEY:
        if (!g_config.hotkeysEnabled) return 0;
        if (wParam == HOTKEY_TOGGLE_OVERLAY) {
            g_overlayHidden = !g_overlayHidden;
            SyncWithTaskbar(hWnd);
            if (!g_overlayHidden) InvalidateRect(hWnd, nullptr, FALSE);
        } else if (wParam == HOTKEY_CYCLE_PROFILE) {
            SwitchProfile(hWnd, (MonitoringConfig().activeProfile + 1) % g_config.profiles.size());
        }
        return 0;
    case WM_REQUEST_ELEVATION:
        if (g_config.useLibreHardware) RequestElevatedRestart(g_hSettingsWnd, g_hHostWnd, wParam != 0);
        RefreshHardwareSensorStatus();
        return 0;
    case WM_CREATE: {
        LONG_PTR exStyle = GetWindowLongPtrW(hWnd, GWL_EXSTYLE);
        if (g_config.clickThrough) exStyle |= WS_EX_TRANSPARENT;
        else exStyle &= ~WS_EX_TRANSPARENT;
        SetWindowLongPtrW(hWnd, GWL_EXSTYLE, exStyle);
        UpdateThemeColors();
        if (!g_initialized) {
            if (!InitMetrics(g_hHostWnd)) {
                MessageBoxW(hWnd, L"The hardware sampler could not be started.", L"TaskbarMonitor", MB_OK | MB_ICONERROR);
                return -1;
            }
            g_initialized = true;
        }
        SetTimer(hWnd,TIMER_METRICS,g_effectiveRate ? g_effectiveRate : g_config.refreshRateMs,NULL);
        if (g_config.appearance.mode == Rotating) SetTimer(hWnd,TIMER_ROTATE,g_config.appearance.rotationSec*1000,nullptr);
        break;
    }

    case WM_NCHITTEST:
        if (g_config.clickThrough) return HTTRANSPARENT;
        return DefWindowProcW(hWnd, msg, wParam, lParam);

    case WM_MOUSEMOVE: {
        if (g_config.clickThrough || !g_config.appearance.tooltips) return 0;
        int id = ReadingAt({short(LOWORD(lParam)),short(HIWORD(lParam))});
        if (id != hovered) {
            if (hovered >= 0) UpdateReadingTip(hWnd,-1);
            TRACKMOUSEEVENT track{sizeof(track),TME_HOVER | TME_LEAVE,hWnd,400};
            TrackMouseEvent(&track);
        }
        return 0;
    }
    case WM_MOUSEHOVER:
        UpdateReadingTip(hWnd,ReadingAt({short(LOWORD(lParam)),short(HIWORD(lParam))}));
        return 0;
    case WM_MOUSELEAVE:
    case WM_CANCELMODE:
        UpdateReadingTip(hWnd,-1);
        break;
    case WM_RBUTTONUP: {
        if (g_config.clickThrough) return 0;
        POINT pt{short(LOWORD(lParam)),short(HIWORD(lParam))};
        int id = ReadingAt(pt);
        UpdateReadingTip(hWnd,-1);
        if (id >= 0 && ClientToScreen(hWnd,&pt)) ShowReadingMenu(hWnd,pt,id);
        return 0;
    }
    case WM_SHOWWINDOW:
        if (!wParam) UpdateReadingTip(hWnd,-1);
        return DefWindowProcW(hWnd,msg,wParam,lParam);
    case WM_LBUTTONDBLCLK:
    case WM_LBUTTONDOWN:
        UpdateReadingTip(hWnd,-1);
        if (!g_config.clickThrough) OpenUserSettings(hWnd);
        break;

    case WM_MOUSEWHEEL:
    case WM_MOUSEHWHEEL: {
        if (!(LOWORD(wParam) & MK_CONTROL))
            ApplyWheelInput(hWnd, msg, wParam);
        return 0;
    }

    case WM_POINTERWHEEL:
    case WM_POINTERHWHEEL:
        if (!(GetKeyState(VK_CONTROL) & 0x8000))
            ApplyWheelInput(hWnd, msg, wParam);
        return 0;

    case WM_TRAYICON: {
        UINT event = LOWORD(lParam);
        if (event == WM_CONTEXTMENU || (!g_nid.uVersion && event == WM_RBUTTONUP)) {
            NOTIFYICONIDENTIFIER icon = {sizeof(icon), g_hHostWnd, g_nid.uID};
            RECT bounds;
            if (FAILED(Shell_NotifyIconGetRect(&icon, &bounds))) {
                POINT pt = {};
                GetCursorPos(&pt);
                bounds = {pt.x, pt.y, pt.x, pt.y};
            }
            UINT cmd = ui::ShowTrayMenu(g_hHostWnd, bounds, g_taskbarEdge, g_config.settingsTheme, g_config.clickThrough);
            if (cmd == ID_TRAY_SETTINGS) {
                OpenUserSettings(hWnd);
            } else if (cmd == ID_TRAY_TASKMGR) {
                ShellExecuteW(NULL, L"open", L"taskmgr.exe", NULL, NULL, SW_SHOW);
            } else if (cmd == ID_TRAY_REFRESH) {
                UpdateThemeColors();
                SyncWithTaskbar(hWnd);
                g_forcePresent = true;
                InvalidateRect(hWnd, NULL, FALSE);
            } else if (cmd == ID_TRAY_CLICKTHROUGH) {
                g_config.clickThrough = !g_config.clickThrough;
                if (SaveConfig(hWnd)) {
                    LONG_PTR exStyle = GetWindowLongPtrW(hWnd, GWL_EXSTYLE);
                    if (g_config.clickThrough) exStyle |= WS_EX_TRANSPARENT;
                    else exStyle &= ~WS_EX_TRANSPARENT;
                    SetWindowLongPtrW(hWnd, GWL_EXSTYLE, exStyle);
                } else g_config.clickThrough = !g_config.clickThrough;
            } else if (cmd >= ID_TRAY_PROFILE_BASE && cmd < ID_TRAY_PROFILE_BASE + 3) {
                SwitchProfile(hWnd, int(cmd - ID_TRAY_PROFILE_BASE));
            } else if (cmd == ID_TRAY_EXIT) {
                if (IsWindow(g_hSettingsWnd)) SendMessageW(g_hSettingsWnd, WM_CLOSE, 0, 0);
                if (!IsWindow(g_hSettingsWnd)) DestroyWindow(g_hHostWnd);
            }
        } else if (event == WM_LBUTTONDBLCLK || event == NIN_KEYSELECT) {
            OpenUserSettings(hWnd);
        }
        break;
    }

    case WM_SETTINGCHANGE:
    case WM_THEMECHANGED:
    case WM_SYSCOLORCHANGE:
    case WM_DWMCOLORIZATIONCOLORCHANGED:
        UpdateThemeColors();
        SyncWithTaskbar(hWnd);
        g_forcePresent = true;
        InvalidateRect(hWnd, NULL, FALSE);
        break;

    case WM_DISPLAYCHANGE:
    case WM_DPICHANGED:
    case WM_TASKBAR_SYNC:
        g_forcePresent = true;
        SyncWithTaskbar(hWnd);
        break;

    case WM_TIMER:
        if (wParam == TIMER_METRICS) {
            UpdateAllMetrics();
        } else if (wParam == TIMER_ROTATE) {
            RefreshOverlay(hWnd);
        } else if (wParam == TIMER_PLACEMENT) {
            TickTaskbarPlacement(hWnd);
        } else if (wParam == TIMER_SCROLL) {
            if (AdvanceScrollOverlay()) InvalidateRect(hWnd, NULL, FALSE);
            if (!ScrollOverlayActive()) KillTimer(hWnd, TIMER_SCROLL);
        }
        break;

    case WM_STYLECHANGED:
        // Toggling WS_EX_LAYERED discards the compositor's copy of the last frame.
        if (int(wParam) == GWL_EXSTYLE && (reinterpret_cast<STYLESTRUCT*>(lParam)->styleNew & WS_EX_LAYERED)) {
            g_forcePresent = true;
            InvalidateRect(hWnd, nullptr, FALSE);
        }
        return DefWindowProcW(hWnd, msg, wParam, lParam);
    case WM_PAINT: {
        PAINTSTRUCT ps;
        BeginPaint(hWnd, &ps);
        RECT client = {};
        GetClientRect(hWnd, &client);
        SIZE size = {client.right, client.bottom};
        if (size.cx > 0 && size.cy > 0) {
            if (!g_paintDc) g_paintDc = CreateCompatibleDC(NULL);
            if (g_paintDc && (!g_paintBitmap || g_paintSize.cx != size.cx || g_paintSize.cy != size.cy)) {
                if (g_paintOldBitmap) { SelectObject(g_paintDc, g_paintOldBitmap); g_paintOldBitmap = NULL; }
                if (g_paintBitmap) { DeleteObject(g_paintBitmap); g_paintBitmap = NULL; }
                BITMAPINFO info = {};
                info.bmiHeader = {sizeof(BITMAPINFOHEADER), size.cx, -size.cy, 1, 32, BI_RGB};
                g_paintPixels = NULL;
                g_paintBitmap = CreateDIBSection(g_paintDc, &info, DIB_RGB_COLORS, &g_paintPixels, NULL, 0);
                if (g_paintBitmap) {
                    g_paintOldBitmap = SelectObject(g_paintDc, g_paintBitmap);
                    g_paintSize = size;
                } else {
                    g_paintSize = {};
                }
                g_forcePresent = true;
            }
            if (g_paintBitmap && g_paintPixels) {
                DWORD* pixel = static_cast<DWORD*>(g_paintPixels);
                RenderOverlay(hWnd, g_paintDc, pixel, size.cx);
                if (hovered >= 0) {
                    POINT pt;
                    GetCursorPos(&pt);
                    ScreenToClient(hWnd,&pt);
                    UpdateReadingTip(hWnd,PtInRect(&client,pt) ? ReadingAt(pt) : -1);
                }
                const size_t count = static_cast<size_t>(size.cx) * size.cy;
                const size_t bytes = count * sizeof(DWORD);
                bool changed = g_forcePresent || g_lastPixels.size() != count ||
                               memcmp(g_lastPixels.data(), pixel, bytes) != 0;
                if (changed) {
                    if (g_lastPixels.size() != count) g_lastPixels.resize(count);
                    memcpy(g_lastPixels.data(), pixel, bytes);
                    BLENDFUNCTION blend = {AC_SRC_OVER, 0, 255, AC_SRC_ALPHA};
                    POINT origin = {};
                    g_forcePresent = !UpdateLayeredWindow(hWnd, NULL, NULL, &size, g_paintDc, &origin, 0, &blend, ULW_ALPHA);
                }
            }
        }
        EndPaint(hWnd, &ps);
        return 0;
    }

    case WM_DESTROY:
        if (readingTip) DestroyWindow(readingTip);
        readingTip = nullptr;
        hovered = -1;
        KillTimer(hWnd,TIMER_ROTATE);
        KillTimer(hWnd, TIMER_METRICS);
        KillTimer(hWnd, TIMER_PLACEMENT);
        KillTimer(hWnd, TIMER_SCROLL);
        ReleasePaintSurface();
        CleanupTaskbarHooks();
        if (g_hWnd == hWnd) g_hWnd = NULL;
        break;

    default:
        return DefWindowProcW(hWnd, msg, wParam, lParam);
    }
    return 0;
}

static void CreateMonitorWindow(HINSTANCE hInstance) {
    if (g_hWnd && IsWindow(g_hWnd)) return;
    // The window is a plain popup on purpose. A window that is created with
    // a window of another process as its parent keeps that window as its
    // owner, and the shell then refuses to take it as a child.
    g_hWnd = CreateWindowExW(
        WS_EX_LAYERED | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
        L"TaskbarMonitor", L"TaskbarMonitor", WS_POPUP,
        0, 0, g_curWidth, g_monitorHeight, NULL, NULL, hInstance, NULL);
    if (!g_hWnd) return;
    g_hTaskbar = SelectedTaskbar();
    BOOL excludeFromPeek = TRUE;
    DwmSetWindowAttribute(g_hWnd, DWMWA_EXCLUDED_FROM_PEEK,
                          &excludeFromPeek, sizeof(excludeFromPeek));
    InitTaskbarHooks(g_hWnd);
    UpdateAllMetrics();
    SyncWithTaskbar(g_hWnd);
}

int WINAPI wWinMain(HINSTANCE hInstance, HINSTANCE, PWSTR pCmdLine, int) {
    bool elevatedRestart = false;
    bool installCpuDriver = false;
    // Never load elevated native sensor DLLs from a writable application folder or PATH.
    if (IsProcessElevated() && !SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_SYSTEM32)) return 1;
    if (!AcceptElevatedRestart(elevatedRestart, installCpuDriver)) return 1;
    HANDLE instanceMutex = CreateMutexW(NULL, FALSE, L"Local\\TaskbarMonitor.SingleInstance");
    if (!instanceMutex) return 1;
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        CloseHandle(instanceMutex);
        return 0;
    }

    INITCOMMONCONTROLSEX icex = { sizeof(INITCOMMONCONTROLSEX), ICC_STANDARD_CLASSES | ICC_TAB_CLASSES | ICC_HOTKEY_CLASS };
    InitCommonControlsEx(&icex);

    if (!ShowLicenseDialog(hInstance)) {
        return 0;
    }
    LoadConfig();
    bool openSettings = pCmdLine && wcsstr(pCmdLine, L"--settings");
    bool bAutoStart = pCmdLine && wcsstr(pCmdLine, L"--autostart");
    if (!openSettings && !bAutoStart) {
        AutostartInfo autostartInfo = QueryAutostartStatus();
        if (autostartInfo.status != AUTOSTART_ENABLED) {
            ShowAutostartDialog(hInstance, NULL, autostartInfo);
            g_config.runAtStartup = IsAutostartEnabled();
        }
    }
    if (elevatedRestart && !g_config.temperatureChoiceMade) {
        // A verified sensor handoff also carries an opt-in that could only be saved for this session.
        g_config.temperatureChoiceMade = g_config.useLibreHardware = true;
    }
    g_deferredTemperatureChoice = bAutoStart && !openSettings && !g_config.temperatureChoiceMade;
    if (g_deferredTemperatureChoice) g_config.useLibreHardware = false;
    bool choseSensors = !elevatedRestart && !g_deferredTemperatureChoice && AskForTemperatureChoice(NULL);
    if (choseSensors) g_sensorAccessRequest = SensorAccessRequest::JustApproved;
    else if (!openSettings && !elevatedRestart && g_config.useLibreHardware &&
             !(pCmdLine && wcsstr(pCmdLine, L"--update-restart")))
        g_sensorAccessRequest = bAutoStart ? SensorAccessRequest::InstalledDriverOnly : SensorAccessRequest::SavedChoice;
    if (installCpuDriver && g_config.useLibreHardware) {
        HRESULT result = InstallCpuSensorDriver();
        if (result == HRESULT_FROM_WIN32(ERROR_SUCCESS_REBOOT_REQUIRED))
            MessageBoxW(NULL, L"Restart Windows to finish enabling direct CPU temperatures.", L"TaskbarMonitor", MB_OK | MB_ICONINFORMATION);
        else if (FAILED(result)) {
            wchar_t text[160];
            swprintf(text, _countof(text), L"Could not install the CPU sensor driver (0x%08lX). Temperature fallbacks are still available.",
                     static_cast<unsigned long>(result));
            MessageBoxW(NULL, text, L"TaskbarMonitor", MB_OK | MB_ICONWARNING);
        }
    }

    g_uTaskbarCreatedMsg = RegisterWindowMessageW(L"TaskbarCreated");
    g_hTaskbar = SelectedTaskbar();

    WNDCLASSEXW wc = { sizeof(WNDCLASSEXW) };
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hInstance;
    wc.lpszClassName = L"TaskbarMonitor";
    wc.hCursor = LoadCursor(NULL, IDC_ARROW);
    wc.hIcon = LoadIconW(hInstance, MAKEINTRESOURCEW(IDI_TASKBARMONITOR));
    wc.hIconSm = (HICON)LoadImageW(hInstance, MAKEINTRESOURCEW(IDI_TASKBARMONITOR),
                                  IMAGE_ICON, GetSystemMetrics(SM_CXSMICON),
                                  GetSystemMetrics(SM_CYSMICON), LR_SHARED);
    RegisterClassExW(&wc);

    WNDCLASSEXW hostClass = { sizeof(WNDCLASSEXW) };
    hostClass.lpfnWndProc = HostWndProc;
    hostClass.hInstance = hInstance;
    hostClass.lpszClassName = L"TaskbarMonitorHost";
    RegisterClassExW(&hostClass);
    g_hHostWnd = CreateWindowExW(WS_EX_TOOLWINDOW, hostClass.lpszClassName,
                                  L"TaskbarMonitorHost", WS_POPUP,
                                  0, 0, 0, 0, NULL, NULL, hInstance, NULL);
    if (!g_hHostWnd) return 0;
    // Explorer sends these notifications from a lower-integrity process after elevation.
    ChangeWindowMessageFilterEx(g_hHostWnd, WM_TRAYICON, MSGFLT_ALLOW, NULL);
    if (g_uTaskbarCreatedMsg) ChangeWindowMessageFilterEx(g_hHostWnd, g_uTaskbarCreatedMsg, MSGFLT_ALLOW, NULL);
    CreateMonitorWindow(hInstance);
    if (!g_hWnd) {
        DestroyWindow(g_hHostWnd);
        return 0;
    }

    // Tray Icon
    g_nid.hWnd = g_hHostWnd;
    g_nid.uID = 1001;
    g_nid.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP | NIF_SHOWTIP;
    g_nid.uCallbackMessage = WM_TRAYICON;
    g_nid.hIcon = wc.hIconSm;
    wcscpy_s(g_nid.szTip, L"TaskbarMonitor");
    AddTrayIcon();

    RefreshMonitoring(g_hWnd,true);
    RefreshTrayTooltip();
    if (g_config.hotkeysEnabled && SendMessageW(g_hHostWnd, WM_APPLY_HOTKEYS, TRUE, 0)) {
        g_config.hotkeysEnabled = false;
        SaveConfig(g_hHostWnd);
    }

    CheckForUpdates();
    SetTimer(g_hHostWnd, 4, 24 * 60 * 60 * 1000, NULL);

    if (openSettings && !choseSensors) {
        OpenSettingsWindow(hInstance, g_hWnd);
        if (elevatedRestart) ShowTemperatureSettings();
    }

    MSG msg;
    while (GetMessageW(&msg, NULL, 0, 0)) {
        if (msg.message == WM_KEYDOWN && msg.wParam == 'F' && (GetKeyState(VK_CONTROL) & 0x8000) &&
            g_hSettingsWnd && GetAncestor(msg.hwnd,GA_ROOT) == g_hSettingsWnd) {
            HWND search = GetDlgItem(g_hSettingsWnd,IDC_SEARCH);
            SetFocus(search);
            SendMessageW(search,EM_SETSEL,0,-1);
            continue;
        }
        if (g_hSettingsWnd && IsWindow(g_hSettingsWnd) && IsDialogMessageW(g_hSettingsWnd, &msg)) continue;
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    ShutdownTaskbarHooks();
    CloseHandle(instanceMutex);
    return (int)msg.wParam;
}
