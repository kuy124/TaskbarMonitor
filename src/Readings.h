#pragma once
#include "Config.h"
#include "Metrics.h"
#include <algorithm>
#include <cmath>

using ReadingValues = std::array<double, Series::Count>;
inline ReadingValues ReadingSnapshot(const SystemMetrics& m, ULONGLONG time) {
    const auto& h = m.hardware;
    return {m.cpuUsage,m.gpuUsage,m.cpuTemp,m.gpuTemp,m.uploadSpeed,m.downloadSpeed,m.memUsage,m.memUsedGB,
        m.diskUsage,m.diskFreeGB,m.hasBattery ? m.batteryPercent : -1,time / 1000.0,m.cpuClockGHz,m.diskRead,m.diskWrite,
        m.latency,m.receivedMB,m.sentMB,m.hasBattery && !m.batteryCharging ? double(m.batterySeconds) : -1,m.wifi,
        h.vram,h.gpuClock,h.cpuPower,h.gpuPower,h.fan,h.ssdTemp,m.hasBattery && !m.batteryCharging ? h.discharge : -1,h.health};
}

inline std::wstring ReadingText(int id, double v, const MonitorConfig& c, bool estimated = false, bool overlay = false) {
    if (!std::isfinite(v) || v < 0) return L"N/A";
    const auto& style = c.appearance.reading[id];
    bool compact = overlay && c.appearance.mode == Compact;
    bool hide = overlay && style.hideUnits;
    wchar_t text[64];
    if (id == Series::Uptime || id == Series::Remaining) {
        auto mins = static_cast<ULONGLONG>(v / 60);
        swprintf_s(text, compact || hide ? L"%llu:%02llu" : L"%lluh %02llum", mins/60, mins%60);
        return text;
    }
    const wchar_t* unit = Series::units[id];
    int precision = 0;
    if (Series::Temperature(id) && c.appearance.fahrenheit) { v = v * 1.8 + 32; unit = L"\u00b0F"; }
    if (id == Series::Upload || id == Series::Download || id == Series::DiskRead || id == Series::DiskWrite) {
        bool bits = (id == Series::Upload || id == Series::Download) && c.netUnit == NET_UNIT_BITS;
        const wchar_t* bytes[] = {L"B/s",L"KB/s",L"MB/s",L"GB/s"};
        const wchar_t* rates[] = {L"bps",L"Kbps",L"Mbps",L"Gbps"};
        double base = bits ? 1000 : 1024;
        if (bits) v *= 8;
        int index = 0;
        while (v >= base && index < 3) { v /= base; ++index; }
        unit = bits ? rates[index] : bytes[index];
        precision = index && v < 100 ? 1 : 0;
    } else if (id == Series::FreeSpace && v >= 1000) { v /= 1024; unit = L"TB"; precision = 1; }
    else if ((id == Series::Received || id == Series::Sent) && v >= 1024) { v /= 1024; unit = L"GB"; precision = 1; }
    else if (id == Series::CpuClock) precision = 2;
    else if (id == Series::Vram || id == Series::Used || id == Series::Discharge || id == Series::Received || id == Series::Sent) precision = 1;
    if (style.decimals >= 0) precision = style.decimals;
    swprintf_s(text, L"%ls%.*f", estimated ? L"~" : L"", precision, v);
    std::wstring result = text;
    if (!hide) {
        if (compact && (wcschr(unit,L'/') || wcsstr(unit,L"bps") || unit[1] == L'B')) result += *unit;
        else {
            if (!compact && *unit != L'%' && *unit != L'\u00b0') result += L' ';
            result += unit;
        }
    }
    return result;
}
