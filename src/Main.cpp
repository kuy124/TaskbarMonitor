#include "Common.h"
#include "Config.h"
#include <wchar.h>
#include "Theme.h"
#include "Metrics.h"
#include "Renderer.h"
#include "TaskbarSync.h"
#include "SettingsWindow.h"
#include "StartupDialog.h"
#include "License.h"
#include "Resource.h"
#include "Updater.h"
#include "Elevation.h"
#include "WindowsUI.h"

HWND g_hWnd = NULL;
static HWND g_hHostWnd = NULL;
static bool g_initialized = false;
static bool g_deferredTemperatureChoice = false;
static SensorAccessRequest g_sensorAccessRequest = SensorAccessRequest::None;
static WheelDeltaAccumulator g_wheelDelta;
UINT g_uTaskbarCreatedMsg = 0;
NOTIFYICONDATAW g_nid = { sizeof(NOTIFYICONDATAW) };

static void AddTrayIcon() {
    if (Shell_NotifyIconW(NIM_ADD, &g_nid)) {
        g_nid.uVersion = NOTIFYICON_VERSION_4;
        if (!Shell_NotifyIconW(NIM_SETVERSION, &g_nid)) g_nid.uVersion = 0;
    }
}

static void CreateMonitorWindow(HINSTANCE hInstance);
static void RefreshTrayTooltip();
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

static bool ApplyWheelInput(HWND hWnd, int wheelValue) {
    const bool wasActive = ScrollOverlayActive();
    int delta = g_wheelDelta.Consume(wheelValue, IsSideTaskbar(g_taskbarEdge));
    if (!delta || !ScrollOverlay(delta)) return false;
    if (!wasActive) SetTimer(hWnd, TIMER_SCROLL, 16, NULL);
    InvalidateRect(hWnd, NULL, FALSE);
    return true;
}

static void RecoverMonitorWindow() {
    HWND taskbar = FindWindowW(L"Shell_TrayWnd", NULL);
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
}

static LRESULT CALLBACK HostWndProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (msg == g_uTaskbarCreatedMsg) {
        AddTrayIcon();
        RecoverMonitorWindow();
        if (g_hWnd) {
            g_hTaskbar = FindWindowW(L"Shell_TrayWnd", NULL);
            InitTaskbarHooks(g_hWnd);
            SyncWithTaskbar(g_hWnd);
        }
        return 0;
    }
    switch (msg) {
    case WM_CREATE:
        SetTimer(hWnd, 3, 200, NULL);
        return 0;
    case WM_TIMER:
        if (wParam == 3) RecoverMonitorWindow();
        if (wParam == 4) CheckForUpdates();
        if (wParam == TIMER_ELEVATION) { PollElevatedRestart(hWnd); RefreshHardwareSensorStatus(); }
        return 0;
    case WM_METRICS_READY:
        g_metrics = GetLatestMetrics();
        RefreshTrayTooltip();
        RefreshHardwareSensorStatus();
        if (g_hWnd && IsWindow(g_hWnd)) InvalidateRect(g_hWnd, NULL, FALSE);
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
    case WM_DESTROY:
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
    swprintf(g_nid.szTip, _countof(g_nid.szTip), L"TaskbarMonitor | CPU %.0f%% | RAM %.0f%%",
             g_metrics.cpuUsage, g_metrics.memUsage);
    Shell_NotifyIconW(NIM_MODIFY, &g_nid);
}

LRESULT CALLBACK WndProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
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
        SetTimer(hWnd, TIMER_METRICS, g_config.refreshRateMs, NULL);
        break;
    }

    case WM_NCHITTEST:
        if (g_config.clickThrough) return HTTRANSPARENT;
        return DefWindowProcW(hWnd, msg, wParam, lParam);

    case WM_LBUTTONDBLCLK:
    case WM_LBUTTONDOWN:
        if (!g_config.clickThrough) {
            OpenUserSettings(hWnd);
        }
        break;

    case WM_MOUSEWHEEL:
    case WM_MOUSEHWHEEL: {
        if (!(LOWORD(wParam) & MK_CONTROL))
            ApplyWheelInput(hWnd, GET_WHEEL_DELTA_WPARAM(wParam));
        return 0;
    }

    case WM_POINTERWHEEL:
    case WM_POINTERHWHEEL:
        if (!(LOWORD(wParam) & MK_CONTROL))
            ApplyWheelInput(hWnd, GET_WHEEL_DELTA_WPARAM(wParam));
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
                InvalidateRect(hWnd, NULL, FALSE);
            } else if (cmd == ID_TRAY_CLICKTHROUGH) {
                g_config.clickThrough = !g_config.clickThrough;
                if (SaveConfig(hWnd)) {
                    LONG_PTR exStyle = GetWindowLongPtrW(hWnd, GWL_EXSTYLE);
                    if (g_config.clickThrough) exStyle |= WS_EX_TRANSPARENT;
                    else exStyle &= ~WS_EX_TRANSPARENT;
                    SetWindowLongPtrW(hWnd, GWL_EXSTYLE, exStyle);
                } else g_config.clickThrough = !g_config.clickThrough;
            } else if (cmd == ID_TRAY_EXIT) {
                DestroyWindow(g_hHostWnd);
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
        InvalidateRect(hWnd, NULL, FALSE);
        break;

    case WM_DISPLAYCHANGE:
    case WM_DPICHANGED:
    case WM_TASKBAR_SYNC:
        SyncWithTaskbar(hWnd);
        break;

    case WM_TIMER:
        if (wParam == TIMER_METRICS) {
            UpdateAllMetrics();
        } else if (wParam == TIMER_PLACEMENT) {
            TickTaskbarPlacement(hWnd);
        } else if (wParam == TIMER_SCROLL) {
            if (AdvanceScrollOverlay()) InvalidateRect(hWnd, NULL, FALSE);
            if (!ScrollOverlayActive()) KillTimer(hWnd, TIMER_SCROLL);
        }
        break;

    case WM_PAINT: {
        PAINTSTRUCT ps;
        BeginPaint(hWnd, &ps);
        RECT client = {};
        GetClientRect(hWnd, &client);
        SIZE size = {client.right, client.bottom};
        HDC dc = CreateCompatibleDC(NULL);
        BITMAPINFO info = {};
        info.bmiHeader = {sizeof(BITMAPINFOHEADER), size.cx, -size.cy, 1, 32, BI_RGB};
        void* pixels = NULL;
        HBITMAP bitmap = dc && size.cx > 0 && size.cy > 0
            ? CreateDIBSection(dc, &info, DIB_RGB_COLORS, &pixels, NULL, 0) : NULL;
        if (bitmap) {
            HGDIOBJ previous = SelectObject(dc, bitmap);
            const bool hasReadings = RenderOverlay(hWnd, dc);
            GdiFlush();
            DWORD* pixel = static_cast<DWORD*>(pixels);
            const size_t count = static_cast<size_t>(size.cx) * size.cy;
            for (size_t i = 0; i < count; ++i)
                pixel[i] = (pixel[i] & 0x00ffffff) == g_transparentKey
                    ? (hasReadings ? 0x01000000 : 0) : pixel[i] | 0xff000000;
            BLENDFUNCTION blend = {AC_SRC_OVER, 0, 255, AC_SRC_ALPHA};
            POINT origin = {};
            UpdateLayeredWindow(hWnd, NULL, NULL, &size, dc, &origin, 0, &blend, ULW_ALPHA);
            SelectObject(dc, previous);
            DeleteObject(bitmap);
        }
        if (dc) DeleteDC(dc);
        EndPaint(hWnd, &ps);
        return 0;
    }

    case WM_DESTROY:
        KillTimer(hWnd, TIMER_METRICS);
        KillTimer(hWnd, TIMER_PLACEMENT);
        KillTimer(hWnd, TIMER_SCROLL);
        CloseSettingsWindow();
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
    g_hTaskbar = FindWindowW(L"Shell_TrayWnd", NULL);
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

    INITCOMMONCONTROLSEX icex = { sizeof(INITCOMMONCONTROLSEX), ICC_STANDARD_CLASSES | ICC_TAB_CLASSES };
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
    g_hTaskbar = FindWindowW(L"Shell_TrayWnd", NULL);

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

    RefreshTrayTooltip();

    CheckForUpdates();
    SetTimer(g_hHostWnd, 4, 24 * 60 * 60 * 1000, NULL);

    if (openSettings && !choseSensors) {
        OpenSettingsWindow(hInstance, g_hWnd);
        if (elevatedRestart) ShowTemperatureSettings();
    }

    MSG msg;
    while (GetMessageW(&msg, NULL, 0, 0)) {
        if (g_hSettingsWnd && IsWindow(g_hSettingsWnd) && IsDialogMessageW(g_hSettingsWnd, &msg)) continue;
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    ShutdownTaskbarHooks();
    CloseHandle(instanceMutex);
    return (int)msg.wParam;
}
