#include "Renderer.h"
#include "Config.h"
#include "Theme.h"
#include "Metrics.h"
#include "NetworkRate.h"
#include "TaskbarSync.h"
#include "TemperatureEstimate.h"
#include "WindowsUI.h"
#include <algorithm>

enum Group { Network, Load, Temperature, Memory, Disk, System, GroupCount };
static int g_scrollContentLength = 0, g_scrollViewportLength = 0;
static SmoothScrollPosition g_scrollPosition;
static bool g_scrollable = false;
static bool g_scrollIndicatorActive = false;
static ULONGLONG g_scrollLastInput = 0, g_scrollLastFrame = 0;
static int g_scrollLastAlpha = 0;

bool ScrollOverlay(int delta) {
    if (!g_scrollable || !delta) return false;
    const bool wasAnimating = g_scrollPosition.Animating();
    if (!g_scrollPosition.ScrollBy(delta, g_scrollContentLength, g_scrollViewportLength)) return false;
    g_scrollLastInput = GetTickCount64();
    if (!wasAnimating) g_scrollLastFrame = g_scrollLastInput;
    g_scrollLastAlpha = 255;
    g_scrollIndicatorActive = true;
    return true;
}

bool AdvanceScrollOverlay() {
    ULONGLONG now = GetTickCount64();
    int oldOffset = g_scrollPosition.Offset();
    int elapsed = static_cast<int>(std::min<ULONGLONG>(now - g_scrollLastFrame, 100));
    g_scrollPosition.Advance(elapsed);
    g_scrollLastFrame = now;
    int alpha = ScrollIndicatorOpacity(now, g_scrollLastInput, 500, 180);
    bool changed = oldOffset != g_scrollPosition.Offset() || alpha != g_scrollLastAlpha;
    g_scrollLastAlpha = alpha;
    if (!alpha) g_scrollIndicatorActive = false;
    return changed;
}

bool ScrollOverlayActive() {
    return g_scrollPosition.Animating() || (g_scrollIndicatorActive && ScrollIndicatorOpacity(
        GetTickCount64(), g_scrollLastInput, 500, 180) > 0);
}

struct MetricRow {
    Group group;
    const wchar_t *label, *sample;
    COLORREF color;
    wchar_t value[32];
};

struct MetricColumn {
    MetricRow rows[2];
    int count, labelWidth, width;
    bool stacked;
};

static void Percent(MetricRow& row, double percent) {
    if (percent < 0) wcscpy_s(row.value, L"N/A");
    else swprintf_s(row.value, L"%.0f%%", percent);
}

static OverlaySize DrawReadings(HDC hdc, int thickness, UINT dpi, const MonitorConfig& config,
                                const SystemMetrics& metrics, const ThemeColors& theme,
                                COLORREF background, const RECT& area, bool preview, bool single, int sideLimit = 0) {
    const bool side = IsSideTaskbar(g_taskbarEdge);
    MetricRow values[Series::Count] = {};
    auto add = [&](int series, Group group, const wchar_t* label, const wchar_t* sample, COLORREF color = CLR_INVALID) -> MetricRow& {
        auto& row = values[series];
        row = {group, label, sample, color == CLR_INVALID ? theme.value : color, {}};
        return row;
    };
    if (config.showNet) {
        bool bits = config.netUnit == NET_UNIT_BITS;
        const wchar_t* sample = bits ? L"1000 Mbps" : L"1024 MB/s";
        auto& up = add(Series::Upload, Network, L"\xe74a", sample, theme.upload);
        auto& down = add(Series::Download, Network, L"\xe74b", sample, theme.download);
        FormatNetworkSpeed(metrics.uploadSpeed, bits, up.value, _countof(up.value));
        FormatNetworkSpeed(metrics.downloadSpeed, bits, down.value, _countof(down.value));
    }
    if (config.showCPU) Percent(add(Series::Cpu, Load, L"CPU", L"100%"), metrics.cpuUsage);
    if (config.showGPU) Percent(add(Series::Gpu, Load, L"GPU", L"100%"), metrics.gpuUsage);
    if (config.showCPUTemp) {
        auto& cpu = add(Series::CpuTemp, Temperature, L"CPU", L"~100\u00b0C");
        FormatTemperature(metrics.cpuTemp, metrics.cpuTempEstimated, cpu.value, _countof(cpu.value));
    }
    if (config.showGPUTemp) {
        auto& gpu = add(Series::GpuTemp, Temperature, L"GPU", L"~100\u00b0C");
        FormatTemperature(metrics.gpuTemp, metrics.gpuTempEstimated, gpu.value, _countof(gpu.value));
    }
    if (config.showRAM) {
        Percent(add(Series::Ram, Memory, L"RAM", L"100%"), metrics.memUsage);
        auto& used = add(Series::Used, Memory, L"Used", L"99.9 GB");
        swprintf_s(used.value, L"%.1f GB", metrics.memUsedGB);
    }
    wchar_t drive[] = {config.targetDrive[0], L':', 0};
    if (config.showDisk) {
        Percent(add(Series::DiskActivity, Disk, L"Disk", L"100%"), metrics.diskUsage);
        auto& space = add(Series::FreeSpace, Disk, drive, L"999 GB");
        if (metrics.diskFreeGB < 0) wcscpy_s(space.value, L"N/A");
        else if (metrics.diskFreeGB >= 1000) swprintf_s(space.value, L"%.1f TB", metrics.diskFreeGB / 1024.0);
        else swprintf_s(space.value, L"%.0f GB", metrics.diskFreeGB);
    }
    wchar_t battery[] = L"\xe7e8";
    if (config.showBattery) {
        if (metrics.hasBattery) {
            int level = std::clamp(int(metrics.batteryPercent / 10), 0, 10);
            battery[0] = metrics.batteryCharging ? L'\xe945' : level == 10 ? L'\xe83f' : L'\xe850' + level;
        }
        auto& power = add(Series::Battery, System, battery, L"100%");
        if (metrics.hasBattery) Percent(power, metrics.batteryPercent);
        else wcscpy_s(power.value, L"AC");
    }
    if (config.showUptime) {
        auto& uptime = add(Series::Uptime, System, L"\xe916", L"999h 59m");
        ULONGLONG minutes = preview ? 2 * 60 + 35 : GetTickCount64() / 60000;
        swprintf_s(uptime.value, L"%lluh %02llum", minutes / 60, minutes % 60);
    }
    MetricColumn columns[Series::Count] = {};
    int count = 0, lines = 0;
    for (auto id : config.order) {
        const auto& row = values[id];
        if (!row.label) continue;
        if (single || !count || columns[count - 1].count == 2 ||
            (side && columns[count - 1].rows[0].group != row.group)) ++count;
        auto& column = columns[count - 1];
        column.rows[column.count++] = row;
        lines = std::max(lines, column.count);
    }
    if (!count) {
        ui::Fill(hdc, area, preview ? background : g_transparentKey);
        return side ? OverlaySize{thickness, 40, 0} : OverlaySize{40, thickness, 0};
    }

    const int limit = side ? thickness / 3 : (thickness - 4) / lines;
    const int fontHeight = sideLimit ? sideLimit : std::min(MulDiv(config.fontSize, dpi, 72), std::max(8, limit));
    auto font = [](int size, const wchar_t* family, int weight) {
        // Grayscale antialiasing avoids colored edges on the transparent taskbar.
        return CreateFontW(size, 0, 0, 0, weight, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                           OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY, DEFAULT_PITCH, family);
    };
    HFONT label = font(fontHeight, config.fontFamily, FW_NORMAL);
    HFONT value = font(fontHeight, config.fontFamily, config.fontWeight);
    HFONT icons = font(MulDiv(fontHeight, 4, 5), ui::IconFace(), FW_NORMAL);
    auto labelFont = [&](Group group) { return group == Network || group == System ? icons : label; };

    HDC dc = CreateCompatibleDC(hdc);
    HGDIOBJ oldFont = SelectObject(dc, value);
    TEXTMETRICW tm = {};
    GetTextMetricsW(dc, &tm);
    const int line = tm.tmHeight;
    auto centered = [&](int extent) {
        int room = std::max(0, thickness - extent);
        return room / 2 + std::clamp(config.offsetY, -room / 2, room - room / 2);
    };
    const int gap = MulDiv(4, dpi, 96), edge = MulDiv(4, dpi, 96);
    const int innerWidth = std::max(1, thickness - 2 * MulDiv(2, dpi, 96));
    auto measure = [dc](HFONT font, const wchar_t* text) {
        SelectObject(dc, font);
        // Match ui::Text: glyph overhang can cost DrawText an extra pixel (e.g. '%').
        RECT bounds = {};
        DrawTextW(dc, text, -1, &bounds, DT_CALCRECT | DT_SINGLELINE | DT_NOPREFIX);
        return int(bounds.right);
    };
    // Reserve the same space as readings change, including the estimate prefix.
    int length = edge;
    if (side) lines = 0;
    for (auto& column : columns) {
        if (!column.count) continue;
        int valueWidth = 0;
        for (int i = 0; i < column.count; ++i) {
            const auto& row = column.rows[i];
            column.labelWidth = std::max(column.labelWidth, measure(labelFont(row.group), row.label));
            valueWidth = std::max({valueWidth, measure(value, row.sample), measure(value, row.value)});
        }
        column.width = column.labelWidth + gap + valueWidth;
        if (length > edge) length += config.itemSpacing;
        if (side) {
            column.stacked = column.width > innerWidth;
            int rows = column.count * (column.stacked ? 2 : 1);
            lines += rows;
            length += rows * line;
        } else length += column.width;
    }
    length += edge;
    const int width = side ? thickness : std::max(40, length);
    const int height = side ? length : thickness;
    // Remeasure once if the nearest usable gap needs a more compact layout.
    bool pairRows = single && config.rowMode == ROW_AUTO && g_availableLength >= 0 && width > g_availableLength;
    int fit = 0;
    if (side && !sideLimit && g_availableLength >= 0 && height > g_availableLength) {
        int room = g_availableLength - 2 * edge - (count - 1) * config.itemSpacing;
        int target = std::max(MulDiv(9, dpi, 72), room / lines);
        if (target < fontHeight) fit = target;
    }
    if (pairRows || fit) {
        DeleteDC(dc);
        DeleteObject(icons);
        DeleteObject(label);
        DeleteObject(value);
        return DrawReadings(hdc, thickness, dpi, config, metrics, theme, background, area, preview, false, fit);
    }

    if (preview && IsRectEmpty(&area)) {
        DeleteDC(dc);
        DeleteObject(icons);
        DeleteObject(label);
        DeleteObject(value);
        return {width, height, lines};
    }

    HBITMAP bitmap = CreateCompatibleBitmap(hdc, width, height);
    HGDIOBJ oldBitmap = SelectObject(dc, bitmap);
    ui::Fill(dc, {0, 0, width, height}, background);
    // A long rate or uptime can exceed even a full line on a narrow side bar.
    // Fit that value alone, without changing the height as the numbers update.
    auto stackedValue = [&](const MetricRow& row, int y) {
        HFONT fitted = value;
        int size = fontHeight;
        int extent = measure(value, row.value);
        while (extent > innerWidth && size > 1) {
            size = std::max(1, size * innerWidth / extent);
            SelectObject(dc, value);
            if (fitted != value) DeleteObject(fitted);
            fitted = font(size, config.fontFamily, config.fontWeight);
            extent = measure(fitted, row.value);
        }
        int x = centered(extent);
        ui::Text(dc, {x, y, x + extent, y + line}, fitted, row.color, row.value);
        SelectObject(dc, value);
        if (fitted != value) DeleteObject(fitted);
    };
    const int top = side ? 0 : centered(lines * line);
    int cursor = edge;
    for (const auto& column : columns) {
        if (!column.count) continue;
        if (cursor > edge) {
            if (config.showDividers && config.itemSpacing > 0) {
                int divider = cursor + config.itemSpacing / 2;
                int inset = std::min(gap, lines * line / 5);
                if (side) ui::Fill(dc, {edge, divider, width - edge, divider + 1}, theme.divider);
                else ui::Fill(dc, {divider, top + inset, divider + 1, top + lines * line - inset}, theme.divider);
            }
            cursor += config.itemSpacing;
        }
        int x = side ? centered(column.stacked ? column.labelWidth : column.width) : cursor;
        int y = side ? cursor : top;
        for (int i = 0; i < column.count; ++i, y += line) {
            const auto& row = column.rows[i];
            ui::Text(dc, {x, y, x + column.labelWidth, y + line}, labelFont(row.group),
                     row.group == Network ? row.color : theme.label, row.label,
                     column.stacked || row.group == System ? DT_CENTER : DT_LEFT);
            if (column.stacked) {
                y += line;
                stackedValue(row, y);
            } else {
                ui::Text(dc, {x + column.labelWidth + gap, y, x + column.width, y + line}, value,
                         row.color, row.value, side ? DT_RIGHT : DT_LEFT);
            }
        }
        cursor = side ? y : x + column.width;
    }
    int w = area.right - area.left, h = area.bottom - area.top;
    if (preview) {
        ui::Fill(hdc, area, background);
        double scale = std::min({1.0, double(w) / width, double(h) / height});
        int destW = int(width * scale), destH = int(height * scale);
        int saved = SaveDC(hdc);
        SetStretchBltMode(hdc, HALFTONE);
        SetBrushOrgEx(hdc, 0, 0, NULL);
        StretchBlt(hdc, area.left + (w - destW) / 2, area.top + (h - destH) / 2,
                   destW, destH, dc, 0, 0, width, height, SRCCOPY);
        RestoreDC(hdc, saved);
    } else {
        g_scrollContentLength = side ? height : width;
        int viewportLength = side ? h : w;
        g_scrollable = g_scrollContentLength > viewportLength;
        g_scrollViewportLength = viewportLength;
        g_scrollPosition.Clamp(g_scrollContentLength, g_scrollViewportLength);
        if (!g_scrollable) g_scrollIndicatorActive = false;
        int scrollOffset = g_scrollPosition.Offset();
        ui::Fill(hdc, area, background);
        if (side) {
            BitBlt(hdc, area.left, area.top, std::min(w, width),
                   std::min(h, height - scrollOffset), dc, 0, scrollOffset, SRCCOPY);
        } else {
            BitBlt(hdc, area.left, area.top, std::min(w, width - scrollOffset),
                   std::min(h, height), dc, scrollOffset, 0, SRCCOPY);
        }
        int alpha = g_scrollable && g_scrollIndicatorActive
            ? ScrollIndicatorOpacity(GetTickCount64(), g_scrollLastInput, 500, 180) : 0;
        if (alpha) {
            int trackLength = viewportLength;
            int thumbLength = ScrollbarThumbLength(trackLength, viewportLength, g_scrollContentLength,
                                                   MulDiv(16, dpi, 96));
            int maxOffset = g_scrollContentLength - g_scrollViewportLength;
            int thumbOffset = ScrollbarThumbOffset(trackLength, thumbLength, scrollOffset, maxOffset);
            int barSize = std::max(2, MulDiv(3, dpi, 96));
            COLORREF under = background, over = theme.label;
            COLORREF thumb = RGB(
                (GetRValue(under) * (255 - alpha) + GetRValue(over) * alpha) / 255,
                (GetGValue(under) * (255 - alpha) + GetGValue(over) * alpha) / 255,
                (GetBValue(under) * (255 - alpha) + GetBValue(over) * alpha) / 255);
            RECT bar = side
                ? (g_taskbarEdge == TaskbarEdge::Right
                    ? RECT{area.left, area.top + thumbOffset, area.left + barSize, area.top + thumbOffset + thumbLength}
                    : RECT{area.right - barSize, area.top + thumbOffset, area.right, area.top + thumbOffset + thumbLength})
                : (g_taskbarEdge == TaskbarEdge::Bottom
                    ? RECT{area.left + thumbOffset, area.top, area.left + thumbOffset + thumbLength, area.top + barSize}
                    : RECT{area.left + thumbOffset, area.bottom - barSize, area.left + thumbOffset + thumbLength, area.bottom});
            ui::Fill(hdc, bar, thumb);
        }
    }
    SelectObject(dc, oldBitmap);
    SelectObject(dc, oldFont);
    DeleteObject(bitmap);
    DeleteDC(dc);
    DeleteObject(icons);
    DeleteObject(label);
    DeleteObject(value);
    return {width, height, lines};
}

static bool PreferSingleRow(const MonitorConfig& config, int thickness, UINT dpi) {
    return !IsSideTaskbar(g_taskbarEdge) && (config.rowMode == ROW_ONE ||
        (config.rowMode == ROW_AUTO && thickness < MulDiv(34, dpi, 96)));
}

bool RenderOverlay(HWND hWnd, HDC hdc) {
    RECT client = {};
    GetClientRect(hWnd, &client);
    const bool side = IsSideTaskbar(g_taskbarEdge);
    int thickness = side ? client.right : client.bottom;
    if (thickness <= 0) thickness = side ? g_curWidth : g_monitorHeight;
    UINT dpi = ui::WindowDpi(hWnd);
    auto size = DrawReadings(hdc, thickness, dpi, g_config, g_metrics, g_theme,
                             g_config.transparentBg ? g_transparentKey : g_theme.background,
                             client, false, PreferSingleRow(g_config, thickness, dpi));
    if (!size.rows) {
        g_scrollable = g_scrollIndicatorActive = false;
        g_scrollPosition.Clamp(0, 0);
    }
    int& length = side ? g_monitorHeight : g_curWidth;
    if (length != (side ? size.height : size.width)) {
        length = side ? size.height : size.width;
        PostMessageW(hWnd, WM_TASKBAR_SYNC, 0, 0);
    }
    return size.rows != 0;
}

OverlaySize RenderPreview(HWND monitor, HDC dc, RECT bounds, const MonitorConfig& config) {
    // Unselected sensors aren't sampled. Examples let users preview them without starting a sensor.
    const SystemMetrics sample = {28, 54, 12, 49, 46, 7.4, 5, 186, 325000, 5840000, 76,
                                  false, true, !config.useLibreHardware, !config.useLibreHardware};
    COLORREF surface;
    auto theme = ResolveTheme(config, surface);
    UINT dpi = ui::WindowDpi(monitor);
    int thickness = IsSideTaskbar(g_taskbarEdge) ? g_curWidth : g_monitorHeight;
    return DrawReadings(dc, thickness, dpi, config, sample, theme, surface, bounds, true,
                        PreferSingleRow(config, thickness, dpi));
}

int PreviewRows(HWND monitor, const MonitorConfig& config) {
    if (!PreferSingleRow(config, g_monitorHeight, ui::WindowDpi(monitor))) return 2;
    HDC dc = GetDC(monitor);
    auto size = RenderPreview(monitor, dc, {}, config);
    ReleaseDC(monitor, dc);
    return size.rows;
}
