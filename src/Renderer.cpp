#include "Renderer.h"
#include "Config.h"
#include "Theme.h"
#include "Metrics.h"
#include "TemperatureEstimate.h"
#include "WindowsUI.h"
#include <algorithm>

struct MetricRow {
    const wchar_t *label, *sample;
    COLORREF color;
    wchar_t value[32];
};

struct MetricColumn {
    MetricRow rows[2];
    int count, labelWidth, width;
    bool icons;

    MetricRow& Add(const wchar_t* label, const wchar_t* sample, COLORREF color = g_theme.value) {
        auto& row = rows[count++];
        row = {label, sample, color, {}};
        return row;
    }
};

static void Percent(MetricRow& row, double percent) {
    if (percent < 0) wcscpy_s(row.value, L"N/A");
    else swprintf_s(row.value, L"%.0f%%", percent);
}

void RenderOverlay(HWND hWnd, HDC hdc) {
    RECT client = {};
    GetClientRect(hWnd, &client);
    int height = client.bottom > 0 ? client.bottom : g_monitorHeight;
    UINT dpi = ui::WindowDpi(hWnd);
    int fontHeight = std::min(MulDiv(g_config.fontSize, dpi, 72), std::max(8, (height - 4) / 2));
    auto font = [](int size, const wchar_t* family, int weight) {
        // Grayscale antialiasing avoids colored edges on the transparent taskbar.
        return CreateFontW(size, 0, 0, 0, weight, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                           OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY, DEFAULT_PITCH, family);
    };
    HFONT label = font(fontHeight, g_config.fontFamily, FW_NORMAL);
    HFONT value = font(fontHeight, g_config.fontFamily, g_config.fontWeight);
    HFONT icons = font(MulDiv(fontHeight, 4, 5), ui::IconFace(), FW_NORMAL);

    enum { Network, Load, Temperature, Memory, Disk, System, ColumnCount };
    MetricColumn columns[ColumnCount] = {};
    if (g_config.showNet) {
        columns[Network].icons = true;
        const wchar_t* sample = g_config.netUnit == NET_UNIT_BITS ? L"1000 Mbps" : L"1024 MB/s";
        auto& up = columns[Network].Add(L"\xe74a", sample, g_theme.upload);
        auto& down = columns[Network].Add(L"\xe74b", sample, g_theme.download);
        FormatSpeed(g_metrics.uploadSpeed, up.value, _countof(up.value));
        FormatSpeed(g_metrics.downloadSpeed, down.value, _countof(down.value));
    }
    if (g_config.showCPU) Percent(columns[Load].Add(L"CPU", L"100%"), g_metrics.cpuUsage);
    if (g_config.showGPU) Percent(columns[Load].Add(L"GPU", L"100%"), g_metrics.gpuUsage);
    if (g_config.showCPUTemp) {
        auto& cpu = columns[Temperature].Add(L"CPU", L"~100\u00b0C");
        FormatTemperature(g_metrics.cpuTemp, g_metrics.cpuTempEstimated, cpu.value, _countof(cpu.value));
    }
    if (g_config.showGPUTemp) {
        auto& gpu = columns[Temperature].Add(L"GPU", L"~100\u00b0C");
        FormatTemperature(g_metrics.gpuTemp, g_metrics.gpuTempEstimated, gpu.value, _countof(gpu.value));
    }
    if (g_config.showRAM) {
        Percent(columns[Memory].Add(L"RAM", L"100%"), g_metrics.memUsage);
        auto& used = columns[Memory].Add(L"Used", L"99.9 GB");
        swprintf_s(used.value, L"%.1f GB", g_metrics.memUsedGB);
    }
    wchar_t drive[] = {g_config.targetDrive[0], L':', 0};
    if (g_config.showDisk) {
        Percent(columns[Disk].Add(L"Disk", L"100%"), g_metrics.diskUsage);
        auto& space = columns[Disk].Add(drive, L"999 GB");
        if (g_metrics.diskFreeGB < 0) wcscpy_s(space.value, L"N/A");
        else if (g_metrics.diskFreeGB >= 1000) swprintf_s(space.value, L"%.1f TB", g_metrics.diskFreeGB / 1024.0);
        else swprintf_s(space.value, L"%.0f GB", g_metrics.diskFreeGB);
    }
    columns[System].icons = true;
    wchar_t battery[] = L"\xe7e8";
    if (g_config.showBattery) {
        if (g_metrics.hasBattery) {
            int level = std::clamp(int(g_metrics.batteryPercent / 10), 0, 10);
            battery[0] = g_metrics.batteryCharging ? L'\xe945' : level == 10 ? L'\xe83f' : L'\xe850' + level;
        }
        auto& power = columns[System].Add(battery, L"100%");
        if (g_metrics.hasBattery) Percent(power, g_metrics.batteryPercent);
        else wcscpy_s(power.value, L"AC");
    }
    if (g_config.showUptime) {
        auto& uptime = columns[System].Add(L"\xe916", L"999h 59m");
        ULONGLONG minutes = GetTickCount64() / 60000;
        swprintf_s(uptime.value, L"%lluh %02llum", minutes / 60, minutes % 60);
    }

    HDC dc = CreateCompatibleDC(hdc);
    HGDIOBJ oldFont = SelectObject(dc, value);
    TEXTMETRICW tm = {};
    GetTextMetricsW(dc, &tm);
    const int line = tm.tmHeight;
    const int room = std::max(0, height - 2 * line);
    const int top = room / 2 + std::clamp(g_config.offsetY, -room / 2, room - room / 2);
    const int gap = MulDiv(4, dpi, 96), edge = MulDiv(4, dpi, 96);
    auto measure = [dc](HFONT font, const wchar_t* text) {
        SelectObject(dc, font);
        SIZE size = {};
        GetTextExtentPoint32W(dc, text, int(wcslen(text)), &size);
        return int(size.cx);
    };
    // Reserve the same space as readings change, including the estimate prefix.
    int width = edge;
    for (auto& column : columns) {
        if (!column.count) continue;
        int valueWidth = 0;
        for (int i = 0; i < column.count; ++i) {
            const auto& row = column.rows[i];
            column.labelWidth = std::max(column.labelWidth, measure(column.icons ? icons : label, row.label));
            valueWidth = std::max({valueWidth, measure(value, row.sample), measure(value, row.value)});
        }
        column.width = column.labelWidth + gap + valueWidth;
        if (width > edge) width += g_config.itemSpacing;
        width += column.width;
    }
    width = std::max(40, width + edge);
    if (width != g_curWidth) {
        g_curWidth = width;
        PostMessageW(hWnd, WM_TASKBAR_SYNC, 0, 0);
    }

    HBITMAP bitmap = CreateCompatibleBitmap(hdc, width, height);
    HGDIOBJ oldBitmap = SelectObject(dc, bitmap);
    ui::Fill(dc, {0, 0, width, height}, g_config.transparentBg ? g_transparentKey : g_theme.background);
    int x = edge;
    for (const auto& column : columns) {
        if (!column.count) continue;
        if (x > edge) {
            if (g_config.showDividers && g_config.itemSpacing > 0) {
                int divider = x + g_config.itemSpacing / 2;
                ui::Fill(dc, {divider, top + gap, divider + 1, top + 2 * line - gap}, g_theme.divider);
            }
            x += g_config.itemSpacing;
        }
        int y = top + (column.count == 1 ? line / 2 : 0);
        for (int i = 0; i < column.count; ++i, y += line) {
            const auto& row = column.rows[i];
            ui::Text(dc, {x, y, x + column.labelWidth, y + line}, column.icons ? icons : label,
                     &column == &columns[Network] ? row.color : g_theme.label, row.label, column.icons ? DT_CENTER : DT_LEFT);
            ui::Text(dc, {x + column.labelWidth + gap, y, x + column.width, y + line}, value, row.color, row.value);
        }
        x += column.width;
    }
    BitBlt(hdc, 0, 0, width, height, dc, 0, 0, SRCCOPY);
    SelectObject(dc, oldBitmap);
    SelectObject(dc, oldFont);
    DeleteObject(bitmap);
    DeleteDC(dc);
    DeleteObject(icons);
    DeleteObject(label);
    DeleteObject(value);
}
