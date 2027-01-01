#pragma once
#include "Common.h"
#include "HardwareSensors.h"
#include <vector>

struct SystemMetrics {
    double cpuUsage;
    double cpuTemp;       // Temperature in Celsius
    double gpuUsage;
    double gpuTemp;       // Temperature in Celsius
    double memUsage;
    double memUsedGB;
    double diskUsage;
    double diskFreeGB;
    double uploadSpeed;    // Bytes per sec
    double downloadSpeed;  // Bytes per sec
    double batteryPercent; // 0 - 100
    bool batteryCharging;
    bool hasBattery;
    bool cpuTempEstimated;
    bool gpuTempEstimated;
    double cpuClockGHz = -1.0;
    double memTotalGB = -1.0;
    double memCommitGB = -1.0;
    int batterySeconds = -1;
    double diskRead = -1, diskWrite = -1, latency = -1, receivedMB = -1, sentMB = -1, wifi = -1;
    HardwareReadings hardware;
};

struct NetworkAdapterInfo {
    std::wstring id;   // InterfaceGuid string
    std::wstring name; // Friendly alias
    bool up = false;
};

extern SystemMetrics g_metrics;

bool InitMetrics(HWND notifyWindow);
void CleanupMetrics();
void UpdateAllMetrics();
void SetDashboardSampling(bool enabled);
struct MonitorConfig;
SystemMetrics GetLatestMetrics(MonitorConfig* sampled = nullptr, ULONGLONG* sampledAt = nullptr);
std::vector<NetworkAdapterInfo> ListNetworkAdapters();
bool RequestHardwareSensorRefresh();
HardwareSensorStatus GetHardwareSensorStatus();
