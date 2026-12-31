#pragma once
#include "Common.h"
#include <array>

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
enum Id { Cpu, Gpu, CpuTemp, GpuTemp, Upload, Download, Ram, Used, DiskActivity, FreeSpace, Battery, Uptime, Count };
inline constexpr const wchar_t* titles[] = {L"CPU usage", L"GPU usage", L"CPU temperature", L"GPU temperature",
    L"Upload", L"Download", L"Memory", L"Memory used", L"Disk activity", L"Free space", L"Battery", L"Uptime"};
}
using ReadingOrder = std::array<DWORD, Series::Count>;
inline constexpr ReadingOrder defaultOrder{Series::Upload, Series::Download, Series::Cpu, Series::Gpu,
    Series::CpuTemp, Series::GpuTemp, Series::Ram, Series::Used, Series::DiskActivity, Series::FreeSpace,
    Series::Battery, Series::Uptime};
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
    bool Valid() const {
        return visible < (1u << 9) && rows <= ROW_TWO &&
               interval >= 100 && interval <= 10000 && ValidOrder(order);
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
    std::array<int, 4> alerts{};
    wchar_t display[CCHDEVICENAME]{}; // Empty follows the primary taskbar.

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

void SetDefaults();
void LoadConfig();
void SaveTemperatureChoice(bool useSensors, HWND owner);
bool SaveConfig(HWND owner = NULL);

bool IsAutostartEnabled();
AutostartInfo QueryAutostartStatus();
bool SetAutostart(bool enable);
