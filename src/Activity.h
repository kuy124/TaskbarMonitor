#pragma once
#include "Config.h"
#include "Metrics.h"
#include "Readings.h"
#include <deque>
#include <cmath>

struct ReadingStats {
    double minimum = -1, maximum = -1, sum = 0;
    ULONGLONG count = 0;
    void Add(double value) {
        if (value < 0 || !std::isfinite(value)) return;
        minimum = count ? std::min(minimum,value) : value;
        maximum = std::max(maximum,value);
        sum += value;
        ++count;
    }
    double Average() const { return count ? sum / count : -1; }
};

struct ActivityHistory {
    struct Sample {
        ULONGLONG time;
        ReadingValues value;
        bool estimated[2];
        double cpuClockGHz, memTotalGB, memCommitGB, vramTotal;
        bool batteryCharging;
        int batterySeconds;
        SYSTEMTIME localTime{};
        int interval = 1000;
    };
    std::deque<Sample> samples;
    std::array<ReadingStats,Series::Count> session{};
    void ResetStats() { session = {}; }
    ReadingStats Stats(int id, ULONGLONG duration) const {
        ReadingStats result;
        for (auto it = samples.rbegin(); it != samples.rend() && samples.back().time - it->time <= duration; ++it)
            result.Add(it->value[id]);
        return result;
    }
    std::array<int, Alert::Count> active{};
    std::array<int, Alert::Count> prevLimit{};
    std::array<ULONGLONG, Alert::Count> lastAlertAt{}, lastCriticalAt{};
    std::array<int, Alert::Count> prevCritical{};
    std::array<ULONGLONG, Alert::Count> since{}, criticalSince{};
    unsigned activeMask = 0, criticalMask = 0, recoveredMask = 0;
    unsigned measured = 0, lost = 0, failedMask = 0, restoredMask = 0;
    int previousSustain = 0;
    wchar_t drive = 0;
    std::wstring adapter;

    void Forget(int id) {
        for (auto& s : samples) s.value[id] = -1;
        session[id] = {};
    }

    unsigned Record(ULONGLONG now, const SystemMetrics& m, const MonitorConfig& c) {
        const ULONGLONG duration = ULONGLONG(c.historyMinutes) * 60000;
        while (!samples.empty() && now - samples.front().time > duration) samples.pop_front();
        if (!samples.empty() && samples.back().time == now) return 0;
        const bool gap = samples.empty() || now - samples.back().time > ULONGLONG(2 * c.refreshRateMs + 3000);
        if (drive != c.targetDrive[0]) {
            for (int id : {Series::DiskActivity,Series::FreeSpace,Series::DiskRead,Series::DiskWrite}) Forget(id);
            active[Alert::DiskFree] = 0;
            since[Alert::DiskFree] = criticalSince[Alert::DiskFree] = lastAlertAt[Alert::DiskFree] = 0;
            lastCriticalAt[Alert::DiskFree] = 0;
            drive = c.targetDrive[0];
        }
        if (adapter != c.netAdapter) {
            for (int id : {Series::Upload,Series::Download,Series::Received,Series::Sent}) Forget(id);
            adapter = c.netAdapter;
        }
        Sample s{now, ReadingSnapshot(m,now), {m.cpuTempEstimated, m.gpuTempEstimated}, m.cpuClockGHz, m.memTotalGB, m.memCommitGB,
             m.hardware.vramTotal, m.batteryCharging, m.batterySeconds};
        GetLocalTime(&s.localTime);
        s.interval = c.refreshRateMs;
        DWORD enabled = 0;
        for (int id = 0; id < Series::Count; ++id) if (c.Shown(id)) enabled |= Series::bit(id);
        for (int i = 0; i < Alert::Count; ++i) if (c.Watches(i) && (!Series::Temperature(Alert::series[i]) || c.useLibreHardware))
            enabled |= Series::bit(Alert::series[i]);
        failedMask = restoredMask = 0;
        if (!c.useLibreHardware || !c.rules.sensorLoss) measured = lost = 0;
        else for (int id : {Series::CpuTemp, Series::GpuTemp}) {
            auto bit = Series::bit(id);
            enabled |= bit;
            if (!s.estimated[id-Series::CpuTemp] && s.value[id] >= 0) {
                measured |= bit;
                restoredMask |= lost & bit;
                lost &= ~bit;
            } else if (measured & bit) {
                failedMask |= bit & ~lost;
                lost |= bit;
            }
        }
        for (int id = 0; id < Series::Count; ++id) {
            if (!(enabled & Series::bit(id))) s.value[id] = -1;
            session[id].Add(s.value[id]);
        }
        unsigned raised = 0;
        activeMask = criticalMask = recoveredMask = 0;
        const ULONGLONG cooldownMs = ULONGLONG(std::max(0, c.alertCooldownSec)) * 1000ULL;
        for (size_t i = 0; i < Alert::Count; ++i) {
            const int limit = c.alerts[i], critical = c.rules.critical[i];
            if (limit != prevLimit[i] || critical != prevCritical[i] || previousSustain != c.rules.sustain) {
                prevLimit[i] = limit;
                prevCritical[i] = critical;
                since[i] = criticalSince[i] = 0;
                active[i] = 0;
                lastAlertAt[i] = lastCriticalAt[i] = 0;
            }
            const double val = s.value[Alert::series[i]];
            if ((!limit && !critical) || !std::isfinite(val) || val < 0 ||
                ((i == Alert::CpuTemp || i == Alert::GpuTemp) && (!c.useLibreHardware || s.estimated[i - Alert::CpuTemp])) ||
                (i == Alert::Battery && m.batteryCharging)) {
                since[i] = criticalSince[i] = 0;
                if (i == Alert::Battery && m.batteryCharging) active[i] = 0;
                continue;
            }
            const bool low = Alert::lowThreshold(i);
            auto reached = [&](int threshold, ULONGLONG& start, int level) {
                if (!threshold) return false;
                double distance = low ? threshold - val : val - threshold;
                if (active[i] >= level && distance > -(threshold > 3 ? 3 : 1)) return true;
                if (distance < 0) { start = 0; return false; }
                if (!start || gap) start = now;
                return now - start >= ULONGLONG(c.rules.sustain) * 1000;
            };
            bool warn = reached(limit,since[i],1), severe = reached(critical,criticalSince[i],2);
            int level = severe ? 2 : warn ? 1 : 0;
            if (level) activeMask |= 1u << i;
            if (severe) criticalMask |= 1u << i;
            const auto last = severe ? lastCriticalAt[i] : lastAlertAt[i];
            if (level > active[i] && (!last || now - last >= cooldownMs)) {
                raised |= 1u << i;
                lastAlertAt[i] = now;
                if (severe) lastCriticalAt[i] = now;
                active[i] = level;
            } else if (level < active[i]) {
                if (!level) recoveredMask |= 1u << i;
                active[i] = level;
            }
        }
        previousSustain = c.rules.sustain;
        // Keep one chart point per second. Alerts and session stats see every sample.
        if (!samples.empty() && samples.back().time / 1000 == now / 1000) samples.pop_back();
        samples.push_back(s);
        return raised;
    }
};

namespace ui { struct Style; }
unsigned GetActiveAlertMask();
std::wstring ReadingDetails(int id);
std::array<double, 12> RecentValues(int id);
void ResetSessionStats();
void DrawReadingChart(HDC dc, RECT area, const ui::Style& style, int id, int compare = -1);
void SetChartsPaused(bool paused);
bool ChartsPaused();
int DashboardHit(POINT point, double& fraction);
std::wstring ChartPoint(int id,int compare,double fraction);
void DrawReadingSummary(HDC dc, RECT area, const ui::Style& style, int id);
void PreviewHistoryRange(int minutes);
void MuteNotifications(int option);
int NotificationMute();
std::wstring AlertLog();
void ReceiveActivity(const NOTIFYICONDATAW& tray);
void SetDashboardPage(HWND page, RECT bounds = {});
void DrawDashboard(HDC dc, RECT area, const ui::Style& style);
