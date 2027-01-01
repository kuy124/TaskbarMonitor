#pragma once
#include "Common.h"
#include <array>
#include <string>

#define CONFIG_REGISTRY_KEY L"Software\\TaskbarMonitor"

enum TaskbarAlignment {
    ALIGN_LEFT = 0,
    ALIGN_RIGHT = 1,
    ALIGN_CENTER = 2,
    ALIGN_CUSTOM = 3
};

enum RowMode { ROW_AUTO = 0, ROW_ONE = 1, ROW_TWO = 2 };

enum ThemeMode {
    THEME_AUTO = 0,
    THEME_DARK = 1,
    THEME_LIGHT = 2,
    THEME_CUSTOM = 3
};

enum NetUnit {
    NET_UNIT_BYTES = 0, // KB/s, MB/s
    NET_UNIT_BITS = 1   // Kbps, Mbps
};

namespace Series {
enum Id { Cpu, Gpu, CpuTemp, GpuTemp, Upload, Download, Ram, Used, DiskActivity, FreeSpace, Battery, Uptime,
    CpuClock, DiskRead, DiskWrite, Latency, Received, Sent, Remaining, Wifi, Vram, GpuClock, CpuPower, GpuPower,
    Fan, SsdTemp, Discharge, Health, Count };
static_assert(Count < 32);
inline constexpr DWORD base = (1u << CpuClock) - 1, all = (1u << Count) - 1;
inline constexpr DWORD bit(int id) { return 1u << id; }
inline constexpr DWORD pairs = bit(Upload) | bit(Download) | bit(Ram) | bit(Used) | bit(DiskActivity) | bit(FreeSpace);
inline constexpr const wchar_t* titles[] = {L"CPU usage", L"GPU usage", L"CPU temperature", L"GPU temperature",
    L"Upload", L"Download", L"Memory", L"Memory used", L"Disk activity", L"Free space", L"Battery", L"Uptime",
    L"CPU clock", L"Disk read", L"Disk write", L"Gateway latency", L"Data received", L"Data sent", L"Battery time left",
    L"Wi-Fi signal", L"GPU memory used", L"GPU clock", L"CPU power", L"GPU power", L"GPU fan", L"SSD temperature",
    L"Battery discharge", L"Battery health"};
inline constexpr const wchar_t* labels[] = {L"CPU",L"GPU",L"CPU",L"GPU",L"Up",L"Down",L"RAM",L"Used",L"Disk",L"Free",L"Bat",L"Up time",
    L"CPU",L"Read",L"Write",L"Ping",L"Rx",L"Tx",L"Left",L"Wi-Fi",L"VRAM",L"GPU",L"CPU",L"GPU",L"Fan",L"SSD",L"Drain",L"Health"};
inline constexpr const wchar_t* units[] = {L"%",L"%",L"\u00b0C",L"\u00b0C",L"B/s",L"B/s",L"%",L"GB",L"%",L"GB",L"%",L"s",
    L"GHz",L"B/s",L"B/s",L"ms",L"MB",L"MB",L"s",L"%",L"GB",L"MHz",L"W",L"W",L"RPM",L"\u00b0C",L"W",L"%"};
static_assert(_countof(labels) == Count && _countof(titles) == Count && _countof(units) == Count);
inline constexpr bool Temperature(int id) { return id == CpuTemp || id == GpuTemp || id == SsdTemp; }
}
namespace Alert {
enum Id { Cpu, Gpu, CpuTemp, GpuTemp, Ram, DiskFree, Battery, Count };
inline constexpr const wchar_t* titles[] = {L"CPU usage", L"GPU usage", L"CPU temperature", L"GPU temperature",
    L"Memory usage", L"Disk free space", L"Battery level"};
inline constexpr const wchar_t* units[] = {L"%", L"%", L"\u00b0C", L"\u00b0C", L"%", L" GB", L"%"};
inline constexpr int maximum[] = {100, 100, 150, 150, 100, 10000, 100};
inline constexpr bool lowThreshold(size_t id) { return id == DiskFree || id == Battery; }
inline constexpr int series[] = {Series::Cpu,Series::Gpu,Series::CpuTemp,Series::GpuTemp,Series::Ram,Series::FreeSpace,Series::Battery};
struct Rules {
    std::array<int, Count> critical{};
    int sustain = 0, quietStart = 0, quietEnd = 0;
    DWORD recovery = 0, sensorLoss = 0;
    bool Quiet(int minute) const {
        return quietStart <= quietEnd ? minute >= quietStart && minute < quietEnd : minute >= quietStart || minute < quietEnd;
    }
};
}
enum DisplayMode { Classic, Compact, MiniGraphs, Rotating };
struct ReadingStyle {
    wchar_t label[13]{};
    COLORREF color = CLR_INVALID;
    int decimals = -1, labelMode = 0, warning = 0;
    DWORD hideUnits = 0, low = 0;
};
struct Appearance {
    std::array<ReadingStyle, Series::Count> reading{};
    int mode = Classic, rotationSec = 5;
    DWORD fahrenheit = 0, tooltips = 1;
};

struct ColorScale {
    COLORREF label = CLR_INVALID;
    DWORD enabled = 0;
    std::array<int,3> limits{50,75,90};
    std::array<COLORREF,4> colors{RGB(56,180,102),RGB(240,198,45),RGB(241,134,46),RGB(226,66,63)};
    COLORREF At(double value) const {
        return colors[(value >= limits[0]) + (value >= limits[1]) + (value >= limits[2])];
    }
    bool Valid() const {
        if ((label != CLR_INVALID && label > 0xffffff) || enabled > 1 || limits[0] < 0 ||
            limits[0] >= limits[1] || limits[1] >= limits[2]) return false;
        for (auto color : colors) if (color > 0xffffff) return false;
        return true;
    }
    bool operator==(const ColorScale& b) const {
        return label == b.label && enabled == b.enabled && limits == b.limits && colors == b.colors;
    }
};

// Keep AppearanceV1 readable by older versions.
struct VisualOptions {
    DWORD favorites = 0, pinned = 0, opacity = 100, radius = 0, gradient = 0;
    std::array<ColorScale,Series::Count> scale{};
    bool Valid() const {
        if ((favorites | pinned) > Series::all || opacity > 100 || radius > 24 || gradient > 1) return false;
        for (const auto& s : scale) if (!s.Valid()) return false;
        return true;
    }
    bool operator==(const VisualOptions& b) const {
        return favorites == b.favorites && pinned == b.pinned && opacity == b.opacity && radius == b.radius &&
               gradient == b.gradient && scale == b.scale;
    }
};
using ReadingOrder = std::array<DWORD, Series::Count>;
inline constexpr ReadingOrder defaultOrder{Series::Upload, Series::Download, Series::Cpu, Series::Gpu,
    Series::CpuTemp, Series::GpuTemp, Series::Ram, Series::Used, Series::DiskActivity, Series::FreeSpace,
    Series::Battery, Series::Uptime, Series::CpuClock, Series::DiskRead, Series::DiskWrite, Series::Latency,
    Series::Received, Series::Sent, Series::Remaining, Series::Wifi, Series::Vram, Series::GpuClock, Series::CpuPower,
    Series::GpuPower, Series::Fan, Series::SsdTemp, Series::Discharge, Series::Health};
template<size_t N> inline bool ValidOrder(const std::array<DWORD,N>& order) {
    unsigned seen = 0;
    for (DWORD id : order) {
        if (id >= order.size() || (seen & (1u << id))) return false;
        seen |= 1u << id;
    }
    return true;
}

struct ReadingProfile {
    DWORD visible, rows, interval;
    ReadingOrder order = defaultOrder;
    DWORD selection = Series::base;
    std::array<int, Alert::Count> critical{};
    bool Valid() const {
        return visible < (1u << 9) && selection <= Series::all && rows <= ROW_TWO &&
               interval >= 100 && interval <= 10000 && ValidOrder(order);
    }
};
inline constexpr const wchar_t* defaultProfileNames[3] = {L"Gaming", L"Work", L"Battery saver"};

struct ThemePreset {
    const wchar_t* name;
    COLORREF divider, label, value, upload, download, background, accent;
};
inline constexpr ThemePreset themePresets[] = {
    {L"Sakura",            RGB(145,98,120),  RGB(242,190,210), RGB(255,244,248), RGB(255,158,196), RGB(255,212,178), RGB(38,22,32),  RGB(255,128,176)},
    {L"Cyberpunk",         RGB(108,40,92),   RGB(255,112,200), RGB(238,255,248), RGB(128,255,140), RGB(0,229,255),   RGB(16,12,26),  RGB(255,46,151)},
    {L"Catppuccin Mocha",  RGB(88,91,112),   RGB(186,194,222), RGB(205,214,244), RGB(166,227,161), RGB(137,180,250), RGB(30,30,46),  RGB(203,166,247)},
    {L"Nord",              RGB(76,86,106),   RGB(216,222,233), RGB(236,239,244), RGB(163,190,140), RGB(136,192,208), RGB(46,52,64),  RGB(136,192,208)},
    {L"Dracula",           RGB(68,71,90),    RGB(189,147,249), RGB(248,248,242), RGB(80,250,123),  RGB(139,233,253), RGB(40,42,54),  RGB(189,147,249)},
    {L"Amber Terminal",    RGB(112,72,12),   RGB(212,148,40),  RGB(255,191,64),  RGB(255,218,120), RGB(235,146,32),  RGB(22,14,4),   RGB(255,176,32)},
    {L"Green Terminal",    RGB(28,108,52),   RGB(92,204,120),  RGB(132,255,156), RGB(168,255,120), RGB(72,224,180),  RGB(8,20,12),   RGB(74,246,112)},
};

struct Automation {
    DWORD adaptive = 0, hideFullscreen = 0, minimizeToTray = 0;
    int gameMs = 500, idleMs = 5000, batteryMs = 10000, idleSeconds = 120;
    std::array<int,5> profiles{-1,-1,-1,-1,-1}; // Gaming, plugged in, battery, fullscreen, desktop.
    wchar_t appNames[3][128]{};
    DWORD toggle = MAKEWORD('M',HOTKEYF_CONTROL|HOTKEYF_ALT), cycle = MAKEWORD('P',HOTKEYF_CONTROL|HOTKEYF_ALT);
    bool Valid() const;
    bool operator==(const Automation& other) const;
    int Profile(const wchar_t* app,bool gaming,bool fullscreen,int ac) const;
    int Rate(int normal,bool gaming,bool idle,bool battery) const {
        return !adaptive ? normal : battery ? batteryMs : idle ? idleMs : gaming ? gameMs : normal;
    }
};

struct MonitorConfig {
    // Metric Visibility
    bool showNet;
    bool showCPU;
    bool showCPUTemp;
    bool showGPU;
    bool showGPUTemp;
    bool showRAM;
    bool showDisk;
    bool showBattery;
    bool showUptime;
    ReadingOrder order = defaultOrder;
    std::array<ReadingProfile, 3> profiles{{
        {0b011101110, ROW_TWO, 1000}, // Gaming
        {0b000001011, ROW_ONE, 1000}, // Work
        {0b100011010, ROW_TWO, 5000}  // Battery saver
    }};
    wchar_t profileNames[3][32]{L"Gaming", L"Work", L"Battery saver"};
    std::array<std::array<int, Alert::Count>, 3> profileAlerts{};
    int activeProfile = -1;
    std::array<int, Alert::Count> alerts{};
    int alertCooldownSec = 60;
    Alert::Rules rules;
    Appearance appearance;
    VisualOptions visuals;
    Automation automation;
    int historyMinutes = 1;
    DWORD selection = Series::base;
    bool Shown(int id) const {
        if (id >= Series::CpuClock) return (selection & Series::bit(id)) != 0;
        const bool group[] = {showCPU,showGPU,showCPUTemp,showGPUTemp,showNet,showNet,showRAM,showRAM,showDisk,showDisk,showBattery,showUptime};
        return group[id] && (!(Series::pairs & Series::bit(id)) || (selection & Series::bit(id)));
    }
    bool Watches(int id) const { return alerts[id] || rules.critical[id]; }
    bool hotkeysEnabled = false;
    bool themeSettingsUi = false;
    wchar_t display[CCHDEVICENAME]{}; // Empty follows the primary taskbar.
    wchar_t netAdapter[128]{}; // Empty aggregates all active non-virtual adapters.

    // Storage
    wchar_t targetDrive[8];

    // Layout & Positioning
    int alignment;        // TaskbarAlignment
    int rowMode;          // RowMode
    int offsetX;          // Along the taskbar, in pixels
    int offsetY;          // Across the taskbar, in pixels
    int itemSpacing;      // Spacing between groups
    bool showDividers;

    // Typography
    wchar_t fontFamily[64];
    int fontSize;         // Point size (1 - 24)
    int fontWeight;       // FW_NORMAL, FW_MEDIUM, FW_SEMIBOLD, FW_BOLD

    // Units & Performance
    int refreshRateMs;    // Polling rate in ms (100 - 10000)
    int netUnit;          // NetUnit
    bool clickThrough;    // Mouse clicks pass through
    bool runAtStartup;
    bool useLibreHardware;
    bool temperatureChoiceMade;
    bool autoUpdate;

    // Theme & Colors
    int themeMode;        // ThemeMode
    int settingsTheme;    // System, dark, light
    bool transparentBg;   // True: transparent color-key, False: tinted background
    bool autoContrast;    // Automatically adjust font colors for high readability
    COLORREF colLabel;
    COLORREF colValue;
    COLORREF colNetUp;
    COLORREF colNetDown;
    COLORREF colDivider;
    COLORREF colBackground;
};

enum AutostartStatus {
    AUTOSTART_NOT_CONFIGURED = 0,
    AUTOSTART_ENABLED = 1,
    AUTOSTART_DISABLED_BY_SYSTEM = 2,
    AUTOSTART_OTHER_PATH = 3,
    AUTOSTART_UNAVAILABLE = 4
};

struct AutostartInfo {
    AutostartStatus status;
    bool hasRunEntry;
    bool hasApprovalEntry;
    bool isPolicyManaged;
};

extern MonitorConfig g_config;
extern int g_curWidth;
extern int g_monitorHeight;
extern int g_autoProfile, g_effectiveRate, g_lastPage;
extern bool g_fullscreenHidden;
MonitorConfig MonitoringConfig();
void RememberPage(int page);

inline bool ApplyProfileToConfig(MonitorConfig& config, int index) {
    if (index < 0 || index >= int(config.profiles.size()) || !config.profiles[index].Valid()) return false;
    const auto& p = config.profiles[index];
    config.showNet     = (p.visible & (1u << 0)) != 0;
    config.showCPU     = (p.visible & (1u << 1)) != 0;
    config.showGPU     = (p.visible & (1u << 2)) != 0;
    config.showRAM     = (p.visible & (1u << 3)) != 0;
    config.showBattery = (p.visible & (1u << 4)) != 0;
    config.showCPUTemp = (p.visible & (1u << 5)) != 0;
    config.showGPUTemp = (p.visible & (1u << 6)) != 0;
    config.showDisk    = (p.visible & (1u << 7)) != 0;
    config.showUptime  = (p.visible & (1u << 8)) != 0;
    config.rowMode = int(p.rows);
    config.refreshRateMs = int(p.interval);
    config.order = p.order;
    config.selection = p.selection;
    config.rules.critical = p.critical;
    config.alerts = config.profileAlerts[index];
    config.activeProfile = index;
    return true;
}

inline int FindThemePreset(const MonitorConfig& config) {
    for (int i = 0; i < int(sizeof(themePresets) / sizeof(themePresets[0])); ++i) {
        const auto& p = themePresets[i];
        if (config.colDivider == p.divider && config.colLabel == p.label && config.colValue == p.value &&
            config.colNetUp == p.upload && config.colNetDown == p.download && config.colBackground == p.background)
            return i;
    }
    return -1;
}

void SetDefaults(MonitorConfig& config = g_config);
void LoadConfig();
void SaveTemperatureChoice(bool useSensors, HWND owner);
bool SaveConfig(HWND owner = NULL, const wchar_t* customThemes = nullptr);

bool IsAutostartEnabled();
AutostartInfo QueryAutostartStatus();
bool SetAutostart(bool enable);
