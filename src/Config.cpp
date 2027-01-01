#include "Config.h"
#include <string_view>
#include <tuple>

MonitorConfig g_config;
int g_curWidth = 430;
int g_monitorHeight = 36;
int g_autoProfile = -1, g_effectiveRate = 0, g_lastPage = 8;
bool g_fullscreenHidden = false;

bool Automation::Valid() const {
    if (adaptive>1 || hideFullscreen>1 || minimizeToTray>1 || idleSeconds<5 || idleSeconds>3600 || toggle==cycle) return false;
    for (auto ms : {gameMs,idleMs,batteryMs}) if (ms<100 || ms>10000) return false;
    for (auto p : profiles) if (p < -1 || p >= 3) return false;
    for (auto& apps : appNames) if (apps[_countof(apps)-1] || wcspbrk(apps,L"/\\:*?\"<>|\r\n")) return false;
    for (auto code : {toggle,cycle}) {
        unsigned key = LOBYTE(code), mod=HIBYTE(code);
        if (code > 0xffff || !(mod&(HOTKEYF_CONTROL|HOTKEYF_ALT)) || mod > 7 ||
            !((key >= 'A' && key <= 'Z') || (key >= '0' && key <= '9') || (key >= VK_F1 && key <= VK_F11))) return false;
    }
    return true;
}

bool Automation::operator==(const Automation& b) const {
    for (int i=0;i<3;++i) if (wcscmp(appNames[i],b.appNames[i])) return false;
    return std::tie(adaptive,hideFullscreen,minimizeToTray,gameMs,idleMs,batteryMs,idleSeconds,profiles,toggle,cycle) ==
           std::tie(b.adaptive,b.hideFullscreen,b.minimizeToTray,b.gameMs,b.idleMs,b.batteryMs,b.idleSeconds,b.profiles,b.toggle,b.cycle);
}

int Automation::Profile(const wchar_t* app,bool gaming,bool fullscreen,int ac) const {
    if (app && *app) for (int i=0;i<3;++i) {
        std::wstring_view list(appNames[i]);
        while (!list.empty()) {
            size_t sep=list.find(L';');
            auto name=list.substr(0,sep);
            while (!name.empty() && name.front()==L' ') name.remove_prefix(1);
            while (!name.empty() && name.back()==L' ') name.remove_suffix(1);
            if (name.size()==wcslen(app) && !_wcsnicmp(name.data(),app,name.size())) return i;
            if (sep==list.npos) break;
            list.remove_prefix(sep+1);
        }
    }
    if (gaming && profiles[0]>=0) return profiles[0];
    if (fullscreen && profiles[3]>=0) return profiles[3];
    if (ac==0 && profiles[2]>=0) return profiles[2];
    if (ac==1 && profiles[1]>=0) return profiles[1];
    return profiles[4];
}

MonitorConfig MonitoringConfig() {
    auto c = g_config;
    if (g_autoProfile >= 0) ApplyProfileToConfig(c,g_autoProfile);
    if (g_effectiveRate) c.refreshRateMs = g_effectiveRate;
    return c;
}

#define CONFIG_KEY CONFIG_REGISTRY_KEY
#define RUN_KEY    L"Software\\Microsoft\\Windows\\CurrentVersion\\Run"
#define APPROVED_KEY L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\StartupApproved\\Run"
#define APP_NAME   L"TaskbarMonitor"
static constexpr wchar_t TemperatureModeValue[] = L"TemperatureMode";

void RememberPage(int page) {
    if (page == g_lastPage) return;
    g_lastPage = page;
    HKEY key;
    if (RegCreateKeyExW(HKEY_CURRENT_USER,CONFIG_KEY,0,nullptr,0,KEY_SET_VALUE,nullptr,&key,nullptr)==ERROR_SUCCESS) {
        RegSetValueExW(key,L"SettingsPage",0,REG_DWORD,(const BYTE*)&page,sizeof(page));
        RegCloseKey(key);
    }
}

static bool GetCurrentExecutablePath(wchar_t* outPath, DWORD pathCount) {
    DWORD length = GetModuleFileNameW(NULL, outPath, pathCount);
    return length > 0 && length < pathCount - 1;
}

static bool CommandUsesExecutable(const wchar_t* command, const wchar_t* executablePath) {
    if (!command || !executablePath) return false;

    while (*command == L' ' || *command == L'\t') command++;

    const wchar_t* pathStart = command;
    const wchar_t* pathEnd = command;
    if (*command == L'"') {
        pathStart = ++command;
        while (*command && *command != L'"') command++;
        pathEnd = command;
    } else {
        while (*command && *command != L' ' && *command != L'\t') command++;
        pathEnd = command;
    }

    if (pathEnd <= pathStart) return false;

    wchar_t parsedPath[MAX_PATH * 2] = { 0 };
    size_t pathLength = (size_t)(pathEnd - pathStart);
    if (pathLength >= _countof(parsedPath)) return false;
    wcsncpy_s(parsedPath, _countof(parsedPath), pathStart, pathLength);
    return _wcsicmp(parsedPath, executablePath) == 0;
}

struct RunEntryRead {
    bool accessible;
    bool present;
    bool matchesCurrentExecutable;
};

static RunEntryRead ReadRunEntry(const wchar_t* executablePath) {
    RunEntryRead result = { true, false, false };
    HKEY hKey = NULL;
    LONG openResult = RegOpenKeyExW(HKEY_CURRENT_USER, RUN_KEY, 0, KEY_READ, &hKey);
    if (openResult == ERROR_FILE_NOT_FOUND) return result;
    if (openResult != ERROR_SUCCESS) {
        result.accessible = false;
        return result;
    }

    wchar_t command[2048] = { 0 };
    DWORD type = 0;
    DWORD size = sizeof(command);
    LONG queryResult = RegQueryValueExW(hKey, APP_NAME, NULL, &type, (LPBYTE)command, &size);
    RegCloseKey(hKey);
    command[_countof(command) - 1] = L'\0';

    if (queryResult == ERROR_FILE_NOT_FOUND) return result;
    if (queryResult != ERROR_SUCCESS || (type != REG_SZ && type != REG_EXPAND_SZ) || size < sizeof(wchar_t)) {
        result.accessible = false;
        result.present = true;
        return result;
    }

    wchar_t expandedCommand[2048] = { 0 };
    const wchar_t* commandToCompare = command;
    if (type == REG_EXPAND_SZ) {
        DWORD expandedLength = ExpandEnvironmentStringsW(command, expandedCommand, _countof(expandedCommand));
        if (expandedLength == 0 || expandedLength > _countof(expandedCommand)) {
            result.accessible = false;
            result.present = true;
            return result;
        }
        commandToCompare = expandedCommand;
    }

    result.present = true;
    result.matchesCurrentExecutable = CommandUsesExecutable(commandToCompare, executablePath);
    return result;
}

struct ApprovalEntryRead {
    bool accessible;
    bool present;
    bool valid;
    bool policyManaged;
    BYTE state;
};

static ApprovalEntryRead ReadApprovalEntry() {
    ApprovalEntryRead result = { true, false, false, false, 0 };
    HKEY hKey = NULL;
    LONG openResult = RegOpenKeyExW(HKEY_CURRENT_USER, APPROVED_KEY, 0, KEY_READ, &hKey);
    if (openResult == ERROR_FILE_NOT_FOUND) return result;
    if (openResult != ERROR_SUCCESS) {
        result.accessible = false;
        return result;
    }

    BYTE value[32] = { 0 };
    DWORD type = 0;
    DWORD size = sizeof(value);
    LONG queryResult = RegQueryValueExW(hKey, APP_NAME, NULL, &type, value, &size);
    RegCloseKey(hKey);

    if (queryResult == ERROR_FILE_NOT_FOUND) return result;
    result.present = true;
    if (queryResult != ERROR_SUCCESS || type != REG_BINARY || size != 12) return result;

    result.valid = true;
    result.state = value[0];
    result.policyManaged = result.state == 0x08 || result.state == 0x09;
    return result;
}

static bool WriteApprovalState(BYTE state) {
    HKEY hKey = NULL;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, APPROVED_KEY, 0, NULL, 0, KEY_SET_VALUE, NULL, &hKey, NULL) != ERROR_SUCCESS) {
        return false;
    }

    BYTE value[12] = { state, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 };
    LONG result = RegSetValueExW(hKey, APP_NAME, 0, REG_BINARY, value, sizeof(value));
    RegCloseKey(hKey);
    return result == ERROR_SUCCESS;
}

static bool DeleteApprovalState() {
    HKEY hKey = NULL;
    LONG openResult = RegOpenKeyExW(HKEY_CURRENT_USER, APPROVED_KEY, 0, KEY_SET_VALUE, &hKey);
    if (openResult == ERROR_FILE_NOT_FOUND) return true;
    if (openResult != ERROR_SUCCESS) return false;

    LONG deleteResult = RegDeleteValueW(hKey, APP_NAME);
    RegCloseKey(hKey);
    return deleteResult == ERROR_SUCCESS || deleteResult == ERROR_FILE_NOT_FOUND;
}

void SetDefaults(MonitorConfig& config) {
    config = MonitorConfig{};
    config.showNet = config.showCPU = config.showGPU = true;
    config.showCPUTemp = config.showGPUTemp = true;
    config.showRAM = config.showDisk = config.showBattery = config.showUptime = true;
    wcscpy_s(config.targetDrive, L"C:\\");

    config.alignment    = ALIGN_LEFT;
    config.rowMode      = ROW_AUTO;
    config.offsetX      = 12;
    config.itemSpacing  = 10;
    config.showDividers = true;

    wcscpy_s(config.fontFamily, L"Segoe UI Variable Display");
    config.fontSize      = 8;
    config.fontWeight    = FW_SEMIBOLD;
    config.refreshRateMs = 1000;
    config.netUnit       = NET_UNIT_BITS;
    config.autoUpdate    = true;

    config.themeMode     = THEME_AUTO;
    config.transparentBg = true;
    config.autoContrast  = true;
    config.colLabel      = RGB(200, 205, 215);
    config.colValue      = RGB(255, 255, 255);
    config.colNetUp      = RGB(110, 240, 170);
    config.colNetDown    = RGB(115, 215, 255);
    config.colDivider    = RGB(80, 85, 95);
    config.colBackground = RGB(25, 25, 28);
}

void LoadConfig() {
    SetDefaults();
    g_config.runAtStartup = QueryAutostartStatus().status == AUTOSTART_ENABLED;

    HKEY hKey;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, CONFIG_KEY, 0, KEY_READ, &hKey) == ERROR_SUCCESS) {
        auto ReadDword = [&](const wchar_t* name, int& target) {
            DWORD val = 0, size = sizeof(DWORD), type = 0;
            if (RegQueryValueExW(hKey, name, NULL, &type, (LPBYTE)&val, &size) == ERROR_SUCCESS && type == REG_DWORD && size == sizeof(DWORD)) {
                target = (int)val;
            }
        };
        auto ReadBool = [&](const wchar_t* name, bool& target) {
            DWORD val = 0, size = sizeof(DWORD), type = 0;
            if (RegQueryValueExW(hKey, name, NULL, &type, (LPBYTE)&val, &size) == ERROR_SUCCESS && type == REG_DWORD && size == sizeof(DWORD)) {
                target = (val != 0);
            }
        };
        auto ReadColor = [&](const wchar_t* name, COLORREF& target) {
            DWORD val = 0, size = sizeof(DWORD), type = 0;
            if (RegQueryValueExW(hKey, name, NULL, &type, (LPBYTE)&val, &size) == ERROR_SUCCESS && type == REG_DWORD && size == sizeof(DWORD)) {
                target = (COLORREF)val;
            }
        };

        ReadBool(L"ShowNet", g_config.showNet);
        ReadBool(L"ShowCPU", g_config.showCPU);
        ReadBool(L"ShowCPUTemp", g_config.showCPUTemp);
        ReadBool(L"ShowGPU", g_config.showGPU);
        ReadBool(L"ShowGPUTemp", g_config.showGPUTemp);
        ReadBool(L"ShowRAM", g_config.showRAM);
        ReadBool(L"ShowDisk", g_config.showDisk);
        ReadBool(L"ShowBattery", g_config.showBattery);
        ReadBool(L"ShowUptime", g_config.showUptime);
        auto readBinary = [&](const wchar_t* name, auto& value) {
            auto copy = value;
            DWORD size = sizeof(copy), type = 0;
            if (RegQueryValueExW(hKey, name, nullptr, &type, (BYTE*)&copy, &size) == ERROR_SUCCESS &&
                type == REG_BINARY && size == sizeof(copy)) { value = copy; return true; }
            return false;
        };
        // Earlier builds stored nine groups; expand the three paired readings in place.
        using Groups = std::array<DWORD, 9>;
        auto expand = [](const Groups& groups) {
            if (!ValidOrder(groups)) return defaultOrder;
            constexpr DWORD first[] = {Series::Upload, Series::Cpu, Series::Gpu, Series::Ram, Series::Battery,
                Series::CpuTemp, Series::GpuTemp, Series::DiskActivity, Series::Uptime};
            ReadingOrder result = defaultOrder;
            int n = 0;
            for (auto id : groups) {
                result[n++] = first[id];
                if (id == 0 || id == 3 || id == 7) result[n++] = first[id]+1;
            }
            return result;
        };
        Groups oldOrder{};
        using PreviousOrder = std::array<DWORD, 12>;
        PreviousOrder previousOrder{};
        if (!readBinary(L"ReadingOrderV3", g_config.order)) {
            if (readBinary(L"ReadingOrderV2", previousOrder)) {
                if (ValidOrder(previousOrder)) std::copy(previousOrder.begin(), previousOrder.end(), g_config.order.begin());
            } else if (readBinary(L"ReadingOrder", oldOrder)) g_config.order = expand(oldOrder);
        }
        if (!ValidOrder(g_config.order)) g_config.order = defaultOrder;
        const auto defaults = g_config.profiles;
        struct OldProfile { DWORD visible, rows, interval; Groups order; };
        std::array<OldProfile, 3> old{};
        struct PreviousProfile { DWORD visible, rows, interval; PreviousOrder order; };
        std::array<PreviousProfile, 3> previous{};
        if (!readBinary(L"ProfilesV3", g_config.profiles)) {
            if (readBinary(L"ProfilesV2", previous)) {
                for (size_t i = 0; i < previous.size(); ++i) {
                    const auto& p = previous[i];
                    if (!ValidOrder(p.order)) continue;
                    g_config.profiles[i] = {p.visible, p.rows, p.interval};
                    std::copy(p.order.begin(), p.order.end(), g_config.profiles[i].order.begin());
                }
            } else if (readBinary(L"ProfilesV1", old)) {
                for (size_t i = 0; i < old.size(); ++i)
                    g_config.profiles[i] = {old[i].visible, old[i].rows, old[i].interval, expand(old[i].order)};
            }
        }
        for (size_t i = 0; i < defaults.size(); ++i)
            if (!g_config.profiles[i].Valid()) g_config.profiles[i] = defaults[i];
        ReadDword(L"ActiveProfile", g_config.activeProfile);
        if (g_config.activeProfile < -1 || g_config.activeProfile >= 3) g_config.activeProfile = -1;
        std::array<int, 4> oldAlerts{};
        if (!readBinary(L"AlertLimitsV2", g_config.alerts) && readBinary(L"AlertLimits", oldAlerts))
            std::copy(oldAlerts.begin(), oldAlerts.end(), g_config.alerts.begin());
        for (size_t i = 0; i < g_config.alerts.size(); ++i)
            if (g_config.alerts[i] < 0 || g_config.alerts[i] > Alert::maximum[i]) g_config.alerts[i] = 0;
        // Older profiles shared the current alert limits. Keep those limits on first switch.
        if (!readBinary(L"ProfileAlertsV1", g_config.profileAlerts))
            g_config.profileAlerts.fill(g_config.alerts);
        for (auto& limits : g_config.profileAlerts)
            for (size_t i = 0; i < limits.size(); ++i)
                if (limits[i] < 0 || limits[i] > Alert::maximum[i]) limits[i] = 0;
        ReadDword(L"AlertCooldownSec", g_config.alertCooldownSec);
        ReadDword(L"HistoryMinutes", g_config.historyMinutes);
        int range = g_config.historyMinutes;
        if (range != 1 && range != 5 && range != 15 && range != 60) g_config.historyMinutes = 1;
        readBinary(L"SelectionV1", g_config.selection);
        g_config.selection &= Series::all;
        readBinary(L"AppearanceV1", g_config.appearance);
        ReadDword(L"SettingsPage",g_lastPage);
        if (readBinary(L"AutomationV1",g_config.automation) && !g_config.automation.Valid()) g_config.automation = {};
        if (readBinary(L"VisualOptionsV1", g_config.visuals) && !g_config.visuals.Valid()) g_config.visuals = {};
        auto& a = g_config.appearance;
        if (a.mode < Classic || a.mode > Rotating) a.mode = Classic;
        if (a.rotationSec < 1 || a.rotationSec > 300) a.rotationSec = 5;
        for (auto& r : a.reading) {
            r.label[_countof(r.label)-1] = 0;
            if (r.decimals < -1 || r.decimals > 3 || r.labelMode < 0 || r.labelMode > 3 || r.warning < 0 ||
                (r.color != CLR_INVALID && r.color > 0xffffff)) r = {};
        }
        readBinary(L"AlertRulesV1", g_config.rules);
        auto& rules = g_config.rules;
        if (rules.sustain < 0 || rules.sustain > 3600) rules.sustain = 0;
        if (rules.quietStart < 0 || rules.quietEnd < 0 || rules.quietStart >= 1440 || rules.quietEnd >= 1440)
            rules.quietStart = rules.quietEnd = 0;
        for (int i = 0; i < Alert::Count; ++i) {
            auto validate = [i](int& limit) { if (limit < 0 || limit > Alert::maximum[i]) limit = 0; };
            validate(rules.critical[i]);
            for (auto& p : g_config.profiles) validate(p.critical[i]);
        }
        if (g_config.alertCooldownSec < 0 || g_config.alertCooldownSec > 3600) g_config.alertCooldownSec = 60;

        ReadDword(L"Alignment", g_config.alignment);
        ReadDword(L"RowMode", g_config.rowMode);
        ReadDword(L"OffsetX", g_config.offsetX);
        ReadDword(L"OffsetY", g_config.offsetY);
        ReadDword(L"ItemSpacing", g_config.itemSpacing);
        ReadBool(L"ShowDividers", g_config.showDividers);

        ReadDword(L"FontSize", g_config.fontSize);
        ReadDword(L"FontWeight", g_config.fontWeight);
        ReadDword(L"RefreshRate", g_config.refreshRateMs);
        ReadDword(L"NetUnit", g_config.netUnit);
        ReadBool(L"ClickThrough", g_config.clickThrough);
        ReadBool(L"UseLibreHardware", g_config.useLibreHardware);
        int temperatureMode = -1;
        ReadDword(TemperatureModeValue, temperatureMode);
        if (temperatureMode == 0 || temperatureMode == 1) {
            g_config.useLibreHardware = temperatureMode == 1;
            g_config.temperatureChoiceMade = true;
        }
        ReadBool(L"AutoUpdate", g_config.autoUpdate);
        ReadBool(L"HotkeysEnabled", g_config.hotkeysEnabled);

        ReadDword(L"ThemeMode", g_config.themeMode);
        ReadDword(L"SettingsTheme", g_config.settingsTheme);
        ReadBool(L"ThemeSettingsUi", g_config.themeSettingsUi);
        ReadBool(L"TransparentBg", g_config.transparentBg);
        ReadBool(L"AutoContrast", g_config.autoContrast);
        ReadColor(L"ColLabel", g_config.colLabel);
        ReadColor(L"ColValue", g_config.colValue);
        ReadColor(L"ColNetUp", g_config.colNetUp);
        ReadColor(L"ColNetDown", g_config.colNetDown);
        ReadColor(L"ColDivider", g_config.colDivider);
        ReadColor(L"ColBg", g_config.colBackground);

        auto ReadString = [&](const wchar_t* name, wchar_t* target, DWORD capacity) {
            DWORD type = 0, size = capacity * sizeof(wchar_t);
            wchar_t buffer[128] = {};
            if (RegQueryValueExW(hKey, name, NULL, &type, (LPBYTE)buffer, &size) == ERROR_SUCCESS &&
                type == REG_SZ && size >= sizeof(wchar_t) && size <= capacity * sizeof(wchar_t) &&
                size % sizeof(wchar_t) == 0 && buffer[size / sizeof(wchar_t) - 1] == L'\0') {
                wcscpy_s(target, capacity, buffer);
            }
        };
        ReadString(L"TargetDrive", g_config.targetDrive, 8);
        ReadString(L"FontFamily", g_config.fontFamily, 64);
        ReadString(L"Display", g_config.display, CCHDEVICENAME);
        ReadString(L"NetAdapter", g_config.netAdapter, _countof(g_config.netAdapter));
        for (int i = 0; i < 3; ++i) {
            wchar_t key[20];
            swprintf_s(key, L"ProfileName%d", i);
            ReadString(key, g_config.profileNames[i], _countof(g_config.profileNames[i]));
            if (!g_config.profileNames[i][0])
                wcscpy_s(g_config.profileNames[i], defaultProfileNames[i]);
        }

        RegCloseKey(hKey);
    }
    if (g_config.alignment < ALIGN_LEFT || g_config.alignment > ALIGN_CUSTOM) g_config.alignment = ALIGN_LEFT;
    if (g_config.rowMode < ROW_AUTO || g_config.rowMode > ROW_TWO) g_config.rowMode = ROW_AUTO;
    if (g_config.netUnit < NET_UNIT_BYTES || g_config.netUnit > NET_UNIT_BITS) g_config.netUnit = NET_UNIT_BITS;
    if (g_config.themeMode < THEME_AUTO || g_config.themeMode > THEME_CUSTOM) g_config.themeMode = THEME_AUTO;
    if (g_config.settingsTheme < 0 || g_config.settingsTheme > 2) g_config.settingsTheme = 0;
    if (g_config.itemSpacing < 0 || g_config.itemSpacing > 100) g_config.itemSpacing = 10;
    if (g_config.fontSize < 1 || g_config.fontSize > 24) g_config.fontSize = 8;
    if (g_config.refreshRateMs < 100 || g_config.refreshRateMs > 10000) g_config.refreshRateMs = 1000;
    if (g_config.targetDrive[0] < L'A' || g_config.targetDrive[0] > L'Z' ||
        wcscmp(g_config.targetDrive + 1, L":\\") != 0) wcscpy_s(g_config.targetDrive, L"C:\\");
}

void SaveTemperatureChoice(bool useSensors, HWND owner) {
    g_config.useLibreHardware = useSensors;
    g_config.temperatureChoiceMade = true;
    DWORD mode = useSensors ? 1 : 0;
    if (RegSetKeyValueW(HKEY_CURRENT_USER, CONFIG_KEY, TemperatureModeValue, REG_DWORD, &mode, sizeof(mode)) != ERROR_SUCCESS)
        MessageBoxW(owner, L"Your temperature choice applies for this session, but could not be saved.",
                    L"TaskbarMonitor", MB_OK | MB_ICONWARNING);
}

bool SaveConfig(HWND owner, const wchar_t* customThemes) {
    HKEY hKey = NULL;
    LONG error = RegCreateKeyExW(HKEY_CURRENT_USER, CONFIG_KEY, 0, NULL, 0, KEY_WRITE, NULL, &hKey, NULL);
    if (error == ERROR_SUCCESS) {
        auto WriteValue = [&](const wchar_t* name, DWORD type, const BYTE* value, DWORD size) {
            LONG result = RegSetValueExW(hKey, name, 0, type, value, size);
            if (error == ERROR_SUCCESS) error = result;
        };
        auto WriteDword = [&](const wchar_t* name, DWORD val) {
            WriteValue(name, REG_DWORD, (const BYTE*)&val, sizeof(DWORD));
        };
        auto WriteBool = [&](const wchar_t* name, bool val) {
            WriteDword(name, val ? 1 : 0);
        };

        WriteBool(L"ShowNet", g_config.showNet);
        WriteBool(L"ShowCPU", g_config.showCPU);
        WriteBool(L"ShowCPUTemp", g_config.showCPUTemp);
        WriteBool(L"ShowGPU", g_config.showGPU);
        WriteBool(L"ShowGPUTemp", g_config.showGPUTemp);
        WriteBool(L"ShowRAM", g_config.showRAM);
        WriteBool(L"ShowDisk", g_config.showDisk);
        WriteBool(L"ShowBattery", g_config.showBattery);
        WriteBool(L"ShowUptime", g_config.showUptime);
        WriteValue(L"ReadingOrderV3", REG_BINARY, (const BYTE*)&g_config.order, sizeof(g_config.order));
        WriteValue(L"ProfilesV3", REG_BINARY, (const BYTE*)&g_config.profiles, sizeof(g_config.profiles));
        WriteValue(L"SelectionV1", REG_BINARY, (const BYTE*)&g_config.selection, sizeof(g_config.selection));
        WriteValue(L"AppearanceV1", REG_BINARY, (const BYTE*)&g_config.appearance, sizeof(g_config.appearance));
        WriteValue(L"AutomationV1",REG_BINARY,(const BYTE*)&g_config.automation,sizeof(g_config.automation));
        WriteValue(L"VisualOptionsV1", REG_BINARY, (const BYTE*)&g_config.visuals, sizeof(g_config.visuals));
        WriteValue(L"AlertRulesV1", REG_BINARY, (const BYTE*)&g_config.rules, sizeof(g_config.rules));
        WriteDword(L"HistoryMinutes", g_config.historyMinutes);
        WriteValue(L"ProfileAlertsV1", REG_BINARY, (const BYTE*)&g_config.profileAlerts, sizeof(g_config.profileAlerts));
        WriteDword(L"ActiveProfile", (DWORD)g_config.activeProfile);
        for (int i = 0; i < 3; ++i) {
            wchar_t key[20];
            swprintf_s(key, L"ProfileName%d", i);
            WriteValue(key, REG_SZ, (const BYTE*)g_config.profileNames[i],
                       (DWORD)((wcslen(g_config.profileNames[i]) + 1) * sizeof(wchar_t)));
        }
        WriteValue(L"AlertLimitsV2", REG_BINARY, (const BYTE*)&g_config.alerts, sizeof(g_config.alerts));
        WriteDword(L"AlertCooldownSec", (DWORD)g_config.alertCooldownSec);
        WriteValue(L"Display", REG_SZ, (const BYTE*)g_config.display, (DWORD)((wcslen(g_config.display)+1)*sizeof(wchar_t)));
        WriteValue(L"NetAdapter", REG_SZ, (const BYTE*)g_config.netAdapter, (DWORD)((wcslen(g_config.netAdapter)+1)*sizeof(wchar_t)));

        WriteDword(L"Alignment", (DWORD)g_config.alignment);
        WriteDword(L"RowMode", (DWORD)g_config.rowMode);
        WriteDword(L"OffsetX", (DWORD)g_config.offsetX);
        WriteDword(L"OffsetY", (DWORD)g_config.offsetY);
        WriteDword(L"ItemSpacing", (DWORD)g_config.itemSpacing);
        WriteBool(L"ShowDividers", g_config.showDividers);

        WriteDword(L"FontSize", (DWORD)g_config.fontSize);
        WriteDword(L"FontWeight", (DWORD)g_config.fontWeight);
        WriteDword(L"RefreshRate", (DWORD)g_config.refreshRateMs);
        WriteDword(L"NetUnit", (DWORD)g_config.netUnit);
        WriteBool(L"ClickThrough", g_config.clickThrough);
        if (g_config.temperatureChoiceMade) {
            WriteBool(TemperatureModeValue, g_config.useLibreHardware);
            WriteBool(L"UseLibreHardware", g_config.useLibreHardware);
        }
        WriteBool(L"AutoUpdate", g_config.autoUpdate);
        WriteBool(L"HotkeysEnabled", g_config.hotkeysEnabled);

        WriteDword(L"ThemeMode", (DWORD)g_config.themeMode);
        WriteDword(L"SettingsTheme", (DWORD)g_config.settingsTheme);
        WriteBool(L"ThemeSettingsUi", g_config.themeSettingsUi);
        WriteBool(L"TransparentBg", g_config.transparentBg);
        WriteBool(L"AutoContrast", g_config.autoContrast);
        WriteDword(L"ColLabel", (DWORD)g_config.colLabel);
        WriteDword(L"ColValue", (DWORD)g_config.colValue);
        WriteDword(L"ColNetUp", (DWORD)g_config.colNetUp);
        WriteDword(L"ColNetDown", (DWORD)g_config.colNetDown);
        WriteDword(L"ColDivider", (DWORD)g_config.colDivider);
        WriteDword(L"ColBg", (DWORD)g_config.colBackground);

        WriteValue(L"TargetDrive", REG_SZ, (const BYTE*)g_config.targetDrive, (DWORD)((wcslen(g_config.targetDrive) + 1) * sizeof(wchar_t)));
        WriteValue(L"FontFamily", REG_SZ, (const BYTE*)g_config.fontFamily, (DWORD)((wcslen(g_config.fontFamily) + 1) * sizeof(wchar_t)));
        if (customThemes && error == ERROR_SUCCESS)
            WriteValue(L"CustomThemesV1", REG_SZ, (const BYTE*)customThemes, DWORD((wcslen(customThemes)+1)*sizeof(wchar_t)));

        LONG result = RegCloseKey(hKey);
        if (error == ERROR_SUCCESS) error = result;
    }
    if (error == ERROR_SUCCESS) return true;
    wchar_t detail[256] = {}, message[640] = {};
    FormatMessageW(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, NULL,
                   error, 0, detail, _countof(detail), NULL);
    swprintf_s(message, L"Settings could not be fully saved. Some values may already have been written.\n\n"
                       L"Check permissions for HKCU\\Software\\TaskbarMonitor and try Apply again.\n\n"
                       L"Windows error %ld: %ls", error, detail);
    MessageBoxW(owner, message, L"TaskbarMonitor Settings", MB_OK | MB_ICONWARNING);
    return false;
}

bool IsAutostartEnabled() {
    return QueryAutostartStatus().status == AUTOSTART_ENABLED;
}

AutostartInfo QueryAutostartStatus() {
    AutostartInfo info = { AUTOSTART_UNAVAILABLE, false, false, false };
    wchar_t exePath[MAX_PATH * 2] = { 0 };
    if (!GetCurrentExecutablePath(exePath, _countof(exePath))) return info;

    RunEntryRead runEntry = ReadRunEntry(exePath);
    if (!runEntry.accessible) return info;
    if (!runEntry.present) {
        info.status = AUTOSTART_NOT_CONFIGURED;
        return info;
    }

    info.hasRunEntry = true;
    if (!runEntry.matchesCurrentExecutable) {
        info.status = AUTOSTART_OTHER_PATH;
        return info;
    }

    ApprovalEntryRead approval = ReadApprovalEntry();
    if (!approval.accessible || (approval.present && !approval.valid)) return info;

    info.hasApprovalEntry = approval.present;
    info.isPolicyManaged = approval.policyManaged;
    if (!approval.present || approval.state == 0x02 || approval.state == 0x06) {
        info.status = AUTOSTART_ENABLED;
    } else if (approval.state == 0x03 || approval.state == 0x07) {
        info.status = AUTOSTART_DISABLED_BY_SYSTEM;
    }
    return info;
}

bool SetAutostart(bool enable) {
    if (enable) {
        wchar_t exePath[MAX_PATH * 2] = { 0 };
        if (!GetCurrentExecutablePath(exePath, _countof(exePath))) return false;
        wchar_t command[_countof(exePath) + _countof(L"\"\" --autostart")];
        int length = swprintf_s(command, _countof(command), L"\"%ls\" --autostart", exePath);
        if (length < 0) return false;

        HKEY hKey = NULL;
        if (RegCreateKeyExW(HKEY_CURRENT_USER, RUN_KEY, 0, NULL, 0, KEY_SET_VALUE, NULL, &hKey, NULL) != ERROR_SUCCESS) {
            return false;
        }

        DWORD byteCount = (DWORD)((length + 1) * sizeof(wchar_t));
        LONG writeResult = RegSetValueExW(hKey, APP_NAME, 0, REG_SZ, (const BYTE*)command, byteCount);
        RegCloseKey(hKey);
        if (writeResult != ERROR_SUCCESS) return false;

        if (!WriteApprovalState(0x02)) return false;
        return QueryAutostartStatus().status == AUTOSTART_ENABLED;
    }

    bool success = true;
    HKEY hKey = NULL;
    LONG openResult = RegOpenKeyExW(HKEY_CURRENT_USER, RUN_KEY, 0, KEY_SET_VALUE, &hKey);
    if (openResult == ERROR_SUCCESS) {
        LONG deleteResult = RegDeleteValueW(hKey, APP_NAME);
        success = deleteResult == ERROR_SUCCESS || deleteResult == ERROR_FILE_NOT_FOUND;
        RegCloseKey(hKey);
    } else if (openResult != ERROR_FILE_NOT_FOUND) {
        success = false;
    }

    if (!DeleteApprovalState()) success = false;
    return success && QueryAutostartStatus().status == AUTOSTART_NOT_CONFIGURED;
}
