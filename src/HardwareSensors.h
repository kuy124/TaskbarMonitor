#pragma once
#include "Common.h"
#include <string>

struct SensorTemperatures {
    double cpu = -1.0;
    double gpu = -1.0;
};

struct HardwareReadings {
    double vram = -1, vramTotal = -1, gpuClock = -1, cpuPower = -1, gpuPower = -1, fan = -1;
    double ssdTemp = -1, discharge = -1, health = -1;
};
HardwareReadings ReadHardwareDetails(bool storage, bool battery);

struct HardwareSensorStatus {
    SensorTemperatures temperatures;
    bool checked = false;
    bool running = false;
    bool driverInstalled = false;
    bool administrator = false;
    bool directCpuSupported = false;
    bool driverGpuSupported = false;
    bool directCpu = false;
    bool directGpu = false;
    HRESULT error = S_OK;
    std::wstring noticesPath;
    std::wstring cpuSource;
    std::wstring gpuSource;
};

HardwareSensorStatus ReadHardwareTemperatures();
HRESULT InstallCpuSensorDriver();
void CloseHardwareSensors();
bool CheckEmbeddedSensorBridge();
