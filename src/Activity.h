#pragma once
#include "Config.h"
#include "Metrics.h"
#include <deque>
#include <cmath>

struct ActivityHistory {
    struct Sample {
        ULONGLONG time;
        double value[Series::Uptime];
        bool estimated[2];
    };
    std::deque<Sample> samples;
    std::array<int, 4> active{};
    wchar_t drive = 0;

    unsigned Record(ULONGLONG now, const SystemMetrics& m, const MonitorConfig& c) {
        while (!samples.empty() && now - samples.front().time > 60000) samples.pop_front();
        if (drive != c.targetDrive[0]) {
            for (auto& s : samples) s.value[Series::FreeSpace] = -1;
            drive = c.targetDrive[0];
        }
        Sample s{now, {c.showCPU || c.alerts[0] ? m.cpuUsage : -1, c.showGPU || c.alerts[1] ? m.gpuUsage : -1,
            c.showCPUTemp || (c.useLibreHardware && c.alerts[2]) ? m.cpuTemp : -1,
            c.showGPUTemp || (c.useLibreHardware && c.alerts[3]) ? m.gpuTemp : -1,
            c.showNet ? m.uploadSpeed : -1, c.showNet ? m.downloadSpeed : -1,
            c.showRAM ? m.memUsage : -1, c.showRAM ? m.memUsedGB : -1,
            c.showDisk ? m.diskUsage : -1, c.showDisk ? m.diskFreeGB : -1,
            c.showBattery && m.hasBattery ? m.batteryPercent : -1}, {m.cpuTempEstimated, m.gpuTempEstimated}};
        unsigned raised = 0;
        for (size_t i = 0; i < active.size(); ++i) {
            int limit = c.alerts[i];
            if (limit != active[i]) active[i] = 0;
            if (!limit || !std::isfinite(s.value[i]) || s.value[i] < 0 ||
                (i >= 2 && (!c.useLibreHardware || s.estimated[i-2]))) continue;
            if (!active[i] && s.value[i] >= limit) {
                raised |= 1u << i;
                active[i] = limit;
            } else if (s.value[i] <= limit - (limit > 3 ? 3 : 1)) active[i] = 0;
        }
        if (!samples.empty() && samples.back().time == now) samples.pop_back();
        samples.push_back(s);
        return raised;
    }
};

void ReceiveActivity(const NOTIFYICONDATAW& tray);
void SetDashboardPage(HWND page, RECT bounds = {});
namespace ui { struct Style; }
void DrawDashboard(HDC dc, RECT area, const ui::Style& style);
