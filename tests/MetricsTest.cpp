#include "Config.h"
#include "Activity.h"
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
static DWORD savedRows = 99;
static bool saveToTestHive;
static std::wstring testExePath, savedRunCommand;
static DWORD TestModuleFileName(HMODULE module, LPWSTR path, DWORD capacity) {
    if (testExePath.empty()) return GetModuleFileNameW(module, path, capacity);
    return GetFullPathNameW(testExePath.c_str(), capacity, path, nullptr);
}
static LONG FakeCreateKey(HKEY, LPCWSTR, DWORD, LPWSTR, DWORD, REGSAM, LPSECURITY_ATTRIBUTES, PHKEY key, LPDWORD) {
    writes = 0;
    if (createError == ERROR_SUCCESS) *key = reinterpret_cast<HKEY>(1);
    return createError;
}
static LONG FakeSetValue(HKEY, LPCWSTR name, DWORD, DWORD type, const BYTE* data, DWORD size) {
    ++writes;
    if (saveToTestHive) return RegSetKeyValueW(HKEY_CURRENT_USER,CONFIG_REGISTRY_KEY,name,type,data,size);
    if (type == REG_SZ && wcscmp(name, L"TaskbarMonitor") == 0) {
        savedRunCommand.assign(reinterpret_cast<const wchar_t*>(data), size / sizeof(wchar_t) - 1);
        return ERROR_ACCESS_DENIED;
    }
    if (type == REG_DWORD && wcscmp(name, L"UseLibreHardware") == 0) std::memcpy(&savedHardware, data, sizeof(savedHardware));
    if (type == REG_DWORD && wcscmp(name, L"TemperatureMode") == 0) std::memcpy(&savedTemperatureMode, data, sizeof(savedTemperatureMode));
    if (type == REG_DWORD && wcscmp(name, L"RowMode") == 0) std::memcpy(&savedRows, data, sizeof(savedRows));
    return failedValue && wcscmp(name, failedValue) == 0 ? ERROR_ACCESS_DENIED : ERROR_SUCCESS;
}
static LONG FakeCloseKey(HKEY key) { return key == reinterpret_cast<HKEY>(1) ? ERROR_SUCCESS : RegCloseKey(key); }
static int FakeMessageBox(HWND, LPCWSTR, LPCWSTR, UINT) { ++warnings; return IDOK; }
#define RegCreateKeyExW FakeCreateKey
#define RegSetValueExW FakeSetValue
#define RegCloseKey FakeCloseKey
#define MessageBoxW FakeMessageBox
#define GetModuleFileNameW TestModuleFileName
#include "../src/Config.cpp"
#undef GetModuleFileNameW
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
static MIB_IF_TABLE2 adapterTable{};
static int fullReads, adapterReads;
static bool failAdapter;
static int queryReads;
static PDH_STATUS CountQuery(PDH_HQUERY query) {
    ++queryReads;
    return PdhCollectQueryData(query);
}
static DWORD TestTable(PMIB_IF_TABLE2* table, bool counters) {
    if (!adapterTable.NumEntries) return GetIfTable2(table);
    if (counters) ++fullReads;
    adapterTable.Table[0].InOctets = counters ? 456 : 0;
    *table = &adapterTable;
    return NO_ERROR;
}
static DWORD TestEntry(PMIB_IF_ROW2 row) {
    if (!adapterTable.NumEntries) return GetIfEntry2(row);
    ++adapterReads;
    assert(row->InterfaceLuid.Value == 123);
    if (failAdapter) return ERROR_NOT_FOUND;
    *row = adapterTable.Table[0];
    row->InOctets = 789;
    return NO_ERROR;
}
#define PdhCollectQueryData CountQuery
#define GetIfTable2Ex(level, table) TestTable(table, (level) == MibIfTableNormal)
#define GetIfTable2(table) TestTable(table, true)
#define GetIfEntry2 TestEntry
#define FreeMibTable(table) do { if ((void*)(table) != &adapterTable) FreeMibTable(table); } while (false)
#define GetSystemTimes FakeSystemTimes
#define ReadHardwareTemperatures FakeHardwareRead
#define CloseHardwareSensors FakeHardwareClose
#include "../src/Metrics.cpp"
#undef GetSystemTimes
#undef FreeMibTable
#undef GetIfEntry2
#undef GetIfTable2
#undef GetIfTable2Ex
#undef PdhCollectQueryData
#undef ReadHardwareTemperatures
#undef CloseHardwareSensors

static NOTIFYICONDATAW notification{};
static BOOL CaptureNotification(DWORD action, NOTIFYICONDATAW* data) {
    assert(action == NIM_MODIFY && data->uFlags == NIF_INFO);
    notification = *data;
    return TRUE;
}
#define Shell_NotifyIconW CaptureNotification
#include "../src/Activity.cpp"
#undef Shell_NotifyIconW
#include "../src/Renderer.cpp"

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
int g_availableLength = -1;
TaskbarEdge g_taskbarEdge = TaskbarEdge::Bottom;
void SyncWithTaskbar(HWND) {}
static LRESULT CALLBACK HostProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    static HMENU liveMenu;
    if (message == WM_ENTERIDLE && wParam == MSGF_MENU && liveMenu) {
        RECT header, settings;
        assert(GetMenuItemRect(nullptr, liveMenu, 0, &header));
        assert(GetMenuItemRect(nullptr, liveMenu, 1, &settings));
        assert(header.bottom <= settings.top && header.bottom-header.top > 4*(settings.bottom-settings.top));
        sampling::g_sampleConfig = g_config;
        sampling::g_sampleTime += 1000;
        ReceiveActivity({});
        assert(IsWindowVisible((HWND)lParam) && dashboardSampling);
        liveMenu = nullptr;
        PostMessageW(window, WM_KEYDOWN, VK_ESCAPE, 0);
        return 0;
    }
    if (message == WM_INITMENUPOPUP) {
        HMENU menu = reinterpret_cast<HMENU>(wParam);
        if (GetMenuItemID(menu, 1) == ID_TRAY_SETTINGS) {
            assert(GetMenuDefaultItem(menu, FALSE, 0) == ID_TRAY_SETTINGS);
            MENUITEMINFOW header{sizeof(header)};
            header.fMask = MIIM_FTYPE;
            assert(GetMenuItemInfoW(menu, 0, TRUE, &header));
            assert((header.fType & MFT_OWNERDRAW) && (header.fType & MFT_SEPARATOR));
            assert(dashboardSampling);
            assert(!FindWindowW(L"TaskbarMonitorDashboard", nullptr));
            for (UINT id : {ID_TRAY_SETTINGS, ID_TRAY_PROFILES, ID_TRAY_TASKMGR, ID_TRAY_REFRESH, ID_TRAY_CLICKTHROUGH, ID_TRAY_EXIT}) {
                wchar_t name[64];
                assert(GetMenuStringW(menu, id, name, _countof(name), MF_BYCOMMAND) > 0);
                assert(bool(GetMenuState(menu, id, MF_BYCOMMAND) & MF_CHECKED) == (id == ID_TRAY_CLICKTHROUGH && trayMenus == 1));
            }
            for (int i = 0; i < 3; ++i) {
                wchar_t name[64];
                assert(GetMenuStringW(menu, ID_TRAY_PROFILE_BASE + i, name, _countof(name), MF_BYCOMMAND) > 0);
                assert(wcscmp(name, g_config.profileNames[i]) == 0);
            }
            if (trayMenus == 0) {
                PostMessageW(window, WM_KEYDOWN, VK_DOWN, 0);
                PostMessageW(window, WM_KEYDOWN, VK_RETURN, 0);
            } else if (trayMenus == 1) PostMessageW(window, WM_CHAR, 't', 0);
            else if (trayMenus == 2) liveMenu = menu;
            else PostMessageW(window, WM_KEYDOWN, VK_ESCAPE, 0);
            ++trayMenus;
        }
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
        while (PeekMessageW(&message, NULL, 0, 0, PM_REMOVE)) {
            TranslateMessage(&message);
            DispatchMessageW(&message);
            // Draining the queue can span an entire tile animation.
            if (ready()) return;
        }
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
    testExePath = L"C:\\" + std::wstring(245, L'a') + L"\\" + std::wstring(245, L'b') + L"\\TaskbarMonitor-long.exe";
    assert(testExePath.size() > 505 && testExePath.size() < 519);
    assert(!SetAutostart(true)); // Simulate a denied write after capturing the command.
    assert(savedRunCommand == L"\"" + testExePath + L"\" --autostart");
    savedRunCommand.clear();
    testExePath.resize(519, L'x');
    assert(!SetAutostart(true) && savedRunCommand.empty());
    testExePath.clear();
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
    assert(SaveConfig() && savedRows == 0);
    const int oldLimits[] = {88, 95, 75, 70};
    assert(RegSetKeyValueW(HKEY_CURRENT_USER, CONFIG_REGISTRY_KEY, L"AlertLimits", REG_BINARY, oldLimits, sizeof(oldLimits)) == ERROR_SUCCESS);
    LoadConfig();
    for (const auto& limits : g_config.profileAlerts) assert(limits == g_config.alerts && limits[Alert::Cpu] == 88);
    auto limits = g_config.profileAlerts;
    limits[1][Alert::Ram] = 85;
    limits[2][Alert::Battery] = 110;
    assert(RegSetKeyValueW(HKEY_CURRENT_USER, CONFIG_REGISTRY_KEY, L"ProfileAlertsV1", REG_BINARY, &limits, sizeof(limits)) == ERROR_SUCCESS);
    LoadConfig();
    assert(g_config.profileAlerts[1][Alert::Ram] == 85 && g_config.profileAlerts[2][Alert::Battery] == 0);
    assert(RegDeleteKeyValueW(HKEY_CURRENT_USER, CONFIG_REGISTRY_KEY, L"ProfileAlertsV1") == ERROR_SUCCESS);
    assert(RegDeleteKeyValueW(HKEY_CURRENT_USER, CONFIG_REGISTRY_KEY, L"AlertLimits") == ERROR_SUCCESS);
    DWORD groups[] = {4, 0, 1, 2, 3, 5, 6, 7, 8};
    assert(RegSetKeyValueW(HKEY_CURRENT_USER, CONFIG_REGISTRY_KEY, L"ReadingOrder", REG_BINARY, groups, sizeof(groups)) == ERROR_SUCCESS);
    LoadConfig();
    assert(ValidOrder(g_config.order) && g_config.order[0] == Series::Battery && g_config.order[2] == Series::Download);
    std::array<DWORD,12> layout{};
    std::copy_n(defaultOrder.begin(), layout.size(), layout.begin());
    std::swap(layout[3], layout[10]);
    assert(RegSetKeyValueW(HKEY_CURRENT_USER, CONFIG_REGISTRY_KEY, L"ReadingOrderV2", REG_BINARY, &layout, sizeof(layout)) == ERROR_SUCCESS);
    LoadConfig();
    assert(std::equal(layout.begin(),layout.end(),g_config.order.begin()) && ValidOrder(g_config.order));
    layout[1] = layout[0];
    assert(RegSetKeyValueW(HKEY_CURRENT_USER, CONFIG_REGISTRY_KEY, L"ReadingOrderV2", REG_BINARY, &layout, sizeof(layout)) == ERROR_SUCCESS);
    LoadConfig();
    assert(g_config.order == defaultOrder);
    for (DWORD rows : {1u, 2u, 99u}) {
        assert(RegSetKeyValueW(HKEY_CURRENT_USER, CONFIG_REGISTRY_KEY, L"RowMode", REG_DWORD, &rows, sizeof(rows)) == ERROR_SUCCESS);
        LoadConfig();
        assert(SaveConfig() && savedRows == (rows > 2 ? 0 : rows));
    }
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
    g_config.selection = Series::all & ~Series::bit(Series::Download);
    g_config.historyMinutes = 15;
    g_config.appearance.mode = Rotating;
    g_config.visuals.favorites = Series::bit(Series::CpuClock);
    g_config.visuals.opacity = 65;
    auto& automation = g_config.automation;
    automation.adaptive = 1;
    automation.profiles = {0,1,2,-1,-1};
    wcscpy_s(automation.appNames[1],L"editor.exe; render.exe");
    assert(automation.Valid());
    assert(automation.Profile(L"EDITOR.EXE",true,false,0)==1);
    assert(automation.Profile(L"game.exe",true,false,0)==0);
    assert(automation.Profile(L"",false,false,0)==2 && automation.Profile(L"",false,false,1)==1);
    assert(automation.Rate(1000,true,false,false)==500 && automation.Rate(1000,false,true,false)==5000);
    assert(automation.Rate(1000,true,true,true)==10000);
    automation.adaptive=0;
    assert(automation.Rate(750,true,false,true)==750);
    g_config.visuals.scale[0].enabled = 1;
    auto& scale = g_config.visuals.scale[0];
    assert(scale.At(49.9) == scale.colors[0] && scale.At(50) == scale.colors[1] && scale.At(75) == scale.colors[2] && scale.At(90) == scale.colors[3]);
    g_config.appearance.reading[Series::Ram].color = RGB(200,20,50);
    wcscpy_s(g_config.appearance.reading[Series::Ram].label,L"Physical");
    g_config.rules.sustain = 20;
    g_config.rules.critical[Alert::Cpu] = 98;
    g_config.profiles[1].selection = g_config.selection;
    std::swap(g_config.order[1],g_config.order[27]);
    ThemeLibrary library = {{L"Blue \u2606",{RGB(10,32,144),1,2,3,4,0xffffff}}};
    COLORREF parsed;
    assert(ParseHex(L"0A2090",parsed) && parsed == library[0].colors[0]);
    assert(!ParseHex(L"#-00001",parsed) && !ParseHex(L"112233A",parsed) && !ParseHex(L" #000000",parsed));
    assert(!ValidThemeName(library,L"Sakura") && !ValidThemeName(library,L"blue \u2606"));
    auto file = L"palette-" + std::to_wstring(GetCurrentProcessId()) + L".tbmtheme";
    assert(WriteThemeFile(file.c_str(),library.front()));
    CustomTheme imported;
    assert(ReadThemeFile(file.c_str(),imported) && imported == library.front());
    FILE* invalid = _wfopen(file.c_str(),L"wb");
    assert(invalid);
    fputs("TaskbarMonitor Theme 1\r\n#FFFFFF broken",invalid);
    fclose(invalid);
    assert(!ReadThemeFile(file.c_str(),imported) && imported == library.front());
    assert(DeleteFileW(file.c_str()));
    saveToTestHive = true;
    assert(SaveConfig(nullptr,EncodeThemes(library).c_str()));
    assert(LoadThemes() == library);
    saveToTestHive = false;
    LoadConfig();
    assert(g_config.historyMinutes == 15 && g_config.appearance.mode == Rotating && g_config.order[1] == Series::Health);
    assert(g_config.visuals.opacity == 65 && g_config.visuals.favorites == Series::bit(Series::CpuClock));
    assert(g_config.automation.Profile(L"render.exe",false,false,0)==1);
    MonitorConfig styleCopy;
    SetDefaults(styleCopy);
    auto presetFile = file+L".tbmstyle";
    assert(WriteAppearanceFile(presetFile.c_str(),g_config) && ReadAppearanceFile(presetFile.c_str(),styleCopy));
    assert(styleCopy.visuals == g_config.visuals && styleCopy.appearance.mode == Rotating && styleCopy.historyMinutes == 1);
    assert(!wcscmp(styleCopy.appearance.reading[Series::Ram].label,L"Physical"));
    assert(DeleteFileW(presetFile.c_str()));
    assert(g_config.selection == (Series::all & ~Series::bit(Series::Download)) && g_config.profiles[1].selection == g_config.selection);
    assert(g_config.appearance.reading[Series::Ram].color == RGB(200,20,50));
    assert(!wcscmp(g_config.appearance.reading[Series::Ram].label,L"Physical"));
    assert(g_config.rules.sustain == 20 && g_config.rules.critical[0] == 98);
    SetDefaults();
    UnhookWindowsHookEx(hook);
    assert(RegOverridePredefKey(HKEY_CURRENT_USER, NULL) == ERROR_SUCCESS);
    RegCloseKey(root);
    assert(RegDeleteTreeW(HKEY_CURRENT_USER, path) == ERROR_SUCCESS);
}

static void CheckTaskbarReadings(HINSTANCE instance) {
    HWND band = CreateWindowW(L"STATIC", L"", WS_POPUP, 0, 0, 512, 48, NULL, NULL, instance, NULL);
    assert(band);
    HDC screen = GetDC(band), dc = CreateCompatibleDC(screen);
    HBITMAP bitmap = CreateCompatibleBitmap(screen, 512, 1200);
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
    const auto originalMetrics = g_metrics;
    g_config.alerts[0] = 90;
    sampling::g_snapshot.cpuUsage = 95;
    sampling::g_sampleConfig = g_config;
    sampling::g_sampleTime = 1000;
    ReceiveActivity({});
    assert(wcsstr(notification.szInfo, L"CPU usage: 95% (limit 90%)"));
    MuteNotifications(3);
    notification = {};
    g_config.rules.critical[0] = 93;
    sampling::g_sampleConfig = g_config;
    sampling::g_sampleTime += 1000;
    ReceiveActivity({});
    assert(!*notification.szInfo && AlertLog().find(L"Critical  CPU usage: 95% (limit 93%) (muted)") != std::wstring::npos);
    MuteNotifications(0);
    g_config.rules.recovery = 1;
    sampling::g_snapshot.cpuUsage = 12;
    sampling::g_sampleTime += 1000;
    ReceiveActivity({});
    assert(wcsstr(notification.szInfo,L"Recovered  CPU usage: 12%"));
    g_config.rules = {};
    g_config.alerts[0] = 0;
    g_metrics = originalMetrics;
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
    // A short taskbar has room for one legible line. CPU and GPU should be side by side.
    MoveWindow(band, 0, 0, 512, 24, FALSE);
    RenderOverlay(band, dc);
    int cpuWidth = g_curWidth;
    g_config.showGPU = true;
    RenderOverlay(band, dc);
    assert(g_curWidth > cpuWidth * 3 / 2);
    const int oneRowWidth = g_curWidth;
    g_availableLength = cpuWidth;
    RenderOverlay(band, dc);
    assert(g_curWidth < oneRowWidth);
    g_config.rowMode = ROW_ONE;
    RenderOverlay(band, dc);
    assert(g_curWidth == oneRowWidth);
    g_availableLength = -1;
    g_config.rowMode = ROW_TWO;
    RenderOverlay(band, dc);
    assert(g_curWidth < oneRowWidth);
    const int liveWidth = g_curWidth;
    MonitorConfig draft = g_config;
    draft.showGPU = false;
    draft.showUptime = true;
    draft.colBackground = RGB(25, 20, 15);
    const RECT preview = {0, 0, 512, 48};
    auto paired = RenderPreview(band, dc, preview, draft);
    assert(paired.rows == 2 && GetPixel(dc, 0, 0) == draft.colBackground);
    draft.rowMode = ROW_ONE;
    auto flat = RenderPreview(band, dc, preview, draft);
    assert(flat.rows == 1 && flat.width > paired.width);
    draft.showCPU = draft.showUptime = false;
    assert(RenderPreview(band, dc, preview, draft).rows == 0);
    assert(g_curWidth == liveWidth && g_theme.background == g_config.colBackground);
    // Three readings: the last tile belongs to the top row, as in Profiles.
    MoveWindow(band, 0, 0, 512, 48, FALSE);
    g_config.showBattery = true;
    g_config.showDividers = false;
    RenderOverlay(band, dc);
    int upper = 0, lower = 0;
    for (int y = 0; y < 48; ++y)
        for (int x = g_curWidth - 30; x < g_curWidth; ++x)
            if (GetPixel(dc, x, y) != g_config.colBackground) ++(y < 24 ? upper : lower);
    assert(upper > 0 && lower == 0);
    g_config.showBattery = false;
    g_config.showDividers = true;
    g_config.showCPU = g_config.showGPU = false;
    RenderOverlay(band, dc);
    assert(GetPixel(dc, 0, 0) == g_transparentKey); // No blank panel when all readings are off.
    g_config.showCPU = true;
    g_config.rowMode = ROW_AUTO;
    MoveWindow(band, 0, 0, 512, 48, FALSE);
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
    const MonitorConfig horizontal = g_config;
    const int oldHeight = g_monitorHeight;
    SetDefaults();
    g_config.rowMode = ROW_ONE;
    g_config.transparentBg = false;
    g_config.themeMode = THEME_DARK;
    UpdateThemeColors();
    const int narrow = MulDiv(48, ui::WindowDpi(band), 96);
    g_taskbarEdge = TaskbarEdge::Left;
    g_curWidth = narrow;
    MoveWindow(band, 0, 0, narrow, 1200, FALSE);
    RenderOverlay(band, dc);
    const int tall = g_monitorHeight;
    assert(tall > narrow * 3 && tall < 1200 && g_curWidth == narrow);
    const RECT sidePreview = {0, 0, narrow, tall};
    auto side = RenderPreview(band, dc, sidePreview, g_config);
    assert(side.width == narrow && side.height == tall && side.rows >= 12);
    int separators = 0;
    for (int y = 0; y < tall; ++y) {
        assert(GetPixel(dc, 0, y) == g_theme.background);
        assert(GetPixel(dc, narrow - 1, y) == g_theme.background);
        if (GetPixel(dc, narrow / 4, y) == g_theme.divider &&
            GetPixel(dc, 3 * narrow / 4, y) == g_theme.divider) ++separators;
    }
    assert(separators == 5);
    // A slightly shorter gap should fit the same readings without covering a button.
    g_availableLength = tall - 12;
    RenderOverlay(band, dc);
    assert(g_monitorHeight <= g_availableLength && g_config.fontSize == 8);
    auto compact = RenderPreview(band, dc, sidePreview, g_config);
    assert(compact.height == g_monitorHeight && compact.rows >= 12);
    g_availableLength = -1;
    g_taskbarEdge = TaskbarEdge::Right;
    g_config.rowMode = ROW_TWO;
    g_config.itemSpacing += 2;
    RenderOverlay(band, dc);
    assert(g_monitorHeight == tall + 10 && g_curWidth == narrow);
    g_config.fontSize = 24;
    auto large = RenderPreview(band, dc, sidePreview, g_config);
    assert(large.width == narrow && large.height >= tall);
    g_config.fontSize = 8;
    g_curWidth = narrow * 3;
    auto wide = RenderPreview(band, dc, sidePreview, g_config);
    assert(wide.rows == 12 && wide.height < tall && wide.width == narrow * 3);
    assert(g_monitorHeight == tall + 10); // Draft previews don't resize the live panel.

    // Drawing the Settings title first can leave GDI's advance for the 37 px
    // value font (11 pt at 250%) one pixel short of the final percent sign.
    ui::Style settings;
    settings.SetDpi(nullptr, 96, 28);
    ui::Text(dc, preview, settings.title, g_theme.value, L"Metrics");
    settings.ClearFonts();
    g_config.showNet = g_config.showCPU = g_config.showGPU = g_config.showDisk = false;
    g_config.showCPUTemp = g_config.showGPUTemp = g_config.showBattery = g_config.showUptime = false;
    g_curWidth = 111; // Cap the value font at 37 px and align each line to the left.
    g_config.offsetY = -g_curWidth;
    g_config.fontSize = 28;
    g_metrics.memUsage = 100;
    g_metrics.memUsedGB = 137.4;
    MoveWindow(band, 0, 0, g_curWidth, 720, FALSE);
    RenderOverlay(band, dc);
    const int edge = MulDiv(4, ui::WindowDpi(band), 96), line = (g_monitorHeight - 2 * edge) / 4;
    // Compare the entire line to an unclipped reference at the original or a fitted size.
    auto matches = [&](int row, const wchar_t* text, int height, COLORREF color) {
        HFONT font = CreateFontW(height, 0, 0, 0, g_config.fontWeight, FALSE, FALSE, FALSE,
            DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY, DEFAULT_PITCH, g_config.fontFamily);
        RECT r = {256, edge + row * line, 512, edge + (row + 1) * line};
        ui::Fill(dc, r, g_theme.background);
        ui::Text(dc, r, font, color, text);
        DeleteObject(font);
        for (int y = r.top; y < r.bottom; ++y)
            for (int x = 0; x < r.right - r.left; ++x)
                if (GetPixel(dc, x + r.left, y) != (x < g_curWidth ? GetPixel(dc, x, y) : g_theme.background)) return false;
        return true;
    };
    auto fittedHeight = [&](int row, const wchar_t* text, COLORREF color) {
        int height = 37;
        while (height > 0 && !matches(row, text, height, color)) --height;
        assert(height > 0);
        return height;
    };
    assert(matches(1, L"100%", 37, g_theme.value));
    assert(fittedHeight(3, L"137.4 GB", g_theme.value) < 37);

    // An oversized band keeps its full viewport and clips the leading content.
    g_metrics.memUsage = 46;
    g_metrics.memUsedGB = 7.4;
    const int reduced = g_monitorHeight - line;
    assert(MoveWindow(band, 0, 0, g_curWidth, reduced, FALSE));
    RenderOverlay(band, dc);
    RECT reference = {256, 0, 256 + g_curWidth, reduced + line};
    assert(RenderPreview(band, dc, reference, g_config).height == reduced + line);
    for (int y = 0; y < reduced; ++y) {
        for (int x = 0; x < g_curWidth; ++x) {
            assert(GetPixel(dc, x, y) == GetPixel(dc, reference.left + x, y));
        }
    }
    assert(ScrollOverlay(120));
    assert(!ScrollOverlay(1));
    RenderOverlay(band, dc);
    assert(GetPixel(dc, 0, 0) != g_theme.background); // Right-side taskbar: thumb sits on the inner edge.
    assert(MoveWindow(band, 0, 0, g_curWidth, reduced + line, FALSE));
    RenderOverlay(band, dc);
    assert(!ScrollOverlayActive() && !ScrollOverlay(1));

    // The preview has fixed rates and uptime, so this also checks the trailing units.
    g_config.showRAM = false;
    g_config.showNet = g_config.showDisk = g_config.showUptime = true;
    g_config.itemSpacing = 0;
    RECT stacked = {0, 0, g_curWidth, 2 * edge + 10 * line};
    assert(RenderPreview(band, dc, stacked, g_config).rows == 10);
    assert(fittedHeight(3, L"46.7 Mbps", g_theme.download) < 37);
    fittedHeight(7, L"186 GB", g_theme.value);
    fittedHeight(9, L"2h 35m", g_theme.value);
    g_metrics = saved;
    g_taskbarEdge = TaskbarEdge::Top;
    g_monitorHeight = oldHeight;
    g_config = horizontal;
    auto topPreview = RenderPreview(band, dc, preview, g_config);
    assert(topPreview.height == oldHeight && topPreview.rows <= 2);
    g_taskbarEdge = TaskbarEdge::Bottom;
    g_curWidth = width;
    g_config.transparentBg = false;
    g_config.colBackground = g_config.colLabel = RGB(1,1,1);
    g_config.autoContrast = true;
    for (auto mode : {THEME_LIGHT, THEME_DARK, THEME_CUSTOM}) {
        g_config.themeMode = mode;
        UpdateThemeColors();
        assert(g_theme.background != g_transparentKey);
        for (COLORREF text : {g_theme.label, g_theme.value, g_theme.upload, g_theme.download, g_theme.warning}) {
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

static void CheckTileDrag(HWND window) {
    // Finish the tab switch before timing drag frames. WM_PAINT takes priority over WM_TIMER.
    assert(RedrawWindow(window, nullptr, nullptr, RDW_UPDATENOW | RDW_ALLCHILDREN));
    HWND battery = GetDlgItem(window, IDC_TILE + Series::Battery);
    auto rect = [&](int id) { return ChildRect(window, IDC_TILE + id); };
    const RECT home = rect(Series::Battery), target = rect(Series::Gpu);
    BOOL animations = FALSE;
    SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &animations, 0);
    auto pointer = [&](UINT msg, POINT pt) {
        // Mouse coordinates are relative to the captured button, which moves under the pointer.
        MapWindowPoints(window, battery, &pt, 1);
        SendMessageW(battery, msg, msg == WM_LBUTTONUP ? 0 : MK_LBUTTON, MAKELPARAM(pt.x, pt.y));
    };
    auto settle = [&](int id, RECT start, RECT end) {
        ULONGLONG started = GetTickCount64();
        bool intermediate = false;
        WaitFor([&] {
            RECT r = rect(id);
            if (EqualRect(&r, &end)) return true;
            intermediate |= !EqualRect(&r, &start);
            return false;
        });
        if (animations && !intermediate)
            std::fprintf(stderr,"Tile %d went from (%ld,%ld) to (%ld,%ld) in %llu ms without an intermediate frame\n",
                         id, start.left, start.top, end.left, end.top, GetTickCount64() - started);
        assert(!animations || intermediate);
    };
    const POINT to{target.left + 25, target.top + 5};
    auto drag = [&] {
        pointer(WM_LBUTTONDOWN, {home.left + 5, home.top + 5});
        pointer(WM_MOUSEMOVE, to);
        RECT held = rect(Series::Battery);
        assert(GetCapture() == battery && held.left == to.x - 5 && held.top == to.y - 5);
        return held;
    };
    for (int cancel = 0; cancel < 3; ++cancel) {
        RECT held = drag();
        if (!cancel) {
            settle(Series::Gpu, target, home);
            MSG escape = {battery, WM_KEYDOWN, VK_ESCAPE};
            assert(IsDialogMessageW(window, &escape));
        } else if (cancel == 1) ReleaseCapture();
        else pointer(WM_LBUTTONUP, {-10, -10});
        assert(IsWindow(window) && !GetCapture());
        settle(Series::Battery, held, home);
        RECT gpu = rect(Series::Gpu);
        assert(EqualRect(&gpu, &target));
    }
    RECT held = drag();
    RECT cpu = rect(Series::Cpu);
    pointer(WM_MOUSEMOVE, {cpu.left + 5, cpu.top + 5});
    pointer(WM_MOUSEMOVE, to);
    settle(Series::Gpu, target, home);
    pointer(WM_LBUTTONUP, to);
    settle(Series::Battery, held, target);
    RECT gpu = rect(Series::Gpu), unchanged = rect(Series::Cpu);
    assert(!GetCapture() && GetFocus() == battery && EqualRect(&gpu, &home) && EqualRect(&unchanged, &cpu));
}

static void CheckActivity() {
    ActivityHistory shortHistory;
    MonitorConfig shortConfig{};
    shortConfig.showCPU = true;
    SystemMetrics shortMetrics{};
    shortHistory.Record(1000, shortMetrics, shortConfig);
    shortHistory.Record(2000, shortMetrics, shortConfig);
    shortHistory.Record(61001, shortMetrics, shortConfig);
    assert(shortHistory.samples.front().time == 2000);

    ActivityHistory history;
    MonitorConfig c{};
    c.historyMinutes = 60;
    c.showCPU = c.showCPUTemp = c.useLibreHardware = true;
    c.alerts = {90, 0, 80, 0};
    SystemMetrics m{};
    m.cpuUsage = 91; m.cpuTemp = 88; m.cpuTempEstimated = true;
    m.cpuClockGHz = 3.5; m.memTotalGB = 16; m.memCommitGB = 9; m.batterySeconds = 300;
    assert(history.Record(1000, m, c) == 1);
    const auto& first = history.samples.back();
    assert(first.cpuClockGHz == 3.5 && first.memTotalGB == 16 && first.memCommitGB == 9);
    assert(!first.batteryCharging && first.batterySeconds == 300);
    assert(!history.Record(1500, m, c));
    m.cpuTempEstimated = false;
    assert(history.Record(2100, m, c) == 4);
    m.cpuUsage = 89;
    assert(!history.Record(3100, m, c));
    m.cpuUsage = 95;
    assert(!history.Record(4100, m, c));
    m.cpuUsage = 60;
    assert(!history.Record(62000, m, c));
    assert(history.samples.front().time == 1500); // Last chart point in the first second.
    assert(history.session[Series::Cpu].count == 6);
    assert(history.Stats(Series::Cpu, 60000).count == 4);
    m.cpuUsage = 90;
    assert(history.Record(63000, m, c) == 1);
    c.alerts = {};
    assert(!history.Record(125000, m, c) && history.Stats(Series::Cpu, 60000).count == 1);
    assert(history.samples.back().value[Series::Gpu] < 0);
    // RAM %, low DiskFree GB, low Battery % (suppressed while charging), cooldown, and activeMask.
    c.showRAM = c.showDisk = c.showBattery = true;
    c.alertCooldownSec = 60;
    c.alerts = {};
    c.alerts[Alert::Ram] = 85;
    c.alerts[Alert::DiskFree] = 20;
    c.alerts[Alert::Battery] = 25;
    m.memUsage = 90; m.diskFreeGB = 15; m.hasBattery = true; m.batteryPercent = 20; m.batteryCharging = true;
    unsigned mask = (1u << Alert::Ram) | (1u << Alert::DiskFree);
    assert(history.Record(126000, m, c) == mask && history.activeMask == mask);
    // Recovery + re-trigger within 60s cooldown must not re-fire, though activeMask updates.
    m.memUsage = 50;
    assert(!history.Record(130000, m, c) && history.activeMask == (1u << Alert::DiskFree));
    m.memUsage = 92;
    assert(!history.Record(135000, m, c) && history.activeMask == mask);
    // Once cooldown expires, re-trigger fires again.
    m.memUsage = 50;
    assert(!history.Record(186000, m, c));
    m.memUsage = 92;
    assert(history.Record(187000, m, c) == (1u << Alert::Ram));
    // Battery fires once unplugged; hysteresis holds activeMask until recovered.
    m.batteryCharging = false;
    assert(history.Record(188000, m, c) == (1u << Alert::Battery));
    m.batteryPercent = 26;
    assert(!history.Record(189000, m, c) && (history.activeMask & (1u << Alert::Battery)));
    m.batteryPercent = 29;
    assert(!history.Record(190000, m, c) && !(history.activeMask & (1u << Alert::Battery)));
    // Cooldown of 0 permits immediate re-fire after recovery.
    c.alertCooldownSec = 0;
    assert(!history.Record(191000, m, c));
    m.batteryPercent = 20;
    assert(history.Record(192000, m, c) == (1u << Alert::Battery));
    // Drive change invalidates both DiskActivity and FreeSpace history.
    c.targetDrive[0] = L'D';
    history.Record(193000, m, c);
    assert(history.samples.front().value[Series::DiskActivity] < 0 && history.samples.front().value[Series::FreeSpace] < 0);
    auto profile = c.profiles[0];
    assert(profile.Valid());
    profile.order[1] = profile.order[0];
    assert(!profile.Valid());
    history = {};
    c = {};
    c.showCPU = true;
    c.alerts[Alert::Cpu] = 80;
    c.rules.critical[Alert::Cpu] = 95;
    c.rules.sustain = 2;
    m.cpuUsage = 87;
    assert(!history.Record(1000, m, c));
    assert(!history.Record(2000, m, c));
    assert(history.Record(3000, m, c) == 1);
    m.cpuUsage = 99;
    assert(!history.Record(4000, m, c));
    assert(history.Record(6000, m, c) == 1 && history.criticalMask == 1);
    m.cpuUsage = 70;
    assert(!history.Record(7000, m, c) && history.recoveredMask == 1);
    assert(history.session[Series::Cpu].minimum == 70 && history.session[Series::Cpu].maximum == 99);
    assert(history.session[Series::Cpu].Average() == 529.0 / 6);
    history.Record(3607001, m, c);
    assert(history.samples.size() == 1 && history.session[Series::Cpu].count == 7);
    history.ResetStats();
    assert(history.session[Series::Cpu].count == 0 && history.samples.size() == 1);
    c.rules.quietStart = 22 * 60; c.rules.quietEnd = 7 * 60;
    assert(c.rules.Quiet(23 * 60) && c.rules.Quiet(0) && !c.rules.Quiet(7 * 60));
    c.useLibreHardware = c.rules.sensorLoss = true;
    m.cpuTemp = 62; m.gpuTemp = -1;
    history.Record(3610000,m,c);
    assert(!history.failedMask);
    m.cpuTempEstimated = true;
    history.Record(3611000,m,c);
    assert(history.failedMask == Series::bit(Series::CpuTemp));
    history.Record(3612000,m,c);
    assert(!history.failedMask);
    m.cpuTempEstimated = false;
    history.Record(3613000,m,c);
    assert(history.restoredMask == Series::bit(Series::CpuTemp));
    c.appearance.fahrenheit = 1;
    assert(ReadingText(Series::CpuTemp,50,c,true) == L"~122\u00b0F");
    c.appearance.reading[Series::CpuClock].decimals = 2;
    c.appearance.reading[Series::CpuClock].hideUnits = 1;
    assert(ReadingText(Series::CpuClock,3.75,c,false,true) == L"3.75");
    assert(ReadingText(Series::Remaining,7200,c) == L"2h 00m");
    assert(ReadingText(Series::DiskRead,1048576,c) == L"1.0 MB/s");
}

static void CheckDashboardCharts() {
    std::vector<Gdiplus::PointF> dense{{0,40},{1.1f,40},{1.2f,80},{1.3f,12},{1.4f,36},
                                      {2.1f,42},{2.2f,8},{2.3f,71},{2.4f,21},{3,30}};
    ReduceTrend(dense);
    assert(dense.size() == 6 && dense.front().X == 0 && dense.back().X == 3);
    assert(dense[1].Y == 80 && dense[2].Y == 12 && dense[3].Y == 8 && dense[4].Y == 71);
    auto contrast = [](COLORREF a, COLORREF b) {
        double x = ui::Luminance(a), y = ui::Luminance(b);
        return (std::max(x,y) + .05) / (std::min(x,y) + .05);
    };
    ui::Style palette;
    for (const auto& p : themePresets) {
        palette.ApplyCustomPalette(nullptr, p.background, p.label, p.value, p.upload, p.download, p.divider, p.accent);
        assert(contrast(palette.onAccent, palette.accent) >= 4.5);
        assert(contrast(palette.secondary, palette.card) >= 4.5);
        for (auto c : palette.chartColors) assert(contrast(c, palette.card) >= 3);
    }
    palette.ApplyCustomPalette(nullptr, 0, 0, 0, 0, 0, 0, 0);
    assert(contrast(palette.text, palette.control) >= 4.5 && contrast(palette.accent, palette.card) >= 3);
    HDC screen = GetDC(nullptr), dc = CreateCompatibleDC(screen);
    HBITMAP image = CreateCompatibleBitmap(screen, 1144, 776);
    auto old = SelectObject(dc, image);
    SystemMetrics m{};
    m.gpuUsage = 80;
    for (int i = 0; i <= 60; ++i) {
        m.cpuUsage = i >= 20 && i < 40 ? -1 : 80;
        history.Record(1000 * (i + 1), m, g_config);
    }
    SetChartsPaused(true);
    auto frozen = ChartPoint(Series::Cpu,Series::Gpu,1.0);
    assert(frozen.find(L"CPU usage") != frozen.npos && frozen.find(L"GPU usage") != frozen.npos);
    auto last = history.samples.back().value[Series::Cpu];
    history.samples.back().value[Series::Cpu] = 23;
    assert(frozen == ChartPoint(Series::Cpu,Series::Gpu,1.0));
    SetChartsPaused(false);
    assert(frozen != ChartPoint(Series::Cpu,Series::Gpu,1.0));
    history.samples.back().value[Series::Cpu] = last;
    ui::Style s;
    for (int mode : {THEME_DARK, THEME_LIGHT}) {
        s.SetTheme(nullptr, mode);
        for (int scale : {1, 2}) {
            s.SetDpi(nullptr, 96 * scale, 28);
            DrawDashboard(dc, {0,0,572*scale,388*scale}, s);
            auto pixel = [&](int x) { return GetPixel(dc, x*scale, 94*scale); };
            // A missing CPU interval must leave a break in the fill, independent of GPU.
            assert(pixel(120) == s.card && pixel(286) == s.window);
            if (!s.highContrast) {
                assert(pixel(58) != s.card && pixel(225) != s.card);
                assert(pixel(412) != s.card && pixel(412) != pixel(58));
            }
            PaintDashboard(dc, {0,0,320*scale,243*scale}, s, true);
            assert(GetPixel(dc, 120*scale, 50*scale) == s.card); // Tray lines have no fill.
        }
        s.highContrast = true;
        DrawDashboard(dc, {0,0,1144,776}, s);
        assert(GetPixel(dc, 116, 188) == s.card && ChartColor(s, Series::Cpu) == s.text);
    }
    s.ClearFonts();
    history = {};
    SelectObject(dc, old);
    DeleteObject(image);
    DeleteDC(dc);
    ReleaseDC(nullptr, screen);
}

static void CheckPopupStyle(HWND dlg) {
    HWND title = GetDlgItem(dlg,IDC_DIALOG_TITLE);
    assert(title && GetWindowTextLengthW(title));
    LOGFONTW heading{}, body{};
    assert(GetObjectW((HFONT)SendMessageW(title,WM_GETFONT,0,0),sizeof(heading),&heading));
    assert(GetObjectW((HFONT)SendDlgItemMessageW(dlg,IDOK,WM_GETFONT,0,0),sizeof(body),&body));
    assert(abs(heading.lfHeight) > abs(body.lfHeight) && heading.lfWeight >= FW_SEMIBOLD);
    RECT client;
    GetClientRect(dlg,&client);
    for (HWND child=GetWindow(dlg,GW_CHILD); child; child=GetWindow(child,GW_HWNDNEXT)) {
        if (!(GetWindowLongPtrW(child,GWL_STYLE) & WS_VISIBLE)) continue;
        RECT r;
        GetWindowRect(child,&r);
        MapWindowPoints(nullptr,dlg,(POINT*)&r,2);
        assert(r.left >= 0 && r.top >= 0 && r.right <= client.right && r.bottom <= client.bottom);
    }
    HDC screen = GetDC(dlg), dc = CreateCompatibleDC(screen);
    auto bitmap = CreateCompatibleBitmap(screen,client.right,client.bottom);
    auto old = SelectObject(dc,bitmap);
    SendMessageW(dlg,WM_PRINTCLIENT,(WPARAM)dc,PRF_CLIENT);
    ui::Style expected;
    expected.SetTheme(nullptr,g_config.settingsTheme);
    assert(GetPixel(dc,1,1) == expected.window);
    assert(GetPixel(dc,client.right/2,client.bottom/2) == expected.card);
    SelectObject(dc,old);
    DeleteObject(bitmap);
    DeleteDC(dc);
    ReleaseDC(dlg,screen);
}

static int dialogCount;
static std::vector<DWORD> PreviewPixels(HWND dlg, int id) {
    HWND preview = GetDlgItem(dlg,id);
    RECT r;
    assert(preview && GetClientRect(preview,&r) && r.right > 0 && r.bottom > 0);
    HDC dc = CreateCompatibleDC(nullptr);
    BITMAPINFO info{};
    info.bmiHeader = {sizeof(BITMAPINFOHEADER),r.right,-r.bottom,1,32,BI_RGB};
    void* bits;
    HBITMAP image = CreateDIBSection(dc,&info,DIB_RGB_COLORS,&bits,nullptr,0);
    assert(image && bits);
    auto old = SelectObject(dc,image);
    SendMessageW(preview,WM_PRINTCLIENT,(WPARAM)dc,PRF_CLIENT);
    GdiFlush();
    auto start = static_cast<DWORD*>(bits);
    std::vector<DWORD> pixels(start,start + r.right*r.bottom);
    SelectObject(dc,old);
    DeleteObject(image);
    DeleteDC(dc);
    return pixels;
}

static void CALLBACK ExerciseReadings(HWND dlg, UINT, UINT_PTR timer, DWORD) {
    KillTimer(dlg, timer);
    HWND list = GetDlgItem(dlg, IDC_READING);
    SetFocus(list);
    assert(SendDlgItemMessageW(dlg, IDC_READING, LB_GETCOUNT, 0, 0) == Series::Count);
    wchar_t name[64];
    for (int i = 0; i < Series::Count; ++i) {
        SendDlgItemMessageW(dlg, IDC_READING, LB_GETTEXT, i, (LPARAM)name);
        assert(!wcscmp(name, Series::titles[i]));
    }
    for (int id : {IDC_MODE, IDC_LABEL_MODE, IDC_PRECISION})
        assert(GetWindowTextLengthW(GetDlgItem(dlg, id)) > 0);
    assert(GetDlgItem(dlg,IDC_FIND) && GetDlgItem(dlg,IDC_GROUP) && GetDlgItem(dlg,IDC_FILTER));
    auto combo = [&](int control, int index) {
        SendDlgItemMessageW(dlg,control,CB_SETCURSEL,index,0);
        SendMessageW(dlg,WM_COMMAND,MAKEWPARAM(control,CBN_SELCHANGE),(LPARAM)GetDlgItem(dlg,control));
    };
    SetDlgItemTextW(dlg,IDC_FIND,L"GPU clock");
    assert(SendMessageW(list,LB_GETCOUNT,0,0) == 1);
    SendDlgItemMessageW(dlg,IDC_FAVORITE,BM_CLICK,0,0);
    SetDlgItemTextW(dlg,IDC_FIND,L"");
    combo(IDC_FILTER,3);
    assert(SendMessageW(list,LB_GETCOUNT,0,0) == 1);
    Click(GetDlgItem(dlg,IDC_SELECT_ALL));
    assert(IsDlgButtonChecked(dlg,IDC_VISIBLE));
    combo(IDC_FILTER,0);
    combo(IDC_GROUP,1);
    assert(SendMessageW(list,LB_GETCOUNT,0,0) == 4);
    Click(GetDlgItem(dlg,IDC_DESELECT_ALL));
    assert(!IsDlgButtonChecked(dlg,IDC_VISIBLE));
    combo(IDC_GROUP,0);
    Click(GetDlgItem(dlg,IDC_UNDO));
    assert(!g_config.Shown(Series::GpuClock));
    auto choose = [&](int id) {
        SendMessageW(list,LB_SETSEL,FALSE,-1);
        SendMessageW(list,LB_SETSEL,TRUE,id);
        SendMessageW(list,LB_SETCARETINDEX,id,FALSE);
        SendMessageW(dlg, WM_COMMAND, MAKEWPARAM(IDC_READING, LBN_SELCHANGE), 0);
    };
    auto status = [&](const wchar_t* expected) {
        wchar_t text[128];
        assert(GetDlgItemTextW(dlg, IDC_SENSOR_STATE, text, _countof(text)) && wcsstr(text, expected));
    };
    sampling::g_sampleConfig = g_config;
    sampling::g_sampleTime = 5000;
    sampling::g_snapshot.cpuUsage = 37;
    sampling::g_snapshot.cpuTempEstimated = true;
    sampling::g_snapshot.cpuTemp = 58;
    sampling::g_snapshot.hasBattery = false;
    choose(Series::Cpu);
    status(L"Available");
    auto example = PreviewPixels(dlg,IDC_READING_PREVIEW);
    SendDlgItemMessageW(dlg,IDC_LIVE,BM_CLICK,0,0);
    assert(PreviewPixels(dlg,IDC_READING_PREVIEW) != example);
    SendDlgItemMessageW(dlg,IDC_LIVE,BM_CLICK,0,0);
    SendMessageW(list,LB_SETSEL,TRUE,Series::Gpu);
    SendMessageW(dlg,WM_COMMAND,MAKEWPARAM(IDC_READING,LBN_SELCHANGE),(LPARAM)list);
    combo(IDC_PRECISION,3);
    choose(Series::Gpu);
    assert(SendDlgItemMessageW(dlg,IDC_PRECISION,CB_GETCURSEL,0,0) == 3);
    choose(Series::Cpu);
    assert(SendDlgItemMessageW(dlg,IDC_PRECISION,CB_GETCURSEL,0,0) == 3);
    Click(GetDlgItem(dlg,IDC_UNDO));
    SetFocus(list);
    choose(Series::Battery);
    status(L"Unsupported");
    choose(Series::CpuTemp);
    status(L"Disabled");
    sampling::g_sampleConfig.showCPUTemp = true;
    SendMessageW(list, WM_KEYDOWN, VK_SPACE, 0);
    status(L"Estimated");
    Click(GetDlgItem(dlg, IDC_UNDO));
    assert(!IsDlgButtonChecked(dlg, IDC_VISIBLE));
    choose(Series::Upload);
    assert(IsDlgButtonChecked(dlg, IDC_VISIBLE) && g_config.Shown(Series::Upload));
    auto before = PreviewPixels(dlg, IDC_LAYOUT_PREVIEW);
    SendDlgItemMessageW(dlg, IDC_READING, WM_KEYDOWN, VK_SPACE, 0);
    assert(!IsDlgButtonChecked(dlg, IDC_VISIBLE) && g_config.Shown(Series::Upload));
    assert(before != PreviewPixels(dlg, IDC_LAYOUT_PREVIEW));
    choose(Series::CpuClock);
    const auto original = PreviewPixels(dlg, IDC_READING_PREVIEW);
    SetDlgItemTextW(dlg, IDC_SHORT_LABEL, L"Processor");
    assert(original != PreviewPixels(dlg, IDC_READING_PREVIEW));
    Click(GetDlgItem(dlg, IDC_RESET_STYLE));
    assert(original == PreviewPixels(dlg, IDC_READING_PREVIEW) && !IsDlgButtonChecked(dlg, IDC_VISIBLE));
    assert(GetFocus() == list);
    RECT row;
    assert(SendMessageW(list, LB_GETITEMRECT, Series::CpuClock, (LPARAM)&row) != LB_ERR);
    SendMessageW(list, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(16, row.top + 5));
    assert(IsDlgButtonChecked(dlg, IDC_VISIBLE) && !g_config.Shown(Series::CpuClock));
    before = PreviewPixels(dlg, IDC_LAYOUT_PREVIEW);
    SetDlgItemTextW(dlg, IDC_SHORT_LABEL, L"Clock");
    assert(before != PreviewPixels(dlg, IDC_LAYOUT_PREVIEW));
    auto mode = [dlg](int value) {
        HWND combo = GetDlgItem(dlg, IDC_MODE);
        SendMessageW(combo, CB_SETCURSEL, value, 0);
        SendMessageW(dlg, WM_COMMAND, MAKEWPARAM(IDC_MODE, CBN_SELCHANGE), (LPARAM)combo);
    };
    mode(Rotating);
    assert(IsWindowEnabled(GetDlgItem(dlg, IDC_SECONDS)));
    before = PreviewPixels(dlg, IDC_READING_PREVIEW);
    mode(MiniGraphs);
    assert(!IsWindowEnabled(GetDlgItem(dlg, IDC_SECONDS)) && before != PreviewPixels(dlg, IDC_READING_PREVIEW));
    CheckDlgButton(dlg, IDC_FAHRENHEIT, TRUE);
    PostMessageW(dlg, WM_COMMAND, IDOK, 0);
}

static LRESULT CALLBACK ExerciseOptions(int code, WPARAM window, LPARAM info) {
    if (code == HCBT_ACTIVATE) {
        HWND dlg = reinterpret_cast<HWND>(window);
        if (GetDlgItem(dlg,IDC_MODE) || GetDlgItem(dlg,IDC_CRITICAL) || GetDlgItem(dlg,IDC_SUMMARY) || GetDlgItem(dlg,IDC_LOG))
            CheckPopupStyle(dlg);
        if (GetDlgItem(dlg,IDC_MODE)) {
            // Mouse and keyboard actions need an active dialog before they can move focus.
            assert(SetTimer(dlg,42,1,ExerciseReadings));
        } else if (GetDlgItem(dlg,IDC_CRITICAL)) {
            assert(GetDlgItem(dlg,IDC_CRITICAL+Alert::Battery));
            SetDlgItemInt(dlg,IDC_CRITICAL,94,FALSE);
            SetDlgItemInt(dlg,IDC_SUSTAIN,12,FALSE);
            SetDlgItemTextW(dlg,IDC_QUIET_START,L"22:30");
            SetDlgItemTextW(dlg,IDC_QUIET_END,L"07:15");
            CheckDlgButton(dlg,IDC_RECOVER,TRUE);
        } else if (GetDlgItem(dlg,IDC_SUMMARY)) {
            assert(SendDlgItemMessageW(dlg,IDC_COMPARE,CB_GETCOUNT,0,0) == Series::Count+1);
            Click(GetDlgItem(dlg,IDC_PAUSE));
            assert(ChartsPaused());
            Click(GetDlgItem(dlg,IDC_PAUSE));
            assert(!ChartsPaused());
            assert(GetWindowTextLengthW(GetDlgItem(dlg,IDC_READING)) > 0);
            assert(GetWindowTextLengthW(GetDlgItem(dlg,IDC_SUMMARY)) > 0);
            SendDlgItemMessageW(dlg,IDC_READING,CB_SETCURSEL,Series::DiskRead,0);
            SendMessageW(dlg,WM_COMMAND,MAKEWPARAM(IDC_READING,CBN_SELCHANGE),0);
            Click(GetDlgItem(dlg,IDC_RESET_STATS));
        } else if (GetDlgItem(dlg,IDC_LOG)) {
            assert(GetWindowTextLengthW(GetDlgItem(dlg,IDC_MUTE)) > 0);
            SendDlgItemMessageW(dlg,IDC_MUTE,CB_SETCURSEL,1,0);
            SendMessageW(dlg,WM_COMMAND,MAKEWPARAM(IDC_MUTE,CBN_SELCHANGE),0);
            assert(NotificationMute() == 1);
            MuteNotifications(0);
        } else return CallNextHookEx(nullptr,code,window,info);
        ++dialogCount;
        if (!GetDlgItem(dlg,IDC_MODE)) PostMessageW(dlg,WM_COMMAND,IDOK,0);
    }
    return CallNextHookEx(nullptr,code,window,info);
}

static void CheckOptions(HINSTANCE instance, HWND host) {
    MonitorConfig saved = g_config;
    g_config.settingsTheme = THEME_DARK;
    OpenSettingsWindow(instance,host);
    HWND w = g_hSettingsWnd;
    Click(GetDlgItem(w,1208));
    assert(GetWindowLongPtrW(w,GWL_EXSTYLE) & WS_EX_COMPOSITED);
    HHOOK hook = SetWindowsHookExW(WH_CBT,ExerciseOptions,nullptr,GetCurrentThreadId());
    assert(hook);
    SendDlgItemMessageW(w,IDC_PERIOD,CB_SETCURSEL,3,0);
    SendMessageW(w,WM_COMMAND,MAKEWPARAM(IDC_PERIOD,CBN_SELCHANGE),0);
    assert(HistoryDuration() == 3600000);
    Click(GetDlgItem(w,IDC_STATISTICS));
    Click(GetDlgItem(w,1200));
    Click(GetDlgItem(w,IDC_CUSTOMIZE));
    Click(GetDlgItem(w,1206));
    Click(GetDlgItem(w,IDC_RULES));
    Click(GetDlgItem(w,IDC_EVENTS));
    UnhookWindowsHookEx(hook);
    assert(dialogCount == 4 && !g_config.Shown(Series::CpuClock));
    Click(GetDlgItem(w,1207));
    Click(GetDlgItem(w,1069));
    Click(GetDlgItem(w,IDC_BTN_APPLY));
    assert(g_config.historyMinutes == 60 && g_config.appearance.mode == MiniGraphs && g_config.appearance.fahrenheit);
    assert(!g_config.Shown(Series::Upload) && g_config.Shown(Series::Download) && g_config.Shown(Series::CpuClock));
    assert(!wcscmp(g_config.appearance.reading[Series::CpuClock].label,L"Clock"));
    assert(g_config.rules.critical[0] == 94 && g_config.rules.sustain == 12 && g_config.rules.recovery);
    assert(g_config.rules.quietStart == 1350 && g_config.rules.quietEnd == 435);
    auto copy = g_config;
    assert(ApplyProfileToConfig(copy,1) && ApplyProfileToConfig(copy,0));
    assert(copy.selection == g_config.selection && copy.rules.critical == g_config.rules.critical);
    CloseSettingsWindow();
    g_config = saved;
    UpdateThemeColors();
}

static int unsavedReply, unsavedPrompts, editOnOpen;
static int extraDialogs;
static LRESULT CALLBACK ExerciseExtra(int code,WPARAM window,LPARAM info) {
    HWND dlg=(HWND)window;
    if (code == HCBT_ACTIVATE && GetDlgItem(dlg,IDC_DIALOG_TITLE)) {
        if (GetDlgItem(dlg,IDC_ADAPT)) {
            CheckDlgButton(dlg,IDC_ADAPT,TRUE);
            CheckDlgButton(dlg,IDC_TO_TRAY,TRUE);
            SetDlgItemTextW(dlg,IDC_APP_RULES+1,L"editor.exe; render.exe");
            SendDlgItemMessageW(dlg,IDC_HOT_PROFILE,HKM_SETHOTKEY,MAKEWORD('G',HOTKEYF_CONTROL|HOTKEYF_SHIFT),0);
        } else if (GetDlgItem(dlg,IDC_OPACITY)) {
            CheckDlgButton(dlg,IDC_CHK_STYLE_TRANSPARENT,FALSE);
            SetDlgItemInt(dlg,IDC_OPACITY,101,FALSE);
            assert(!IsWindowEnabled(GetDlgItem(dlg,IDOK)));
            SetDlgItemInt(dlg,IDC_OPACITY,65,FALSE);
            SetDlgItemInt(dlg,IDC_RADIUS,14,FALSE);
            assert(IsWindowEnabled(GetDlgItem(dlg,IDOK)));
        } else return CallNextHookEx(nullptr,code,window,info);
        ++extraDialogs;
        PostMessageW(dlg,WM_COMMAND,IDOK,0);
    }
    return CallNextHookEx(nullptr,code,window,info);
}

static void CheckExtraSettings(HINSTANCE instance, HWND host) {
    MonitorConfig saved=g_config;
    OpenSettingsWindow(instance,host);
    auto w=g_hSettingsWnd;
    auto hook=SetWindowsHookExW(WH_CBT,ExerciseExtra,nullptr,GetCurrentThreadId());
    assert(hook);
    Click(GetDlgItem(w,1204));
    Click(GetDlgItem(w,IDC_AUTOMATION));
    Click(GetDlgItem(w,1203));
    Click(GetDlgItem(w,IDC_STYLE));
    assert(extraDialogs==2 && !g_config.automation.adaptive && !g_config.visuals.radius);
    UnhookWindowsHookEx(hook);
    Click(GetDlgItem(w,IDC_BTN_APPLY));
    assert(g_config.visuals.opacity==65 && g_config.visuals.radius==14);
    assert(g_config.automation.adaptive && g_config.automation.Profile(L"RENDER.EXE",false,false,0)==1);
    assert(g_config.automation.cycle==MAKEWORD('G',HOTKEYF_CONTROL|HOTKEYF_SHIFT));
    SendMessageW(w,WM_SYSCOMMAND,SC_MINIMIZE,0);
    assert(!IsWindowVisible(w));
    OpenSettingsWindow(instance,host);
    assert(IsWindowVisible(w));
    CloseSettingsWindow();
    g_config=saved;
    UpdateThemeColors();
}
static bool UnsavedLabel(HWND window) {
    HWND label = GetDlgItem(window, IDC_UNSAVED);
    wchar_t text[80];
    assert(label && GetWindowTextW(label, text, _countof(text)) && wcsstr(text, L"Unsaved changes"));
    return (GetWindowLongPtrW(label, GWL_STYLE) & WS_VISIBLE) != 0;
}

static int themeDialogs;
static void CALLBACK ExerciseTheme(HWND dlg, UINT, UINT_PTR timer, DWORD) {
    KillTimer(dlg, timer);
    if (GetDlgItem(dlg, IDC_HEX)) {
        ++themeDialogs;
        SetDlgItemTextW(dlg, IDC_HEX, L"#aabbcc");
        assert(GetDlgItemInt(dlg, IDC_RED, nullptr, FALSE) == 170 && GetDlgItemInt(dlg, IDC_BLUE, nullptr, FALSE) == 204);
        SetDlgItemTextW(dlg, IDC_RED, L"256");
        assert(!IsWindowEnabled(GetDlgItem(dlg, IDOK)));
        SetDlgItemTextW(dlg, IDC_RED, L"16");
        wchar_t hex[12];
        GetDlgItemTextW(dlg, IDC_HEX, hex, _countof(hex));
        assert(!wcscmp(hex, L"#10BBCC") && IsWindowEnabled(GetDlgItem(dlg, IDOK)));
        PostMessageW(dlg, WM_COMMAND, IDOK, 0);
    } else {
        ++themeDialogs;
        HWND list = GetDlgItem(dlg, IDC_THEME_LIST);
        SetDlgItemTextW(dlg, IDC_THEME_NAME, L"Blue hour");
        Click(GetDlgItem(dlg, IDC_THEME_ADD));
        assert(SendMessageW(list, CB_GETCOUNT, 0, 0) == 1);
        Click(GetDlgItem(dlg, IDC_THEME_ADD));
        assert(SendMessageW(list, CB_GETCOUNT, 0, 0) == 1);
        SetDlgItemTextW(dlg, IDC_THEME_NAME, L"Evening");
        Click(GetDlgItem(dlg, IDC_THEME_RENAME));
        assert(SendMessageW(list, CB_FINDSTRINGEXACT, -1, (LPARAM)L"Evening") == 0);
        SetDlgItemTextW(dlg, IDC_THEME_NAME, L"Spare");
        Click(GetDlgItem(dlg, IDC_THEME_ADD));
        Click(GetDlgItem(dlg, IDC_THEME_DELETE));
        assert(SendMessageW(list, CB_GETCOUNT, 0, 0) == 1);
        PostMessageW(dlg, WM_COMMAND, IDOK, 0);
    }
}

static LRESULT CALLBACK EditThemeTest(int code, WPARAM window, LPARAM info) {
    HWND dlg = reinterpret_cast<HWND>(window);
    if (code == HCBT_ACTIVATE && (GetDlgItem(dlg,IDC_HEX) || GetDlgItem(dlg,IDC_THEME_NAME)))
        assert(SetTimer(dlg,42,1,ExerciseTheme));
    return CallNextHookEx(nullptr, code, window, info);
}

static void CheckThemeEditor(HINSTANCE instance, HWND host) {
    wchar_t path[96];
    swprintf_s(path, L"Software\\TaskbarMonitorThemeTest-%lu-%llu", GetCurrentProcessId(), GetTickCount64());
    HKEY root;
    DWORD disposition;
    assert(RegCreateKeyExW(HKEY_CURRENT_USER, path, 0, nullptr, 0, KEY_ALL_ACCESS, nullptr, &root, &disposition) == ERROR_SUCCESS);
    assert(disposition == REG_CREATED_NEW_KEY && RegOverridePredefKey(HKEY_CURRENT_USER, root) == ERROR_SUCCESS);
    MonitorConfig saved = g_config;
    OpenSettingsWindow(instance, host);
    HWND w = g_hSettingsWnd;
    Click(GetDlgItem(w, 1203));
    assert(IsWindowVisible(GetDlgItem(w, IDC_MANAGE_THEMES)));
    HHOOK hook = SetWindowsHookExW(WH_CBT, EditThemeTest, nullptr, GetCurrentThreadId());
    assert(hook);
    HWND combo = GetDlgItem(w, IDC_COMBO_PRESET);
    int count = int(SendMessageW(combo, CB_GETCOUNT, 0, 0));
    SendMessageW(combo, CB_SETCURSEL, 1, 0);
    SendMessageW(w, WM_COMMAND, MAKEWPARAM(IDC_COMBO_PRESET, CBN_SELCHANGE), (LPARAM)combo);
    Click(GetDlgItem(w, IDC_BTN_COL_VALUE));
    assert(themeDialogs == 1 && UnsavedLabel(w));
    Click(GetDlgItem(w, IDC_MANAGE_THEMES));
    assert(themeDialogs == 2);
    assert(UnsavedLabel(w));
    assert(SendMessageW(combo, CB_GETCOUNT, 0, 0) == count + 1);
    assert(SendMessageW(combo, CB_GETCURSEL, 0, 0) == count);
    Click(GetDlgItem(w, IDC_UNDO));
    assert(!UnsavedLabel(w) && SendMessageW(combo, CB_GETCOUNT, 0, 0) == count);
    Click(GetDlgItem(w, IDC_MANAGE_THEMES));
    assert(LoadThemes().empty() && UnsavedLabel(w));
    saveToTestHive = true;
    Click(GetDlgItem(w, IDC_BTN_APPLY));
    saveToTestHive = false;
    assert(!UnsavedLabel(w) && LoadThemes().size() == 1);
    UnhookWindowsHookEx(hook);
    CloseSettingsWindow();
    OpenSettingsWindow(instance, host);
    assert(SendDlgItemMessageW(g_hSettingsWnd, IDC_COMBO_PRESET, CB_FINDSTRINGEXACT, -1, (LPARAM)L"Evening") == count);
    CloseSettingsWindow();
    g_config = saved;
    UpdateThemeColors();
    assert(RegOverridePredefKey(HKEY_CURRENT_USER, nullptr) == ERROR_SUCCESS);
    RegCloseKey(root);
    assert(RegDeleteTreeW(HKEY_CURRENT_USER, path) == ERROR_SUCCESS);
}

static LRESULT CALLBACK AnswerUnsaved(int code, WPARAM window, LPARAM info) {
    HWND dlg = reinterpret_cast<HWND>(window);
    if (code == HCBT_ACTIVATE && editOnOpen && GetDlgItem(dlg, editOnOpen)) {
        assert(!UnsavedLabel(dlg));
        wchar_t original[32];
        GetDlgItemTextW(dlg, editOnOpen, original, _countof(original));
        SetDlgItemTextW(dlg, editOnOpen, L"12");
        assert(UnsavedLabel(dlg));
        Click(GetDlgItem(dlg, IDC_UNDO));
        wchar_t restored[32];
        GetDlgItemTextW(dlg, editOnOpen, restored, _countof(restored));
        assert(!wcscmp(original,restored));
        assert(!UnsavedLabel(dlg));
        SetDlgItemTextW(dlg, editOnOpen, editOnOpen == IDC_SHORT_LABEL ? L"Processor" : L"21:00");
        editOnOpen = 0;
        PostMessageW(dlg, WM_CLOSE, 0, 0);
    }
    if (code == HCBT_ACTIVATE && GetDlgItem(dlg, IDNO) && GetDlgItem(dlg, IDC_DIALOG_TITLE)) {
        wchar_t title[80];
        GetDlgItemTextW(dlg, IDC_DIALOG_TITLE, title, _countof(title));
        assert(!wcscmp(title, L"Changes have not been saved"));
        assert(GetDlgItem(dlg, IDOK) && GetDlgItem(dlg, IDCANCEL));
        ++unsavedPrompts;
        PostMessageW(dlg, WM_COMMAND, unsavedReply, 0);
    }
    return CallNextHookEx(nullptr, code, window, info);
}

static void CheckUnsavedSettings(HINSTANCE instance, HWND host) {
    MonitorConfig saved = g_config;
    HHOOK hook = SetWindowsHookExW(WH_CBT, AnswerUnsaved, nullptr, GetCurrentThreadId());
    assert(hook);
    OpenSettingsWindow(instance, host);
    HWND w = g_hSettingsWnd;
    HWND search = GetDlgItem(w, IDC_SEARCH), results = GetDlgItem(w, IDC_SEARCH_RESULTS);
    assert(search && results && IsWindowVisible(search) && !IsWindowVisible(results));
    SetFocus(search);
    SetWindowTextW(search, L"no-such-setting");
    assert(IsWindowVisible(GetDlgItem(w, IDC_SEARCH_EMPTY)));
    SendMessageW(search, WM_KEYDOWN, VK_ESCAPE, 0);
    assert(!GetWindowTextLengthW(search) && !UnsavedLabel(w));
    SetWindowTextW(search, L"horizontal offset");
    assert(IsWindowVisible(results) && SendMessageW(results, LB_GETCOUNT, 0, 0) == 1);
    SendMessageW(search, WM_KEYDOWN, VK_RETURN, 0);
    assert(IsDlgButtonChecked(w, 1201) && GetFocus() == GetDlgItem(w, IDC_EDIT_OFFSETX));
    assert(!GetWindowTextLengthW(search) && !IsWindowVisible(results));
    assert(!UnsavedLabel(w));
    SetDlgItemInt(w, IDC_EDIT_OFFSETX, 39, TRUE);
    Click(GetDlgItem(w, 1202));
    SetDlgItemInt(w, IDC_EDIT_FONTSIZE, 17, FALSE);
    Click(GetDlgItem(w, IDC_RESET_PAGE));
    assert(GetDlgItemInt(w, IDC_EDIT_FONTSIZE, nullptr, FALSE) == 8 && IsDlgButtonChecked(w, 1202));
    assert(GetDlgItemInt(w, IDC_EDIT_OFFSETX, nullptr, TRUE) == 39 && IsWindowVisible(GetDlgItem(w, IDC_UNDO)));
    Click(GetDlgItem(w, IDC_UNDO));
    assert(!UnsavedLabel(w) && !IsWindowVisible(GetDlgItem(w, IDC_UNDO)) && IsDlgButtonChecked(w, 1202));
    assert(int(GetDlgItemInt(w, IDC_EDIT_OFFSETX, nullptr, TRUE)) == saved.offsetX);
    Click(GetDlgItem(w, 1201));
    SetDlgItemInt(w, IDC_EDIT_OFFSETX, saved.offsetX + 1, TRUE);
    assert(UnsavedLabel(w));
    Click(GetDlgItem(w, 1208));
    assert(IsWindowVisible(GetDlgItem(w, IDC_UNSAVED)));
    Click(GetDlgItem(w, 1201));
    unsavedReply = IDCANCEL;
    SendMessageW(w, WM_CLOSE, 0, 0);
    assert(unsavedPrompts == 1 && g_hSettingsWnd == w && g_config.offsetX == saved.offsetX);
    assert(int(GetDlgItemInt(w, IDC_EDIT_OFFSETX, nullptr, TRUE)) == saved.offsetX + 1);
    SetDlgItemInt(w, IDC_EDIT_OFFSETX, saved.offsetX, TRUE);
    assert(!UnsavedLabel(w));
    SendMessageW(w, WM_CLOSE, 0, 0);
    assert(!g_hSettingsWnd && unsavedPrompts == 1);

    OpenSettingsWindow(instance, host);
    w = g_hSettingsWnd;
    Click(GetDlgItem(w, 1200));
    SendDlgItemMessageW(w, IDC_CHK_DISK, BM_CLICK, 0, 0);
    unsavedReply = IDOK;
    createError = ERROR_ACCESS_DENIED;
    int oldWarnings = warnings;
    SendMessageW(w, WM_COMMAND, IDCANCEL, 0);
    assert(unsavedPrompts == 2 && g_hSettingsWnd == w && g_config.showDisk == saved.showDisk);
    assert(UnsavedLabel(w) && !IsWindowVisible(GetDlgItem(w, IDC_SAVED)));
    assert(warnings == oldWarnings + 1);
    warnings = oldWarnings;
    createError = ERROR_SUCCESS;
    SendMessageW(w, WM_CLOSE, 0, 0);
    assert(unsavedPrompts == 3 && !g_hSettingsWnd && g_config.showDisk != saved.showDisk);
    OpenSettingsWindow(instance, host);
    w = g_hSettingsWnd;
    Click(GetDlgItem(w, 1207));
    SendDlgItemMessageW(w, IDC_TILE + Series::Upload, WM_KEYDOWN, VK_RIGHT, 0);
    assert(UnsavedLabel(w));
    Click(GetDlgItem(w, IDC_BTN_APPLY));
    assert(!UnsavedLabel(w) && IsWindowVisible(GetDlgItem(w, IDC_SAVED)));
    SetDlgItemTextW(w, IDC_PROFILE_NAME, L"New layout");
    assert(UnsavedLabel(w) && !IsWindowVisible(GetDlgItem(w, IDC_SAVED)));
    Click(GetDlgItem(w, IDC_UNDO));
    assert(!UnsavedLabel(w));
    Click(GetDlgItem(w, IDC_BTN_CANCEL));
    assert(unsavedPrompts == 3 && !g_hSettingsWnd);
    OpenSettingsWindow(instance, host);
    w = g_hSettingsWnd;
    Click(GetDlgItem(w, 1206));
    editOnOpen = IDC_QUIET_START;
    unsavedReply = IDNO;
    Click(GetDlgItem(w, IDC_RULES));
    assert(unsavedPrompts == 4 && !UnsavedLabel(w));
    Click(GetDlgItem(w, 1200));
    editOnOpen = IDC_SHORT_LABEL;
    unsavedReply = IDOK;
    Click(GetDlgItem(w, IDC_CUSTOMIZE));
    assert(unsavedPrompts == 5 && UnsavedLabel(w) && !g_config.appearance.reading[0].label[0]);
    SendMessageW(w, WM_CLOSE, 0, 0);
    assert(unsavedPrompts == 6 && !g_hSettingsWnd && !wcscmp(g_config.appearance.reading[0].label, L"Processor"));
    assert(g_config.rules.quietStart == saved.rules.quietStart);
    UnhookWindowsHookEx(hook);
    g_config = saved;
    UpdateThemeColors();
}

static void CheckLayoutSettings(HINSTANCE instance, HWND host) {
    MonitorConfig saved = g_config;
    g_lastPage = 8;
    DWORD drives = GetLogicalDrives();
    for (int i = 25; i >= 0; --i) {
        if (!(drives & (1u << i))) { g_config.targetDrive[0] = L'A' + i; break; }
    }
    const std::wstring drive = g_config.targetDrive;
    OpenSettingsWindow(instance, host);
    HWND window = g_hSettingsWnd;
    HWND dashboard = FindWindowExW(window, NULL, L"BUTTON", L"Dashboard");
    HWND metrics = FindWindowExW(window, NULL, L"BUTTON", L"Metrics");
    assert(dashboard && metrics && IsDlgButtonChecked(window, GetDlgCtrlID(dashboard)));
    assert(GetWindowLongPtrW(window,GWL_STYLE) & WS_THICKFRAME);
    Click(GetDlgItem(window,1209));
    assert(IsWindowVisible(GetDlgItem(window,IDC_UPDATE)) && GetWindowTextLengthW(GetDlgItem(window,IDC_DIAGNOSTICS))>0);
    Click(dashboard);
    RECT sidebar = ChildRect(window, GetDlgCtrlID(dashboard));
    assert(sidebar.bottom <= ChildRect(window, GetDlgCtrlID(metrics)).top);
    assert(GetNextDlgGroupItem(window, dashboard, FALSE) == metrics && dashboardSampling);
    UpdateWindow(window);
    sampling::g_sampleConfig = g_config;
    sampling::g_sampleTime += 1000;
    ReceiveActivity({});
    RECT dirty;
    assert(GetUpdateRect(window, &dirty, FALSE) && dirty.left > sidebar.right && dirty.top > 0);
    UpdateWindow(window);
    ReceiveActivity({});
    assert(!GetUpdateRect(window, nullptr, FALSE));
    assert(ui::ShowTrayMenu(host, {30, 400, 60, 430}, TaskbarEdge::Bottom, THEME_AUTO, false) == 0);
    assert(dashboardSampling);
    auto button = [&](const wchar_t* title) {
        HWND control = FindWindowExW(window, NULL, L"BUTTON", title);
        assert(control && IsWindowVisible(control) && (GetWindowLongPtrW(control, GWL_STYLE) & WS_TABSTOP));
        SendMessageW(control, BM_CLICK, 0, 0);
    };
    const int before = writes;
    Click(GetDlgItem(window, 1206));
    assert(!dashboardSampling);
    assert(GetNextDlgTabItem(window, GetDlgItem(window, 1206), FALSE) == GetDlgItem(window, IDC_RULES));
    assert(GetNextDlgTabItem(window, GetDlgItem(window, IDC_RULES), FALSE) == GetDlgItem(window, IDC_EVENTS));
    assert(GetNextDlgTabItem(window, GetDlgItem(window, IDC_EVENTS), FALSE) == GetDlgItem(window, IDC_ALERT_CPU));
    assert(IsWindowVisible(GetDlgItem(window, IDC_ALERT_CPU)));
    assert(IsWindowVisible(GetDlgItem(window, IDC_ALERT_RAM)));
    assert(IsWindowVisible(GetDlgItem(window, IDC_ALERT_DISK_FREE)));
    assert(IsWindowVisible(GetDlgItem(window, IDC_ALERT_BATTERY)));
    assert(IsWindowVisible(GetDlgItem(window, IDC_ALERT_COOLDOWN)));
    SetDlgItemInt(window, IDC_ALERT_CPU, 77, FALSE);
    Click(GetDlgItem(window, 1207));
    assert(IsWindowVisible(GetDlgItem(window, IDC_PROFILE_NAME)));
    SetDlgItemTextW(window, IDC_PROFILE_NAME, L"  Streaming  ");
    SendDlgItemMessageW(window, 1067, CB_SETCURSEL, 1, 0);
    SendMessageW(window, WM_COMMAND, MAKEWPARAM(1067, CBN_SELCHANGE), (LPARAM)GetDlgItem(window, 1067));
    wchar_t profileLabel[32] = {};
    GetDlgItemTextW(window, IDC_PROFILE_NAME, profileLabel, _countof(profileLabel));
    assert(wcscmp(profileLabel, L"Work") == 0);
    SendDlgItemMessageW(window, 1067, CB_GETLBTEXT, 0, (LPARAM)profileLabel);
    assert(wcscmp(profileLabel, L"Streaming") == 0);
    SendDlgItemMessageW(window, 1067, CB_SETCURSEL, 0, 0);
    SendMessageW(window, WM_COMMAND, MAKEWPARAM(1067, CBN_SELCHANGE), (LPARAM)GetDlgItem(window, 1067));
    GetDlgItemTextW(window, IDC_PROFILE_NAME, profileLabel, _countof(profileLabel));
    assert(wcscmp(profileLabel, L"Streaming") == 0);
    button(L"Load profile");
    assert(IsDlgButtonChecked(window, IDC_CHK_GPU));
    assert(!IsWindowVisible(GetDlgItem(window, IDC_TILE + Series::Upload)));
    HWND cpu = GetDlgItem(window, IDC_TILE + Series::Cpu);
    RECT first = ChildRect(window, IDC_TILE + Series::Cpu);
    SendMessageW(cpu, WM_KEYDOWN, VK_RIGHT, 0);
    assert(ChildRect(window, IDC_TILE + Series::Cpu).left > first.left);
    button(L"Store current");
    Click(GetDlgItem(window, 1200));
    wchar_t status[96] = {};
    g_availableLength = 0;
    button(L"Essentials");
    UpdateWindow(window);
    GetDlgItemTextW(window, 1115, status, _countof(status));
    assert(wcsstr(status, L"0 px free"));
    assert(IsDlgButtonChecked(window, IDC_CHK_NET) && IsDlgButtonChecked(window, IDC_CHK_CPU) && IsDlgButtonChecked(window, IDC_CHK_RAM));
    assert(!IsDlgButtonChecked(window, IDC_CHK_GPU) && !IsWindowEnabled(GetDlgItem(window, IDC_COMBO_DRIVE)));
    g_availableLength = -1;
    button(L"Performance");
    UpdateWindow(window);
    GetDlgItemTextW(window, 1115, status, _countof(status));
    assert(wcsstr(status, L"px wide") && !wcsstr(status, L"free"));
    assert(IsDlgButtonChecked(window, IDC_CHK_GPU) && IsDlgButtonChecked(window, IDC_CHK_GPUTEMP));
    assert(!IsWindowEnabled(GetDlgItem(window, IDC_COMBO_NETUNIT)));
    assert(!IsWindowEnabled(GetDlgItem(window, IDC_COMBO_NETADAPTER)));
    button(L"Standard readings");
    assert(IsWindowEnabled(GetDlgItem(window, IDC_COMBO_DRIVE)) && IsWindowEnabled(GetDlgItem(window, IDC_COMBO_NETUNIT)) &&
           IsWindowEnabled(GetDlgItem(window, IDC_COMBO_NETADAPTER)));
    SendDlgItemMessageW(window, IDC_CHK_DISK, BM_CLICK, 0, 0);
    assert(!IsWindowEnabled(GetDlgItem(window, IDC_COMBO_DRIVE)));
    UpdateWindow(window);
    assert(writes == before && g_config.showDisk && !g_config.showCPUTemp);
    HHOOK discard = SetWindowsHookExW(WH_CBT, AnswerUnsaved, nullptr, GetCurrentThreadId());
    assert(discard);
    unsavedReply = IDNO;
    int prompts = unsavedPrompts;
    button(L"Cancel");
    UnhookWindowsHookEx(discard);
    assert(unsavedPrompts == prompts + 1);
    assert(!g_hSettingsWnd && g_config.showDisk && !g_config.showCPUTemp);
    assert(g_config.alerts == saved.alerts && g_config.order == saved.order && g_config.profiles[0].order == saved.profiles[0].order);

    OpenSettingsWindow(instance, host);
    window = g_hSettingsWnd;
    assert(IsDlgButtonChecked(window,1200));
    Click(GetDlgItem(window, 1206));
    SetDlgItemInt(window, IDC_ALERT_CPU, 77, FALSE);
    Click(GetDlgItem(window, 1201));
    SendDlgItemMessageW(window, IDC_COMBO_ROWS, CB_SETCURSEL, ROW_ONE, 0);
    Click(GetDlgItem(window, 1207));
    SetDlgItemTextW(window, IDC_PROFILE_NAME, L"Coding");
    RECT upload = ChildRect(window, IDC_TILE + Series::Upload);
    assert(ChildRect(window, IDC_TILE + Series::Download).top == upload.top);
    Click(GetDlgItem(window, 1201));
    SendDlgItemMessageW(window, IDC_COMBO_ROWS, CB_SETCURSEL, ROW_TWO, 0);
    Click(GetDlgItem(window, 1207));
    assert(ChildRect(window, IDC_TILE + Series::Download).top > upload.top);
    RECT target = ChildRect(window, IDC_TILE + Series::Gpu);
    CheckTileDrag(window);
    RECT moved = ChildRect(window, IDC_TILE + Series::Battery);
    RECT down = ChildRect(window, IDC_TILE + Series::Download);
    assert(moved.left == target.left && moved.top == down.top && moved.left > down.left);
    button(L"Store current");
    SetDlgItemInt(window, IDC_ALERT_CPU, 66, FALSE);
    SendDlgItemMessageW(window, IDC_TILE + Series::Battery, WM_KEYDOWN, VK_UP, 0);
    assert(ChildRect(window, IDC_TILE + Series::Battery).top < moved.top);
    button(L"Load profile");
    assert(GetDlgItemInt(window, IDC_ALERT_CPU, nullptr, FALSE) == 77);
    assert(ChildRect(window, IDC_TILE + Series::Battery).top == moved.top);
    Click(GetDlgItem(window, 1200));
    button(L"Essentials");
    SendDlgItemMessageW(window, IDC_CHK_GPU, BM_CLICK, 0, 0);
    Click(FindWindowExW(window, NULL, L"BUTTON", L"Position"));
    HWND rows = GetDlgItem(window, IDC_COMBO_ROWS);
    assert(IsWindowVisible(rows) && SendMessageW(rows, CB_GETCOUNT, 0, 0) == 3);
    assert(SendMessageW(rows, CB_SETCURSEL, 1, 0) == 1);
    SetDlgItemTextW(window, IDC_EDIT_OFFSETX, L"-12");
    const int oldWidth = g_curWidth;
    g_taskbarEdge = TaskbarEdge::Left;
    g_curWidth = 60;
    g_availableLength = 74;
    SendMessageW(window, WM_TASKBAR_SYNC, 0, 0);
    UpdateWindow(window);
    assert(!IsWindowEnabled(rows) && SendMessageW(rows, CB_GETCURSEL, 0, 0) == ROW_ONE);
    GetDlgItemTextW(window, IDC_COMBO_ALIGN, status, _countof(status));
    assert(!wcscmp(status, L"Top"));
    GetDlgItemTextW(window, 1104, status, _countof(status));
    assert(!wcscmp(status, L"Vertical offset (px)"));
    GetDlgItemTextW(window, 1115, status, _countof(status));
    assert(wcsstr(status, L"px tall") && wcsstr(status, L"74 px free"));
    assert(SendDlgItemMessageW(window, IDC_COMBO_ALIGN, CB_SETCURSEL, ALIGN_RIGHT, 0) == ALIGN_RIGHT);
    button(L"Apply");
    assert(savedRows == 1 && g_config.offsetX == -12 && g_config.showGPU && !g_config.showDisk);
    assert(g_config.alerts[0] == 77 && g_config.order == g_config.profiles[0].order);
    assert(g_config.profileAlerts[0][0] == 77 && g_config.activeProfile == 0);
    assert(wcscmp(g_config.profileNames[0], L"Coding") == 0);
    // Test Colors preset selection + ApplyCustomPalette UI option.
    Click(GetDlgItem(window, 1203));
    assert(IsWindowVisible(GetDlgItem(window, IDC_COMBO_PRESET)));
    assert(IsWindowVisible(GetDlgItem(window, IDC_CHK_THEME_UI)));
    SendDlgItemMessageW(window, IDC_COMBO_PRESET, CB_SETCURSEL, 1, 0);
    SendMessageW(window, WM_COMMAND, MAKEWPARAM(IDC_COMBO_PRESET, CBN_SELCHANGE), (LPARAM)GetDlgItem(window, IDC_COMBO_PRESET));
    assert(SendDlgItemMessageW(window, IDC_COMBO_THEME, CB_GETCURSEL, 0, 0) == THEME_CUSTOM);
    SendDlgItemMessageW(window, IDC_CHK_THEME_UI, BM_CLICK, 0, 0);
    // Test System hotkeys checkbox.
    Click(GetDlgItem(window, 1204));
    assert(IsWindowVisible(GetDlgItem(window, IDC_CHK_HOTKEYS)));
    SendDlgItemMessageW(window, IDC_CHK_HOTKEYS, BM_CLICK, 0, 0);
    button(L"Apply");
    assert(g_config.themeMode == THEME_CUSTOM && g_config.themeSettingsUi && g_config.hotkeysEnabled);
    assert(FindThemePreset(g_config) == 0);
    Click(FindWindowExW(window, NULL, L"BUTTON", L"Position"));
    // Test ApplyProfileToConfig helper switches visibility and per-profile alerts.
    {
        MonitorConfig copy = g_config;
        copy.profileAlerts[1][Alert::Ram] = 88;
        assert(ApplyProfileToConfig(copy, 1));
        assert(copy.activeProfile == 1 && copy.alerts[Alert::Ram] == 88 && copy.alerts[0] == 0);
        assert(copy.rowMode == ROW_ONE && copy.showCPU && copy.showNet);
        MonitorConfig applied = g_config;
        g_config = copy;
        RefreshProfileSettings();
        assert(GetDlgItemInt(window, IDC_ALERT_RAM, nullptr, FALSE) == 88);
        assert(SendDlgItemMessageW(window, 1067, CB_GETCURSEL, 0, 0) == 1);
        g_config = applied;
        RefreshProfileSettings();
        assert(GetDlgItemInt(window, IDC_ALERT_CPU, nullptr, FALSE) == 77);
    }
    assert(g_config.order[1] == Series::Download && g_config.order[3] == Series::Battery);
    assert(drive == g_config.targetDrive && g_config.useLibreHardware == saved.useLibreHardware);
    g_taskbarEdge = TaskbarEdge::Top;
    g_curWidth = oldWidth;
    g_availableLength = -1;
    SendMessageW(window, WM_TASKBAR_SYNC, 0, 0);
    UpdateWindow(window);
    assert(IsWindowEnabled(rows) && SendMessageW(rows, CB_GETCURSEL, 0, 0) == ROW_ONE);
    GetDlgItemTextW(window, IDC_COMBO_ALIGN, status, _countof(status));
    assert(!wcscmp(status, L"Next to system tray"));
    GetDlgItemTextW(window, 1115, status, _countof(status));
    assert(wcsstr(status, L"Top taskbar") && wcsstr(status, L"1 row") && wcsstr(status, L"px wide"));
    g_taskbarEdge = TaskbarEdge::Bottom;
    CloseSettingsWindow();
    g_config = saved;
    UpdateThemeColors();
}

static void CheckSettingsPages(HWND window, UINT dpi) {
    RECT client;
    GetClientRect(window, &client);
    for (const wchar_t* title : {L"Metrics", L"Position", L"Text", L"Colors", L"System", L"Activity", L"Profiles", L"Dashboard", L"About", L"Temperatures"}) {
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
                if (IntersectRect(&overlap, &bounds, &other))
                    std::fprintf(stderr, "%ls at %u DPI: controls %d and %d overlap by %ld x %ld\n", title, dpi,
                                 GetDlgCtrlID(child), GetDlgCtrlID(next), overlap.right - overlap.left, overlap.bottom - overlap.top);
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

static void CheckTransparentLightText(HINSTANCE instance) {
    HWND band = CreateWindowW(L"STATIC", L"", WS_POPUP, 0, 0, 560, 60, NULL, NULL, instance, NULL);
    assert(band);
    MonitorConfig saved = g_config;
    SystemMetrics savedMetrics = g_metrics;
    g_config.transparentBg = true;
    g_config.fontSize = 9;
    g_config.fontWeight = 500;
    wcscpy_s(g_config.fontFamily, L"Segoe UI Variable Display");
    g_config.showNet = g_config.showCPU = g_config.showGPU = g_config.showCPUTemp = true;
    g_config.showGPUTemp = g_config.showRAM = g_config.showDisk = g_config.showBattery = g_config.showUptime = true;
    g_metrics = {17, 93, 1, 69, 88, 10.4, 0, 16, 167, 148, 100, false, true, false, false, 3.8, 16.0, 12.1, 11 * 3600 + 22 * 60};
    HDC dc = CreateCompatibleDC(NULL);
    const int savedHeight = g_monitorHeight, savedWidth = g_curWidth;
    auto checkSurface = [&](int w, int h, int mode, bool autoContrast, TaskbarEdge edge, bool fallback = false) {
        g_config.themeMode = mode;
        g_config.autoContrast = autoContrast;
        g_taskbarEdge = edge;
        UpdateThemeColors();
        if (autoContrast) {
            COLORREF surface;
            ResolveTheme(g_config, surface);
            double ratio = (ui::Luminance(g_theme.warning) + .05) / (ui::Luminance(surface) + .05);
            assert(ratio >= 4.5 || ratio <= 1 / 4.5);
        }
        MoveWindow(band, 0, 0, w, h, FALSE);
        BITMAPINFO info = {};
        info.bmiHeader = {sizeof(BITMAPINFOHEADER), w, -h, 1, 32, BI_RGB};
        void* bits = nullptr;
        HBITMAP dib = CreateDIBSection(dc, &info, DIB_RGB_COLORS, &bits, NULL, 0);
        assert(dib && bits);
        HGDIOBJ old = SelectObject(dc, dib);
        DWORD* px = static_cast<DWORD*>(bits);
        g_monitorHeight = h;
        g_curWidth = w;
        const auto preview = RenderPreview(band, dc, {0, 0, w, h}, g_config);
        assert(RenderOverlay(band, dc, px, w));
        assert(preview.width == g_curWidth && preview.height == g_monitorHeight);
        if (fallback) {
            GdiFlush();
            assert(px[0] == 0x01000000 && std::any_of(px, px + w*h, [](DWORD p) { return (p >> 24) == 255; }));
            SelectObject(dc, old);
            DeleteObject(dib);
            return;
        }
        bool partial = false, halo = false;
        for (int i = 0; i < w * h; ++i) {
            DWORD a = (px[i] >> 24) & 0xff;
            DWORD r = (px[i] >> 16) & 0xff, g = (px[i] >> 8) & 0xff, b = px[i] & 0xff;
            if (r > a || g > a || b > a) halo = true;
            if (a > 1 && a < 255) partial = true;
        }
        assert(!halo && partial);
        SelectObject(dc, old);
        DeleteObject(dib);
    };
    checkSurface(560, 60, THEME_LIGHT, true, TaskbarEdge::Bottom);
    checkSurface(560, 60, THEME_DARK, false, TaskbarEdge::Bottom);
    checkSurface(560, 48, THEME_LIGHT, true, TaskbarEdge::Bottom);
    checkSurface(60, 420, THEME_LIGHT, true, TaskbarEdge::Left);
    assert(g_scratch.width == 60 && g_scratch.height == g_monitorHeight);
    checkSurface(560, 24, THEME_DARK, true, TaskbarEdge::Bottom);
    g_availableLength = g_curWidth - 1;
    assert(PreviewRows(band, g_config) == 2);
    checkSurface(560, 24, THEME_DARK, true, TaskbarEdge::Bottom);
    g_d2d.initFailed = true;
    checkSurface(560, 24, THEME_DARK, true, TaskbarEdge::Bottom, true);
    g_d2d.initFailed = false;
    g_availableLength = -1;
    g_config.selection = Series::all;
    g_config.appearance.reading[Series::Cpu].labelMode = 3;
    for (int mode : {Classic,Compact,MiniGraphs,Rotating}) {
        g_config.appearance.mode = mode;
        assert(MoveWindow(band,0,0,560,60,FALSE));
        BITMAPINFO info{};
        info.bmiHeader = {sizeof(BITMAPINFOHEADER),560,-60,1,32,BI_RGB};
        void* bits;
        HBITMAP image = CreateDIBSection(dc,&info,DIB_RGB_COLORS,&bits,nullptr,0);
        assert(image);
        auto old = SelectObject(dc,image);
        assert(RenderOverlay(band,dc,static_cast<DWORD*>(bits),560));
        if (mode == Classic) {
            auto pixels = static_cast<DWORD*>(bits);
            g_config.showUptime = false;
            assert(RenderOverlay(band,dc,pixels,560));
            std::vector<DWORD> original(pixels, pixels + 560*60);
            g_metrics.cpuUsage = 100;
            assert(RenderOverlay(band,dc,pixels,560));
            assert(!std::equal(original.begin(), original.end(), pixels));
            g_metrics.cpuUsage = 17;
            RenderPreview(band, dc, {0,0,560,60}, g_config, Series::Cpu);
            assert(RenderOverlay(band,dc,pixels,560));
            assert(std::equal(original.begin(), original.end(), pixels));
            g_config.showUptime = true;
            assert(RenderOverlay(band,dc,pixels,560));
        }
        int hits = 0;
        for (int i=0; i<Series::Count; ++i) if (!IsRectEmpty(&hitAreas[i])) ++hits;
        assert(hits == (mode == Rotating ? 2 : Series::Count));
        if (mode != Rotating) assert(ReadingAt({hitAreas[Series::Upload].left,hitAreas[Series::Upload].top}) == Series::Upload);
        g_config.visuals.pinned = Series::bit(Series::Cpu);
        g_config.visuals.radius = 10;
        g_config.visuals.opacity = 60;
        g_config.transparentBg = false;
        UpdateThemeColors();
        auto* pixels=static_cast<DWORD*>(bits);
        assert(RenderOverlay(band,dc,pixels,560));
        assert((pixels[0]>>24)==0 && std::abs(int(pixels[20]>>24)-153)<=1);
        auto cpu = hitAreas[Series::Cpu];
        assert(!IsRectEmpty(&cpu));
        if (mode != Rotating) assert(cpu.left < hitAreas[Series::Upload].left);
        assert(ReadingAt({cpu.left,cpu.top}) == Series::Cpu);
        if (mode != Rotating) {
            assert(ScrollOverlay(200));
            for (int step=0;step<5;++step) g_scrollPosition.Advance(100);
            assert(RenderOverlay(band,dc,pixels,560));
            assert(ReadingAt({cpu.left,cpu.top}) == Series::Cpu);
        }
        g_scrollPosition.Clamp(0,0);
        g_scrollIndicatorActive = false;
        g_config.visuals = {};
        g_config.transparentBg = true;
        UpdateThemeColors();
        SelectObject(dc,old);
        DeleteObject(image);
    }
    g_monitorHeight = savedHeight;
    g_curWidth = savedWidth;
    g_taskbarEdge = TaskbarEdge::Bottom;
    DeleteDC(dc);
    DestroyWindow(band);
    g_metrics = savedMetrics;
    g_config = saved;
    UpdateThemeColors();
}

int main(int argc, char** argv) {
    CheckActivity();
    SetProcessDPIAware(); // Match the app: compare physical pixels, not virtualized window rectangles.
    SetDefaults();
    CheckTransparentLightText(GetModuleHandleW(NULL));
    CheckDashboardCharts();
    adapterTable.NumEntries = 1;
    auto& adapter = adapterTable.Table[0];
    adapter.InterfaceLuid.Value = 123;
    adapter.OperStatus = IfOperStatusDown;
    sampling::g_config = g_config;
    sampling::UpdateNetwork();
    assert(!fullReads && !adapterReads && sampling::g_ifSnapshot.empty());
    adapter.OperStatus = IfOperStatusUp;
    sampling::UpdateNetwork();
    assert(!fullReads && adapterReads == 1 && sampling::g_ifSnapshot.at(0).second.received == 789);
    failAdapter = true;
    sampling::UpdateNetwork();
    assert(fullReads == 1 && adapterReads == 2 && sampling::g_ifSnapshot.at(0).second.received == 456);
    adapterTable.NumEntries = 0;
    sampling::g_config = {};
    sampling::g_config.showCPU = sampling::g_config.showRAM = true;
    queryReads = 0;
    sampling::InitMetrics();
    sampling::UpdateAllMetrics();
    assert(queryReads == 0);
    sampling::g_config.selection |= Series::bit(Series::CpuClock);
    sampling::UpdateAllMetrics();
    assert(queryReads == 1);
    sampling::g_config.selection = Series::bit(Series::FreeSpace);
    sampling::g_config.showDisk = true;
    wcscpy_s(sampling::g_config.targetDrive,L"C:\\");
    sampling::UpdateAllMetrics();
    assert(queryReads == 1 && sampling::g_metrics.diskFreeGB >= 0 && sampling::g_metrics.cpuClockGHz < 0);
    sampling::g_config.showDisk = false;
    sampling::g_config.selection = Series::bit(Series::DiskRead);
    sampling::UpdateAllMetrics();
    assert(queryReads == 2 && !sampling::diskWriteCounter && !sampling::g_hDiskCounter && !sampling::g_hCpuFreqCounter);
    sampling::g_config.selection = Series::bit(Series::DiskWrite);
    sampling::UpdateAllMetrics();
    assert(queryReads == 3 && !sampling::diskReadCounter && !sampling::g_hDiskCounter);
    sampling::g_config.selection = Series::base;
    sampling::g_config.rules.critical[Alert::DiskFree] = 5;
    sampling::g_metrics.diskFreeGB = -1;
    sampling::UpdateAllMetrics();
    assert(queryReads == 3 && sampling::g_metrics.diskFreeGB >= 0);
    sampling::g_config.showGPUTemp = sampling::g_config.useLibreHardware = true;
    sampling::g_localTemperatures.gpu = 58;
    sampling::g_lastSensorPoll = GetTickCount64();
    sampling::UpdateAllMetrics();
    assert(queryReads == 3 && sampling::g_metrics.gpuTemp == 58);
    sampling::g_config.useLibreHardware = false;
    sampling::UpdateAllMetrics();
    assert(queryReads == 4 && sampling::g_metrics.gpuTempEstimated);
    sampling::CleanupMetrics();
    sampling::g_config = {};
    sampling::g_config.useLibreHardware = true;
    sampling::UpdateAllMetrics();
    assert(samples == 0);
    sampling::g_config.showCPUTemp = sampling::g_config.showGPUTemp = true;
    sampling::UpdateAllMetrics();
    assert(samples == 1 && sampling::g_metrics.cpuTemp == 61.5 && sampling::g_metrics.gpuTemp == 53);
    sampling::g_config.useLibreHardware = false;
    sampling::UpdateAllMetrics();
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
    auto details = ReadHardwareDetails(true,true);
    assert(details.health == -1 || (details.health >= 0 && details.health <= 100));
    assert(details.vram >= -1 && details.gpuClock >= -1 && details.cpuPower >= -1 && details.fan >= -1);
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
    gpu.Add(L"invalid", 0);
    assert(gpu.Usage() == -1);
    gpu.Add(L"pid_1_luid_0x0_0x1_phys_0_eng_0_engtype_3D", 0);
    gpu.Add(L"pid_2_luid_0x0_0x1_phys_0_eng_1_engtype_Copy", 0);
    assert(gpu.Usage() == 0);
    gpu.Reset();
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
    assert(ui::ShowTrayMenu(host, {26, 300, 54, 330}, TaskbarEdge::Bottom, THEME_DARK, false) == ID_TRAY_SETTINGS);
    assert(ui::ShowTrayMenu(host, {26, 0, 54, 30}, TaskbarEdge::Top, THEME_LIGHT, true) == ID_TRAY_TASKMGR);
    assert(ui::ShowTrayMenu(host, {0, 280, 30, 320}, TaskbarEdge::Left, THEME_AUTO, false) == 0);
    assert(ui::ShowTrayMenu(host, {600, 280, 630, 320}, TaskbarEdge::Right, THEME_AUTO, false) == 0 && trayMenus == 4);
    assert(!dashboardSampling);
    CheckThemeEditor(wc.hInstance, host);
    CheckUnsavedSettings(wc.hInstance, host);
    CheckLayoutSettings(wc.hInstance, host);
    CheckOptions(wc.hInstance,host);
    CheckExtraSettings(wc.hInstance,host);
    assert(InitMetrics(host) && InitMetrics(host));
    g_config.targetDrive[0] = L'D';
    OpenSettingsWindow(wc.hInstance, host);
    assert(g_hSettingsWnd);
    Click(GetDlgItem(g_hSettingsWnd, 1200));
    Click(GetDlgItem(g_hSettingsWnd, IDC_BTN_DEFAULTS));
    assert(g_hSettingsWnd && dashboardSampling && g_config.targetDrive[0] == L'D');
    wchar_t draftDrive[32];
    assert(GetDlgItemTextW(g_hSettingsWnd, IDC_COMBO_DRIVE, draftDrive, _countof(draftDrive)) && draftDrive[0] == L'C');
    {
        std::lock_guard<std::mutex> lock(sampling::g_mutex);
        assert(sampling::g_pendingConfig.targetDrive[0] == L'D' && sampling::g_pendingConfig.showCPUTemp);
        assert(sampling::g_pendingConfig.Shown(Series::CpuClock));
    }
    CloseSettingsWindow();
    g_config.targetDrive[0] = L'C';
    OpenSettingsWindow(wc.hInstance, host);
    HWND metrics = FindWindowExW(g_hSettingsWnd, NULL, L"BUTTON", L"Metrics");
    HWND position = FindWindowExW(g_hSettingsWnd, NULL, L"BUTTON", L"Position");
    assert(metrics && position);
    HWND dashboard = FindWindowExW(g_hSettingsWnd, NULL, L"BUTTON", L"Dashboard");
    SetFocus(dashboard);
    MSG firstKey = {dashboard, WM_KEYDOWN, VK_DOWN};
    assert(IsDialogMessageW(g_hSettingsWnd, &firstKey));
    assert(GetFocus() == metrics && IsWindowVisible(GetDlgItem(g_hSettingsWnd, IDC_CHK_NET)));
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
        suggested.bottom = suggested.top + MulDiv(424, dpi, 96) + frameHeight;
        SendMessageW(g_hSettingsWnd, WM_DPICHANGED, MAKEWPARAM(dpi, dpi), reinterpret_cast<LPARAM>(&suggested));
        CheckSettingsPages(g_hSettingsWnd, dpi);
        g_taskbarEdge = TaskbarEdge::Right;
        SendMessageW(g_hSettingsWnd, WM_TASKBAR_SYNC, 0, 0);
        CheckSettingsPages(g_hSettingsWnd, dpi);
        g_taskbarEdge = TaskbarEdge::Bottom;
        SendMessageW(g_hSettingsWnd, WM_TASKBAR_SYNC, 0, 0);
        suggested.bottom = suggested.top + MulDiv(560, dpi, 96) + frameHeight;
        SendMessageW(g_hSettingsWnd, WM_DPICHANGED, MAKEWPARAM(dpi, dpi), reinterpret_cast<LPARAM>(&suggested));
        CheckSettingsPages(g_hSettingsWnd, dpi);
        CheckTemperatureLayout(g_hSettingsWnd, dpi);
    }
    sensorScenario = 1;
    assert(RequestHardwareSensorRefresh());
    // A regular sample can finish while the explicit refresh is still pending.
    WaitFor([&] { return GetHardwareSensorStatus().temperatures.cpu == 93 && GetLatestMetrics().cpuTemp == 93; });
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
    WaitFor([&] { return GetHardwareSensorStatus().temperatures.cpu == 81.4 && GetLatestMetrics().cpuTemp == 81.4; });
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
