#include "Config.h"
#include "Metrics.h"
#include "GpuUsage.h"
#include "SettingsWindow.h"
#include "StartupDialog.h"
#include "License.h"
#include "Resource.h"
#include "Renderer.h"
#include "Theme.h"
#include "WindowsUI.h"
#include "TaskbarSync.h"
#include "Elevation.h"
#include <atomic>
#include <cassert>
#include <cstring>
#include <limits>
#include <cstdio>

// Test the real save implementation without writing the user's Registry.
static LONG createError = ERROR_SUCCESS;
static const wchar_t* failedValue = nullptr;
static int writes = 0, warnings = 0;
static DWORD savedHardware = 0;
static DWORD savedTemperatureMode = 2;
static LONG FakeCreateKey(HKEY, LPCWSTR, DWORD, LPWSTR, DWORD, REGSAM, LPSECURITY_ATTRIBUTES, PHKEY key, LPDWORD) {
    writes = 0;
    if (createError == ERROR_SUCCESS) *key = reinterpret_cast<HKEY>(1);
    return createError;
}
static LONG FakeSetValue(HKEY, LPCWSTR name, DWORD, DWORD type, const BYTE* data, DWORD) {
    ++writes;
    if (type == REG_DWORD && wcscmp(name, L"UseLibreHardware") == 0) std::memcpy(&savedHardware, data, sizeof(savedHardware));
    if (type == REG_DWORD && wcscmp(name, L"TemperatureMode") == 0) std::memcpy(&savedTemperatureMode, data, sizeof(savedTemperatureMode));
    return failedValue && wcscmp(name, failedValue) == 0 ? ERROR_ACCESS_DENIED : ERROR_SUCCESS;
}
static LONG FakeCloseKey(HKEY key) { return key == reinterpret_cast<HKEY>(1) ? ERROR_SUCCESS : RegCloseKey(key); }
static int FakeMessageBox(HWND, LPCWSTR, LPCWSTR, UINT) { ++warnings; return IDOK; }
#define RegCreateKeyExW FakeCreateKey
#define RegSetValueExW FakeSetValue
#define RegCloseKey FakeCloseKey
#define MessageBoxW FakeMessageBox
#include "../src/Config.cpp"
#undef RegCreateKeyExW
#undef RegSetValueExW
#undef RegCloseKey
#undef MessageBoxW

// Exercise the actual sampler/UI with a deterministic slow backend.
static std::atomic<int> samples{0};
static std::atomic<int> sensorScenario{0};
static HardwareSensorStatus FakeHardwareRead() {
    Sleep(150);
    ++samples;
    HardwareSensorStatus status;
    status.checked = status.running = true;
    status.temperatures.cpu = 61.5;
    status.temperatures.gpu = 53;
    status.cpuSource = L"CPU Package";
    status.gpuSource = L"GPU Core";
    if (sensorScenario == 1) status.temperatures.cpu = 93;
    if (sensorScenario == 2) { status.temperatures.cpu = -1; status.cpuSource.clear(); }
    if (sensorScenario == 3) {
        status.temperatures.cpu = 81.4;
        status.temperatures.gpu = 60.5;
        status.cpuSource = status.gpuSource = L"Acer NitroSense telemetry";
    }
    if (sensorScenario == 4) {
        status.temperatures.cpu = -1;
        status.cpuSource.clear();
        status.directCpuSupported = true;
    }
    return status;
}
static void FakeHardwareClose() {}
static BOOL FakeSystemTimes(FILETIME* idle, FILETIME* kernel, FILETIME* user) {
    // Kernel time includes idle time. Equal deltas give 50% CPU on every sample.
    static DWORD tick = 0;
    *idle = *kernel = *user = FILETIME{++tick, 0};
    return TRUE;
}
#define GetSystemTimes FakeSystemTimes
#define ReadHardwareTemperatures FakeHardwareRead
#define CloseHardwareSensors FakeHardwareClose
#include "../src/Metrics.cpp"
#undef GetSystemTimes
#undef ReadHardwareTemperatures
#undef CloseHardwareSensors

static bool updaterElevated = true;
static int updateResources = 0;
static bool FakeUpdaterElevation() { return updaterElevated; }
static HRSRC FakeUpdateResource(HMODULE, LPCWSTR, LPCWSTR) { ++updateResources; return NULL; }
#define IsProcessElevated FakeUpdaterElevation
#define FindResourceW FakeUpdateResource
#include "../src/Updater.cpp"
#undef IsProcessElevated
#undef FindResourceW

HWND g_hWnd = NULL;
static int elevationRequests = 0;
static bool driverInstallRequested = false;
static int trayMenus = 0;
void SyncWithTaskbar(HWND) {}
static LRESULT CALLBACK HostProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    if (message == WM_INITMENUPOPUP) {
        HMENU menu = reinterpret_cast<HMENU>(wParam);
        assert(GetMenuDefaultItem(menu, FALSE, 0) == ID_TRAY_SETTINGS);
        for (UINT id : {ID_TRAY_SETTINGS, ID_TRAY_TASKMGR, ID_TRAY_REFRESH, ID_TRAY_CLICKTHROUGH, ID_TRAY_EXIT}) {
            wchar_t name[64];
            assert(GetMenuStringW(menu, id, name, _countof(name), MF_BYCOMMAND) > 0);
            assert(bool(GetMenuState(menu, id, MF_BYCOMMAND) & MF_CHECKED) == (id == ID_TRAY_CLICKTHROUGH && trayMenus == 1));
        }
        if (trayMenus == 0) {
            PostMessageW(window, WM_KEYDOWN, VK_DOWN, 0);
            PostMessageW(window, WM_KEYDOWN, VK_RETURN, 0);
        } else if (trayMenus == 1) PostMessageW(window, WM_CHAR, 't', 0);
        else PostMessageW(window, WM_KEYDOWN, VK_ESCAPE, 0);
        ++trayMenus;
        return 0;
    }
    if (message == WM_REQUEST_ELEVATION) {
        ++elevationRequests;
        driverInstallRequested = wParam != 0;
        return 0;
    }
    if (message == WM_METRICS_READY) {
        g_metrics = GetLatestMetrics();
        RefreshHardwareSensorStatus();
        return 0;
    }
    return DefWindowProcW(window, message, wParam, lParam);
}
template<class Ready> static void WaitFor(Ready ready) {
    ULONGLONG start = GetTickCount64();
    while (!ready()) {
        MSG message;
        while (PeekMessageW(&message, NULL, 0, 0, PM_REMOVE)) { TranslateMessage(&message); DispatchMessageW(&message); }
        assert(GetTickCount64() - start < 15000);
        UpdateAllMetrics();
        MsgWaitForMultipleObjects(0, NULL, FALSE, 10, QS_ALLINPUT);
    }
}
static void Click(HWND button) {
    assert(button);
    SendMessageW(GetParent(button), WM_COMMAND, MAKEWPARAM(GetDlgCtrlID(button), BN_CLICKED), reinterpret_cast<LPARAM>(button));
}

static int temperatureAnswer = IDCANCEL, temperatureQuestions = 0;
static int licenseAnswer = IDCANCEL, licenseQuestions = 0;
static LRESULT CALLBACK AnswerFirstRunDialog(int code, WPARAM window, LPARAM info) {
    if (code == HCBT_ACTIVATE) {
        HWND dialog = reinterpret_cast<HWND>(window);
        if (GetDlgItem(dialog, IDC_LIC_TEXT)) {
            ++licenseQuestions;
            HWND edit = GetDlgItem(dialog, IDC_LIC_TEXT);
            assert(edit && (GetWindowLongPtrW(edit, GWL_STYLE) & ES_READONLY));
            std::wstring text(GetWindowTextLengthW(edit) + 1, L'\0');
            GetWindowTextW(edit, text.data(), static_cast<int>(text.size()));
            assert(text.find(L"MIT LICENSE") != std::wstring::npos);
            assert(text.find(L"LibreHardwareMonitorLib") != std::wstring::npos);
            assert(text.find(L"SUCH HOLDER OR OTHER PARTY HAS BEEN ADVISED") != std::wstring::npos);
            for (size_t i = 1; i < text.size(); ++i) assert(text[i] != L'\n' || text[i - 1] == L'\r');
            SendMessageW(edit, WM_VSCROLL, SB_BOTTOM, 0);
            assert(SendMessageW(edit, EM_GETFIRSTVISIBLELINE, 0, 0) > 0);
            PostMessageW(dialog, WM_COMMAND, licenseAnswer, 0);
        } else if (GetDlgItem(dialog, IDYES) && GetDlgItem(dialog, IDNO)) {
            ++temperatureQuestions;
            assert(LOWORD(SendMessageW(dialog, DM_GETDEFID, 0, 0)) == (g_config.useLibreHardware ? IDYES : IDNO));
            PostMessageW(dialog, WM_COMMAND, temperatureAnswer, 0);
        } else if (GetDlgItem(dialog, IDC_DIALOG_BODY)) {
            assert(!IsWindowEnabled(GetDlgItem(dialog, IDOK)));
            PostMessageW(dialog, WM_CLOSE, 0, 0);
        }
    }
    return CallNextHookEx(NULL, code, window, info);
}

static void CheckFirstRunDialogs() {
    wchar_t path[96];
    swprintf_s(path, L"Software\\TaskbarMonitorChoiceTest-%lu-%llu", GetCurrentProcessId(), GetTickCount64());
    HKEY root;
    DWORD disposition;
    assert(RegCreateKeyExW(HKEY_CURRENT_USER, path, 0, NULL, 0, KEY_ALL_ACCESS, NULL, &root, &disposition) == ERROR_SUCCESS);
    assert(disposition == REG_CREATED_NEW_KEY && RegOverridePredefKey(HKEY_CURRENT_USER, root) == ERROR_SUCCESS);
    HHOOK hook = SetWindowsHookExW(WH_CBT, AnswerFirstRunDialog, NULL, GetCurrentThreadId());
    assert(hook);

    HINSTANCE instance = GetModuleHandleW(NULL);
    assert(!ShowLicenseDialog(instance) && !IsLicenseAccepted());
    licenseAnswer = IDOK;
    assert(ShowLicenseDialog(instance) && IsLicenseAccepted());
    assert(ShowLicenseDialog(instance) && licenseQuestions == 2);
    AutostartInfo managed = {};
    managed.status = AUTOSTART_UNAVAILABLE;
    managed.isPolicyManaged = true;
    assert(!ShowAutostartDialog(instance, NULL, managed));

    LoadConfig();
    assert(!g_config.temperatureChoiceMade && !g_config.useLibreHardware);
    assert(!AskForTemperatureChoice(NULL)); // Cancel defers; it isn't a saved No.
    LoadConfig();
    assert(!g_config.temperatureChoiceMade && temperatureQuestions == 1);
    DWORD legacy = 1;
    assert(RegSetKeyValueW(HKEY_CURRENT_USER, CONFIG_REGISTRY_KEY, L"UseLibreHardware", REG_DWORD, &legacy, sizeof(legacy)) == ERROR_SUCCESS);
    LoadConfig();
    assert(!g_config.temperatureChoiceMade && g_config.useLibreHardware);
    for (int answer : {IDNO, IDYES}) {
        temperatureAnswer = answer;
        int before = temperatureQuestions;
        assert(AskForTemperatureChoice(NULL) == (answer == IDYES));
        LoadConfig();
        assert(g_config.temperatureChoiceMade && g_config.useLibreHardware == (answer == IDYES));
        assert(!AskForTemperatureChoice(NULL) && temperatureQuestions == before + 1);
        if (answer == IDNO) {
            assert(RegDeleteKeyValueW(HKEY_CURRENT_USER, CONFIG_REGISTRY_KEY, L"TemperatureMode") == ERROR_SUCCESS);
            LoadConfig();
        }
    }
    UnhookWindowsHookEx(hook);
    assert(RegOverridePredefKey(HKEY_CURRENT_USER, NULL) == ERROR_SUCCESS);
    RegCloseKey(root);
    assert(RegDeleteTreeW(HKEY_CURRENT_USER, path) == ERROR_SUCCESS);
}

static void CheckTaskbarReadings(HINSTANCE instance) {
    HWND band = CreateWindowW(L"STATIC", L"", WS_POPUP, 0, 0, 512, 48, NULL, NULL, instance, NULL);
    assert(band);
    HDC screen = GetDC(band), dc = CreateCompatibleDC(screen);
    HBITMAP bitmap = CreateCompatibleBitmap(screen, 512, 48);
    HGDIOBJ old = SelectObject(dc, bitmap);
    g_config.showNet = g_config.showGPU = g_config.showDisk = g_config.showRAM = false;
    g_config.showCPUTemp = g_config.showGPUTemp = g_config.showBattery = g_config.showUptime = false;
    g_config.showCPU = true;
    g_config.themeMode = THEME_CUSTOM;
    g_config.transparentBg = g_config.autoContrast = false;
    g_config.colValue = RGB(1, 192, 132);
    UpdateThemeColors();
    assert(g_theme.value == g_config.colValue && g_theme.label == g_config.colLabel);
    RenderOverlay(band, dc);
    assert(g_curWidth >= 40 && g_curWidth <= 512 && GetPixel(dc, 0, 0) == g_config.colBackground);
    int top = 48, bottom = -1;
    for (int y = 0; y < 48; ++y) {
        for (int x = 0; x < g_curWidth; ++x) {
            if (GetPixel(dc, x, y) == g_config.colBackground) continue;
            if (top == 48) top = y;
            bottom = y;
            break;
        }
    }
    assert(top < bottom && abs(top + bottom - 47) <= 4);
    g_config.transparentBg = true;
    g_config.showGPU = true;
    RenderOverlay(band, dc);
    assert(GetPixel(dc, 0, 0) == g_transparentKey);
    SystemMetrics saved = g_metrics;
    g_config.showNet = g_config.showBattery = true;
    RenderOverlay(band, dc);
    int width = g_curWidth;
    g_metrics.hasBattery = g_metrics.batteryCharging = true;
    g_metrics.batteryPercent = g_metrics.cpuUsage = 100;
    g_metrics.uploadSpeed = 12000000;
    RenderOverlay(band, dc);
    assert(g_curWidth == width);
    g_metrics = saved;
    g_config.transparentBg = false;
    g_config.colBackground = g_config.colLabel = RGB(1,1,1);
    g_config.autoContrast = true;
    for (auto mode : {THEME_LIGHT, THEME_DARK, THEME_CUSTOM}) {
        g_config.themeMode = mode;
        UpdateThemeColors();
        assert(g_theme.background != g_transparentKey);
        for (COLORREF text : {g_theme.label, g_theme.value, g_theme.upload, g_theme.download}) {
            double ratio = (ui::Luminance(text) + .05) / (ui::Luminance(g_theme.background) + .05);
            assert(ratio >= 4.5 || ratio <= 1 / 4.5);
        }
    }
    SelectObject(dc, old);
    DeleteObject(bitmap);
    DeleteDC(dc);
    ReleaseDC(band, screen);
    DestroyWindow(band);
}

static RECT ChildRect(HWND window, int id) {
    RECT rectangle;
    assert(GetWindowRect(GetDlgItem(window, id), &rectangle));
    MapWindowPoints(NULL, window, reinterpret_cast<LPPOINT>(&rectangle), 2);
    return rectangle;
}

static void CheckSettingsPages(HWND window, UINT dpi) {
    RECT client;
    GetClientRect(window, &client);
    for (const wchar_t* title : {L"Metrics", L"Position", L"Text", L"Colors", L"System", L"Temperatures"}) {
        HWND page = FindWindowExW(window, NULL, L"BUTTON", title);
        assert(page);
        SendMessageW(page, BM_CLICK, 0, 0);
        assert(SendMessageW(page, BM_GETCHECK, 0, 0) == BST_CHECKED);
        int checkedPages = 0;
        for (HWND child = GetWindow(window, GW_CHILD); child; child = GetWindow(child, GW_HWNDNEXT)) {
            if (!IsWindowVisible(child)) continue;
            if ((GetWindowLongPtrW(child, GWL_STYLE) & BS_TYPEMASK) == BS_AUTORADIOBUTTON &&
                SendMessageW(child, BM_GETCHECK, 0, 0) == BST_CHECKED) ++checkedPages;
            RECT bounds = ChildRect(window, GetDlgCtrlID(child));
            assert(bounds.left >= 0 && bounds.top >= 0 && bounds.right <= client.right && bounds.bottom <= client.bottom);
            for (HWND next = GetWindow(child, GW_HWNDNEXT); next; next = GetWindow(next, GW_HWNDNEXT)) {
                if (!IsWindowVisible(next)) continue;
                RECT other = ChildRect(window, GetDlgCtrlID(next)), overlap;
                assert(!IntersectRect(&overlap, &bounds, &other));
            }
        }
        assert(checkedPages == 1);
        if (IsWindowVisible(GetDlgItem(window, IDC_CHK_NET))) {
            RECT box = ChildRect(window, IDC_CHK_NET);
            assert(box.bottom - box.top >= MulDiv(32, dpi, 96));
            UINT before = IsDlgButtonChecked(window, IDC_CHK_NET);
            SendDlgItemMessageW(window, IDC_CHK_NET, BM_CLICK, 0, 0);
            assert(IsDlgButtonChecked(window, IDC_CHK_NET) != before);
            CheckDlgButton(window, IDC_CHK_NET, before);
        }
    }
}

static void CheckTemperatureLayout(HWND window, UINT dpi) {
    RECT client;
    GetClientRect(window, &client);
    RECT note = ChildRect(window, 1118), notices = ChildRect(window, 1123);
    RECT status = ChildRect(window, 1126), checkbox = ChildRect(window, IDC_CHK_HARDWARE_SENSORS);
    RECT elevate = ChildRect(window, 1128), use = ChildRect(window, 1127);
    assert(note.bottom <= notices.top && notices.bottom < status.top);
    assert(status.bottom < checkbox.top && checkbox.bottom < elevate.top);
    assert(elevate.right < use.left && elevate.top == use.top && elevate.bottom == use.bottom);
    if (use.bottom > client.bottom - MulDiv(80, dpi, 96))
        std::fprintf(stderr, "DPI layout failure: dpi=%u client=%ld use=%ld\n", dpi, client.bottom, use.bottom);
    assert(use.bottom <= client.bottom - MulDiv(80, dpi, 96)); // Clear the footer divider plus a gap.
    for (int id : {1123, 1125, 1127, 1128}) {
        HWND button = GetDlgItem(window, id);
        assert(GetWindowLongPtrW(button, GWL_STYLE) & WS_TABSTOP);
        wchar_t label[128];
        GetWindowTextW(button, label, _countof(label));
        HDC dc = GetDC(button);
        HGDIOBJ old = SelectObject(dc, reinterpret_cast<HFONT>(SendMessageW(button, WM_GETFONT, 0, 0)));
        SIZE size;
        assert(GetTextExtentPoint32W(dc, label, static_cast<int>(wcslen(label)), &size));
        RECT rectangle = ChildRect(window, id);
        assert(size.cx + MulDiv(12, dpi, 96) < rectangle.right - rectangle.left);
        SelectObject(dc, old);
        ReleaseDC(button, dc);
    }
    for (int id : {1118, 1126}) {
        HWND label = GetDlgItem(window, id);
        wchar_t text[512];
        GetWindowTextW(label, text, _countof(text));
        RECT rectangle;
        GetClientRect(label, &rectangle);
        int height = rectangle.bottom;
        HDC dc = GetDC(label);
        HGDIOBJ old = SelectObject(dc, reinterpret_cast<HFONT>(SendMessageW(label, WM_GETFONT, 0, 0)));
        DrawTextW(dc, text, -1, &rectangle, DT_CALCRECT | DT_WORDBREAK | DT_NOPREFIX);
        assert(rectangle.bottom <= height);
        SelectObject(dc, old);
        ReleaseDC(label, dc);
    }
}

int main(int argc, char** argv) {
    SetProcessDPIAware(); // Match the app: compare physical pixels, not virtualized window rectangles.
    SetDefaults();
    int nativeGpuReads = 0;
    sampling::g_config = g_config;
    sampling::g_config.useLibreHardware = false;
    sampling::g_nvmlInitialized = true;
    sampling::g_nvmlDevice = &nativeGpuReads;
    sampling::g_nvmlDeviceGetTemperature = [](void* device, int, unsigned int* temperature) {
        ++*static_cast<int*>(device);
        *temperature = 75;
        return 0;
    };
    sampling::UpdateGPUTemp();
    assert(nativeGpuReads == 0 && sampling::g_metrics.gpuTempEstimated);
    sampling::g_nvmlDeviceGetTemperature = nullptr;
    sampling::g_nvmlInitialized = false;
    sampling::g_nvmlDevice = nullptr;
    CheckForUpdates();
    assert(updateResources == 0); // Elevated sessions must never execute a writable temporary script.
    updaterElevated = false;
    CheckForUpdates();
    assert(updateResources == 1);
    // The EXE must contain and execute the real library, not a downloader/stub.
    HRESULT com = CoInitializeEx(NULL, COINIT_MULTITHREADED);
    assert(SUCCEEDED(com));
    assert(CheckEmbeddedSensorBridge());
    HardwareSensorStatus real = ReadHardwareTemperatures();
    assert(real.checked && real.running && SUCCEEDED(real.error));
    if (real.gpuSource == L"Intel GT cores") assert(real.driverGpuSupported && real.driverInstalled);
    bool requireCpu = argc == 2 && strcmp(argv[1], "--require-direct-cpu") == 0;
    bool requireGpu = argc == 2 && strcmp(argv[1], "--require-direct-gpu") == 0;
    if (requireCpu || requireGpu) {
        std::wprintf(L"CPU %.1f C (%ls)\n", real.temperatures.cpu, real.cpuSource.c_str());
        std::wprintf(L"GPU %.1f C (%ls)\n", real.temperatures.gpu, real.gpuSource.c_str());
        CloseHardwareSensors();
        CoUninitialize();
        return (!requireCpu || (real.directCpu && real.temperatures.cpu > 0)) &&
               (!requireGpu || (real.directGpu && real.temperatures.gpu > 0)) ? 0 : 1;
    }
    assert(!real.noticesPath.empty() && GetFileAttributesW(real.noticesPath.c_str()) != INVALID_FILE_ATTRIBUTES);
    std::wstring cache = real.noticesPath.substr(0, real.noticesPath.find_last_of(L'\\'));
    HANDLE rename = CreateFileW(cache.c_str(), DELETE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                NULL, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, NULL);
    assert(rename == INVALID_HANDLE_VALUE && GetLastError() == ERROR_SHARING_VIOLATION);
    HANDLE overwrite = CreateFileW((cache + L"\\TaskbarMonitor.Sensors.dll").c_str(), GENERIC_WRITE,
                                   FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, 0, NULL);
    assert(overwrite == INVALID_HANDLE_VALUE && GetLastError() == ERROR_SHARING_VIOLATION);

    GpuUsage gpu;
    assert(gpu.Usage() == -1);
    gpu.Add(L"pid_1_luid_0x0_0x1_phys_0_eng_0_engtype_3D", 30);
    gpu.Add(L"pid_2_luid_0x0_0x1_phys_0_eng_0_engtype_3D#1", 25);
    gpu.Add(L"pid_3_luid_0x0_0x1_phys_0_eng_1_engtype_Copy", 50);
    gpu.Add(L"pid_4_luid_0x0_0x2_phys_0_eng_0_engtype_3D", 40);
    gpu.Add(L"invalid", 99);
    gpu.Add(L"pid_5_luid_0x0_0x1_phys_0_eng_0_engtype_3D", std::numeric_limits<double>::quiet_NaN());
    assert(gpu.Usage() == 55);
    gpu.Add(L"pid_6_luid_0x0_0x1_phys_0_eng_0_engtype_3D", 80);
    assert(gpu.Usage() == 100);

    SetDefaults();
    assert(!g_config.useLibreHardware && !g_config.temperatureChoiceMade);
    g_config.useLibreHardware = g_config.temperatureChoiceMade = true;
    assert(SaveConfig() && warnings == 0);
    int expectedWrites = writes;
    createError = ERROR_ACCESS_DENIED;
    assert(!SaveConfig() && writes == 0 && warnings == 1);
    createError = ERROR_SUCCESS;
    failedValue = L"FontFamily";
    assert(!SaveConfig() && writes == expectedWrites && warnings == 2);
    failedValue = nullptr;
    warnings = 0;

    g_config.showCPUTemp = g_config.showGPUTemp = false;
    HDESK original = GetThreadDesktop(GetCurrentThreadId());
    wchar_t desktopName[64];
    swprintf(desktopName, _countof(desktopName), L"MetricsCheck-%lu", GetCurrentProcessId());
    HDESK desktop = CreateDesktopW(desktopName, NULL, NULL, 0, GENERIC_ALL, NULL);
    assert(desktop && SetThreadDesktop(desktop));
    MonitorConfig testConfig = g_config;
    CheckFirstRunDialogs();
    CheckTaskbarReadings(GetModuleHandleW(NULL));
    g_config = testConfig;
    UpdateThemeColors();
    WNDCLASSW wc = {};
    wc.lpfnWndProc = HostProc;
    wc.hInstance = GetModuleHandleW(NULL);
    wc.lpszClassName = L"MetricsCheckHost";
    assert(RegisterClassW(&wc));
    HWND host = CreateWindowW(wc.lpszClassName, L"", 0, 0, 0, 1, 1, NULL, NULL, wc.hInstance, NULL);
    assert(host);
    assert(ui::ShowTrayMenu(host, {40, 300}, THEME_DARK, false) == ID_TRAY_SETTINGS);
    assert(ui::ShowTrayMenu(host, {40, 300}, THEME_LIGHT, true) == ID_TRAY_TASKMGR);
    assert(ui::ShowTrayMenu(host, {40, 300}, THEME_AUTO, false) == 0 && trayMenus == 3);
    assert(InitMetrics(host) && InitMetrics(host));
    OpenSettingsWindow(wc.hInstance, host);
    assert(g_hSettingsWnd);
    HWND metrics = FindWindowExW(g_hSettingsWnd, NULL, L"BUTTON", L"Metrics");
    HWND position = FindWindowExW(g_hSettingsWnd, NULL, L"BUTTON", L"Position");
    assert(metrics && position);
    SetFocus(metrics);
    MSG key = {metrics, WM_KEYDOWN, VK_DOWN};
    assert(IsDialogMessageW(g_hSettingsWnd, &key));
    assert(GetFocus() == position && IsWindowVisible(GetDlgItem(g_hSettingsWnd, IDC_EDIT_OFFSETX)));
    assert(GetNextDlgTabItem(g_hSettingsWnd, position, FALSE) == GetDlgItem(g_hSettingsWnd, IDC_COMBO_ALIGN));
    Click(FindWindowExW(g_hSettingsWnd, NULL, L"BUTTON", L"Temperatures"));
    HWND refresh = FindWindowExW(g_hSettingsWnd, NULL, L"BUTTON", L"Refresh sensors");
    HWND use = FindWindowExW(g_hSettingsWnd, NULL, L"BUTTON", L"Use detected readings");
    assert(refresh && use && IsWindowVisible(refresh));
    assert(!FindWindowExW(g_hSettingsWnd, NULL, L"BUTTON", L"Download LibreHardwareMonitor"));
    assert(!FindWindowExW(g_hSettingsWnd, NULL, L"EDIT", L"8085"));
    RECT client;
    GetClientRect(g_hSettingsWnd, &client);
    for (HWND child = GetWindow(g_hSettingsWnd, GW_CHILD); child; child = GetWindow(child, GW_HWNDNEXT)) {
        if (!IsWindowVisible(child)) continue;
        RECT bounds; GetWindowRect(child, &bounds);
        MapWindowPoints(NULL, g_hSettingsWnd, reinterpret_cast<POINT*>(&bounds), 2);
        assert(bounds.left >= 0 && bounds.top >= 0 && bounds.right <= client.right && bounds.bottom <= client.bottom);
    }
    ULONGLONG start = GetTickCount64();
    Click(refresh);
    assert(GetTickCount64() - start < 100);
    WaitFor([&] { return GetHardwareSensorStatus().checked; });
    assert(GetHardwareSensorStatus().temperatures.cpu == 61.5 && !g_config.showCPUTemp);
    WaitFor([&] { return IsWindowEnabled(use); });
    failedValue = L"FontFamily";
    Click(use);
    assert(warnings == 1 && !g_config.showCPUTemp && IsWindow(g_hSettingsWnd));
    Click(FindWindowExW(g_hSettingsWnd, NULL, L"BUTTON", L"Save and close"));
    assert(warnings == 2 && IsWindow(g_hSettingsWnd));
    failedValue = nullptr;
    Click(use);
    assert(g_config.useLibreHardware && savedHardware == 1 && savedTemperatureMode == 1 && g_config.showCPUTemp && g_config.showGPUTemp);
    WaitFor([&] { return GetLatestMetrics().cpuTemp == 61.5; });
    assert(!GetLatestMetrics().cpuTempEstimated && !GetLatestMetrics().gpuTempEstimated);
    ShowTemperatureSettings();
    for (UINT dpi : {96u, 120u, 144u, 192u, 240u}) {
        RECT suggested, client;
        assert(GetWindowRect(g_hSettingsWnd, &suggested) && GetClientRect(g_hSettingsWnd, &client));
        int frameWidth = suggested.right - suggested.left - client.right;
        int frameHeight = suggested.bottom - suggested.top - client.bottom;
        suggested.right = suggested.left + MulDiv(760, dpi, 96) + frameWidth;
        suggested.bottom = suggested.top + MulDiv(560, dpi, 96) + frameHeight;
        SendMessageW(g_hSettingsWnd, WM_DPICHANGED, MAKEWPARAM(dpi, dpi), reinterpret_cast<LPARAM>(&suggested));
        CheckSettingsPages(g_hSettingsWnd, dpi);
        CheckTemperatureLayout(g_hSettingsWnd, dpi);
    }
    sensorScenario = 1;
    assert(RequestHardwareSensorRefresh());
    WaitFor([&] { return GetLatestMetrics().cpuTemp == 93; });
    assert(!GetLatestMetrics().cpuTempEstimated); // Never conceal a real high reading.
    RefreshHardwareSensorStatus();
    wchar_t text[512];
    GetDlgItemTextW(g_hSettingsWnd, 1126, text, _countof(text));
    assert(wcsstr(text, L"CPU Package") && wcsstr(text, L"Verify cooling"));
    CheckTemperatureLayout(g_hSettingsWnd, 240);
    sensorScenario = 2;
    assert(RequestHardwareSensorRefresh());
    WaitFor([&] { return GetHardwareSensorStatus().checked && GetHardwareSensorStatus().temperatures.cpu < 0 && GetLatestMetrics().cpuTempEstimated; });
    assert(GetLatestMetrics().cpuTemp == 70); // 50% load, without blending in the stale measured 93 C.
    RefreshHardwareSensorStatus();
    GetDlgItemTextW(g_hSettingsWnd, 1126, text, _countof(text));
    assert(wcsstr(text, L"N/A") && wcsstr(text, L"sensor unavailable"));
    HWND elevate = GetDlgItem(g_hSettingsWnd, 1128);
    assert(IsWindowEnabled(elevate) == !IsProcessElevated());
    if (!IsProcessElevated()) {
        int previousWarnings = warnings;
        failedValue = L"UseLibreHardware";
        Click(elevate);
        assert(warnings == previousWarnings + 1 && elevationRequests == 0 && IsWindow(g_hSettingsWnd));
        failedValue = nullptr;
        Click(elevate);
        WaitFor([&] { return elevationRequests == 1; });
        assert(!driverInstallRequested && IsWindow(g_hSettingsWnd));
    }
    sensorScenario = 3;
    assert(RequestHardwareSensorRefresh());
    WaitFor([&] { return GetLatestMetrics().cpuTemp == 81.4; });
    assert(!GetLatestMetrics().cpuTempEstimated && !GetLatestMetrics().gpuTempEstimated);
    RefreshHardwareSensorStatus();
    GetDlgItemTextW(g_hSettingsWnd, 1126, text, _countof(text));
    assert(wcsstr(text, L"Acer NitroSense telemetry") && wcsstr(text, L"NitroSense telemetry covers sensors"));
    sensorScenario = 4;
    assert(RequestHardwareSensorRefresh());
    WaitFor([&] { return GetHardwareSensorStatus().directCpuSupported; });
    RefreshHardwareSensorStatus();
    GetWindowTextW(elevate, text, _countof(text));
    assert(IsWindowEnabled(elevate) && wcscmp(text, L"Install sensor driver") == 0);
    CheckTemperatureLayout(g_hSettingsWnd, 240);
    int previousRequests = elevationRequests;
    Click(elevate);
    WaitFor([&] { return elevationRequests == previousRequests + 1; });
    assert(driverInstallRequested);
    for (int i = 0; i < 32; ++i) assert(RequestHardwareSensorRefresh());
    WaitFor([&] { return GetHardwareSensorStatus().checked; });
    assert(samples > 0);
    CheckDlgButton(g_hSettingsWnd, IDC_CHK_HARDWARE_SENSORS, BST_UNCHECKED);
    Click(GetDlgItem(g_hSettingsWnd, IDC_BTN_APPLY));
    WaitFor([&] { return GetLatestMetrics().cpuTempEstimated && GetLatestMetrics().gpuTempEstimated; });
    RefreshHardwareSensorStatus();
    assert(!GetHardwareSensorStatus().checked && !RequestHardwareSensorRefresh());
    assert(!IsWindowEnabled(refresh) && !IsWindowEnabled(elevate));
    assert(savedTemperatureMode == 0 && savedHardware == 0);
    sensorScenario = 0;
    CheckDlgButton(g_hSettingsWnd, IDC_CHK_HARDWARE_SENSORS, BST_CHECKED);
    Click(GetDlgItem(g_hSettingsWnd, IDC_BTN_APPLY));
    WaitFor([&] { return GetLatestMetrics().cpuTemp == 61.5 && !GetLatestMetrics().gpuTempEstimated; });
    assert(savedTemperatureMode == 1 && GetLatestMetrics().gpuTemp == 53);
    CloseSettingsWindow();
    CleanupMetrics(); CleanupMetrics();
    assert(!RequestHardwareSensorRefresh());
    DestroyWindow(host);
    assert(SetThreadDesktop(original));
    CloseDesktop(desktop);
    CloseHardwareSensors();
    CoUninitialize();
}
