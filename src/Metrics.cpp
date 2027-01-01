#include "Metrics.h"
#include "Config.h"
#include "TemperatureEstimate.h"
#include "NetworkRate.h"
#include "GpuUsage.h"
#include <algorithm>
#include <condition_variable>
#include <mutex>
#include <thread>
#include <system_error>
#include <icmpapi.h>
#include <wlanapi.h>

SystemMetrics g_metrics = { 0.0, -1.0, 0.0, -1.0, 0.0, 0.0, -1.0, -1.0, 0.0, 0.0, 100.0, false, false, false, false, -1.0, -1.0, -1.0, -1 };

namespace sampling {
// Only the worker touches these copies or the sensor handles below.
static MonitorConfig g_config;
static SystemMetrics g_metrics = ::g_metrics;

static FILETIME g_prevIdleTime = {0}, g_prevKernelTime = {0}, g_prevUserTime = {0};
static PDH_HQUERY g_hPdhQuery = NULL;
static PDH_HCOUNTER g_hGpuCounter = NULL;
static PDH_HCOUNTER g_hDiskCounter = NULL;
static PDH_HCOUNTER diskReadCounter = nullptr, diskWriteCounter = nullptr;
static ULONGLONG lastDetails = 0, lastWireless = 0, lastPing = 0;
static bool g_detailsRunning = false;
static PDH_HCOUNTER g_hCpuFreqCounter = NULL;
static PDH_HCOUNTER g_hCpuPerfCounter = NULL;
static wchar_t g_diskDrive = 0;
static DWORD g_counterSelection = 0;
static ULONGLONG g_retryCountersAt = 0;
static std::vector<BYTE> g_gpuBuffer;
static GpuUsage g_gpuUsage;

static NetworkRate g_networkRate;
static NetworkRate::Snapshot g_ifSnapshot;
static wchar_t g_activeAdapter[128] = {};
static bool g_pdhReady = false;
static ULONGLONG g_lastSensorPoll = 0;
static SensorTemperatures g_localTemperatures;
static HardwareSensorStatus g_sensorStatus;
static bool g_gpuTemperatureApisInitialized = false;

// Dynamic NVIDIA NVML Interface (Standard official driver backend)
typedef int (*nvmlInit_t)();
typedef int (*nvmlShutdown_t)();
typedef int (*nvmlDeviceGetHandleByIndex_t)(unsigned int index, void** device);
typedef int (*nvmlDeviceGetTemperature_t)(void* device, int sensorType, unsigned int* temp);

static HMODULE g_hNvmlDll = NULL;
static nvmlInit_t g_nvmlInit = NULL;
static nvmlShutdown_t g_nvmlShutdown = NULL;
static nvmlDeviceGetHandleByIndex_t g_nvmlDeviceGetHandleByIndex = NULL;
static nvmlDeviceGetTemperature_t g_nvmlDeviceGetTemperature = NULL;
static void* g_nvmlDevice = NULL;
static bool g_nvmlInitialized = false;

// Dynamic NVIDIA NVAPI Interface
typedef int* (*NvAPI_QueryInterface_t)(unsigned int offset);
typedef int (*NvAPI_Initialize_t)();
typedef int (*NvAPI_Unload_t)();
typedef int (*NvAPI_EnumPhysicalGPUs_t)(void** handles, int* count);

#define NVAPI_MAX_THERMAL_SENSORS_PER_GPU 3
static constexpr int NvThermalGpu = 1, NvThermalAll = 15;
typedef struct {
    int version;
    int count;
    struct {
        int controller;
        int defaultMinTemp;
        int defaultMaxTemp;
        int currentTemp;
        int target;
    } sensor[NVAPI_MAX_THERMAL_SENSORS_PER_GPU];
} NV_GPU_THERMAL_SETTINGS;

typedef int (*NvAPI_GPU_GetThermalSettings_t)(void* handle, int sensorIndex, NV_GPU_THERMAL_SETTINGS* temp);

static HMODULE g_hNvApiDll = NULL;
static NvAPI_Initialize_t g_NvAPI_Initialize = NULL;
static NvAPI_Unload_t g_NvAPI_Unload = NULL;
static NvAPI_EnumPhysicalGPUs_t g_NvAPI_EnumPhysicalGPUs = NULL;
static NvAPI_GPU_GetThermalSettings_t g_NvAPI_GPU_GetThermalSettings = NULL;
static void* g_nvGpuHandles[64] = {0};
static int g_nvGpuCount = 0;

// Dynamic AMD ADL Interface
using AdlAllocator = void* (__stdcall*)(int);
typedef int (*ADL_MAIN_CONTROL_CREATE)(AdlAllocator, int);
typedef int (*ADL_MAIN_CONTROL_DESTROY)();
typedef struct ADLTemperature {
    int iSize;
    int iTemperature;
} ADLTemperature;
typedef int (*ADL_OVERDRIVE5_TEMPERATURE_GET)(int iAdapterIndex, int iThermalControllerIndex, ADLTemperature *lpTemperature);

static HMODULE g_hAdlDll = NULL;
static ADL_MAIN_CONTROL_CREATE g_ADL_Main_Control_Create = NULL;
static ADL_MAIN_CONTROL_DESTROY g_ADL_Main_Control_Destroy = NULL;
static ADL_OVERDRIVE5_TEMPERATURE_GET g_ADL_Overdrive5_Temperature_Get = NULL;
static bool g_adlInitialized = false;

static void* __stdcall AllocateAdl(int size) { return size > 0 ? malloc(size) : nullptr; }

static ULONGLONG FileTimeToUint64(const FILETIME& ft) {
    return (((ULONGLONG)ft.dwHighDateTime) << 32) | ft.dwLowDateTime;
}

static void FormatAdapterGuid(const GUID& guid, wchar_t* out, size_t count) {
    swprintf_s(out, count, L"{%08lX-%04X-%04X-%02X%02X-%02X%02X%02X%02X%02X%02X}",
               guid.Data1, guid.Data2, guid.Data3,
               guid.Data4[0], guid.Data4[1], guid.Data4[2], guid.Data4[3],
               guid.Data4[4], guid.Data4[5], guid.Data4[6], guid.Data4[7]);
}

static bool IsIgnoredAdapter(const MIB_IF_ROW2* row) {
    return row->Type == IF_TYPE_SOFTWARE_LOOPBACK ||
           row->Type == IF_TYPE_TUNNEL ||
           row->InterfaceAndOperStatusFlags.FilterInterface;
}

static void CloseCounters() {
    if (g_hPdhQuery) PdhCloseQuery(g_hPdhQuery);
    g_hPdhQuery = nullptr;
    g_hGpuCounter = g_hDiskCounter = g_hCpuFreqCounter = g_hCpuPerfCounter = nullptr;
    diskReadCounter = diskWriteCounter = nullptr;
    g_counterSelection = 0;
    g_retryCountersAt = 0;
    g_diskDrive = 0;
    g_pdhReady = false;
}

// PDH collects every counter in the query, even when its formatted value is never read.
static void ConfigureCounters(ULONGLONG now, bool estimateGpu) {
    DWORD wanted = g_config.selection & (Series::bit(Series::CpuClock) | Series::bit(Series::DiskRead) | Series::bit(Series::DiskWrite));
    if (g_config.showGPU || estimateGpu) wanted |= Series::bit(Series::Gpu);
    if (g_config.Shown(Series::DiskActivity)) wanted |= Series::bit(Series::DiskActivity);
    if (!wanted) {
        if (g_counterSelection) CloseCounters();
        return;
    }
    wchar_t drive = g_config.targetDrive[0];
    if (drive < L'A' || drive > L'Z') drive = L'C';
    const bool driveChanged = drive != g_diskDrive;
    if (wanted == g_counterSelection && !driveChanged && (!g_retryCountersAt || now < g_retryCountersAt)) return;
    g_diskDrive = drive;
    g_counterSelection = wanted;
    g_retryCountersAt = 0;
    if (!g_hPdhQuery && PdhOpenQuery(nullptr, 0, &g_hPdhQuery) != ERROR_SUCCESS) {
        g_hPdhQuery = nullptr;
        g_retryCountersAt = now + 5000;
        return;
    }
    auto update = [&](PDH_HCOUNTER& counter, int id, const wchar_t* path, bool disk = false) {
        const bool needed = (wanted & Series::bit(id)) != 0;
        if (counter && (!needed || (disk && driveChanged))) {
            PdhRemoveCounter(counter);
            counter = nullptr;
        }
        if (!needed || counter) return;
        wchar_t fullPath[72];
        if (disk) {
            swprintf_s(fullPath, L"\\LogicalDisk(%lc:)\\%ls", drive, path);
            path = fullPath;
        }
        if (PdhAddEnglishCounterW(g_hPdhQuery, path, 0, &counter) != ERROR_SUCCESS) {
            counter = nullptr;
            g_retryCountersAt = now + 5000;
        }
    };
    update(g_hGpuCounter, Series::Gpu, L"\\GPU Engine(*)\\Utilization Percentage");
    update(g_hCpuFreqCounter, Series::CpuClock, L"\\Processor Information(_Total)\\Processor Frequency");
    update(g_hCpuPerfCounter, Series::CpuClock, L"\\Processor Information(_Total)\\% Processor Performance");
    update(g_hDiskCounter, Series::DiskActivity, L"% Disk Time", true);
    update(diskReadCounter, Series::DiskRead, L"Disk Read Bytes/sec", true);
    update(diskWriteCounter, Series::DiskWrite, L"Disk Write Bytes/sec", true);
}

void InitMetrics() {
    lastDetails = lastWireless = lastPing = 0;
    g_networkRate = {};
    g_prevIdleTime = g_prevKernelTime = g_prevUserTime = {};
    g_activeAdapter[0] = L'\0';
    g_lastSensorPoll = 0;
    g_localTemperatures = {};
    g_sensorStatus = {};
    ConfigureCounters(GetTickCount64(), g_config.showGPUTemp && !g_config.useLibreHardware);
    if (g_hPdhQuery) PdhCollectQueryData(g_hPdhQuery);
}

static void InitGpuTemperatureApis() {
    g_gpuTemperatureApisInitialized = true;
    // 1. Try NVIDIA NVML
    g_hNvmlDll = LoadLibraryW(L"nvml.dll");
    if (!g_hNvmlDll) g_hNvmlDll = LoadLibraryW(L"C:\\Program Files\\NVIDIA Corporation\\NVSMI\\nvml.dll");
    if (g_hNvmlDll) {
        g_nvmlInit = (nvmlInit_t)GetProcAddress(g_hNvmlDll, "nvmlInit_v2");
        if (!g_nvmlInit) g_nvmlInit = (nvmlInit_t)GetProcAddress(g_hNvmlDll, "nvmlInit");
        g_nvmlShutdown = (nvmlShutdown_t)GetProcAddress(g_hNvmlDll, "nvmlShutdown");
        g_nvmlDeviceGetHandleByIndex = (nvmlDeviceGetHandleByIndex_t)GetProcAddress(g_hNvmlDll, "nvmlDeviceGetHandleByIndex_v2");
        if (!g_nvmlDeviceGetHandleByIndex) g_nvmlDeviceGetHandleByIndex = (nvmlDeviceGetHandleByIndex_t)GetProcAddress(g_hNvmlDll, "nvmlDeviceGetHandleByIndex");
        g_nvmlDeviceGetTemperature = (nvmlDeviceGetTemperature_t)GetProcAddress(g_hNvmlDll, "nvmlDeviceGetTemperature");

        g_nvmlInitialized = g_nvmlInit && g_nvmlInit() == 0;
        if (g_nvmlInitialized && g_nvmlDeviceGetHandleByIndex && g_nvmlDeviceGetHandleByIndex(0, &g_nvmlDevice) != 0)
            g_nvmlDevice = NULL;
    }

    // 2. Try NVIDIA NVAPI
    if (!g_nvmlDevice) {
        g_hNvApiDll = LoadLibraryW(L"nvapi64.dll");
        if (!g_hNvApiDll) g_hNvApiDll = LoadLibraryW(L"nvapi.dll");
        if (g_hNvApiDll) {
            NvAPI_QueryInterface_t NvAPI_QueryInterface = (NvAPI_QueryInterface_t)GetProcAddress(g_hNvApiDll, "nvapi_QueryInterface");
            if (NvAPI_QueryInterface) {
                g_NvAPI_Initialize = (NvAPI_Initialize_t)NvAPI_QueryInterface(0x0150E828);
                g_NvAPI_EnumPhysicalGPUs = (NvAPI_EnumPhysicalGPUs_t)NvAPI_QueryInterface(0xE5AC921F);
                g_NvAPI_GPU_GetThermalSettings = (NvAPI_GPU_GetThermalSettings_t)NvAPI_QueryInterface(0xE3640A56);
                if (g_NvAPI_Initialize && g_NvAPI_Initialize() == 0) {
                    g_NvAPI_Unload = (NvAPI_Unload_t)NvAPI_QueryInterface(0xD22BDD7E);
                    if (g_NvAPI_EnumPhysicalGPUs) {
                        g_NvAPI_EnumPhysicalGPUs(g_nvGpuHandles, &g_nvGpuCount);
                    }
                }
            }
        }
    }

    // 3. Try AMD ADL
    g_hAdlDll = LoadLibraryW(L"atiadlxx.dll");
    if (!g_hAdlDll) g_hAdlDll = LoadLibraryW(L"atiadlxy.dll");
    if (g_hAdlDll) {
        g_ADL_Main_Control_Create = (ADL_MAIN_CONTROL_CREATE)GetProcAddress(g_hAdlDll, "ADL_Main_Control_Create");
        g_ADL_Main_Control_Destroy = (ADL_MAIN_CONTROL_DESTROY)GetProcAddress(g_hAdlDll, "ADL_Main_Control_Destroy");
        g_ADL_Overdrive5_Temperature_Get = (ADL_OVERDRIVE5_TEMPERATURE_GET)GetProcAddress(g_hAdlDll, "ADL_Overdrive5_Temperature_Get");
        g_adlInitialized = g_ADL_Main_Control_Create && g_ADL_Main_Control_Create(AllocateAdl, 1) == 0;
    }
}

static void CloseGpuTemperatureApis() {
    if (g_nvmlInitialized && g_nvmlShutdown) g_nvmlShutdown();
    g_nvmlInitialized = false;
    g_nvmlDevice = NULL;
    g_nvGpuCount = 0;
    if (g_hNvmlDll) { FreeLibrary(g_hNvmlDll); g_hNvmlDll = NULL; }
    if (g_hNvApiDll) {
        if (g_NvAPI_Unload) g_NvAPI_Unload();
        g_NvAPI_Unload = NULL;
        FreeLibrary(g_hNvApiDll);
        g_hNvApiDll = NULL;
    }
    if (g_hAdlDll) {
        if (g_adlInitialized && g_ADL_Main_Control_Destroy) g_ADL_Main_Control_Destroy();
        g_adlInitialized = false;
        FreeLibrary(g_hAdlDll);
        g_hAdlDll = NULL;
    }
    g_gpuTemperatureApisInitialized = false;
}

void CleanupMetrics() {
    CloseCounters();
    CloseGpuTemperatureApis();
}

void UpdateCPUTemp() {
    if (!g_config.showCPUTemp) return;

    if (g_config.useLibreHardware && g_lastSensorPoll != 0 && g_localTemperatures.cpu >= 0.0) {
        g_metrics.cpuTemp = g_localTemperatures.cpu;
        g_metrics.cpuTempEstimated = false;
        return;
    }

    // ACPI thermal zones are not identified CPU sensors; never label them as a CPU reading.
    g_metrics.cpuTemp = EstimateTemperature(g_metrics.cpuUsage, g_metrics.cpuTemp,
                                            g_metrics.cpuTempEstimated, 45.0, 50.0);
    g_metrics.cpuTempEstimated = true;
}

static double ReadNativeGpuTemperature() {
    if (!g_gpuTemperatureApisInitialized) InitGpuTemperatureApis();
    // 1. Query NVIDIA NVML
    if (g_nvmlInitialized && g_nvmlDevice && g_nvmlDeviceGetTemperature) {
        unsigned int temp = 0;
        if (g_nvmlDeviceGetTemperature(g_nvmlDevice, 0, &temp) == 0 && temp > 0 && temp < 125) {
            return temp;
        }
    }

    // 2. Query NVIDIA NVAPI
    if (g_NvAPI_GPU_GetThermalSettings && g_nvGpuCount > 0) {
        int hottest = 0;
        for (int adapter = 0; adapter < std::min(g_nvGpuCount, 64); ++adapter) {
            NV_GPU_THERMAL_SETTINGS settings = {};
            settings.version = static_cast<int>(sizeof(settings) | (2 << 16));
            if (g_NvAPI_GPU_GetThermalSettings(g_nvGpuHandles[adapter], NvThermalAll, &settings) != 0) continue;
            for (int i = 0; i < std::min(settings.count, NVAPI_MAX_THERMAL_SENSORS_PER_GPU); ++i) {
                const auto& sensor = settings.sensor[i];
                if (sensor.target == NvThermalGpu && sensor.currentTemp <= 150)
                    hottest = std::max(hottest, sensor.currentTemp);
            }
        }
        if (hottest > 0) return hottest;
    }

    // 3. Query AMD ADL
    if (g_adlInitialized && g_ADL_Overdrive5_Temperature_Get) {
        ADLTemperature adlTemp = { sizeof(ADLTemperature), 0 };
        if (g_ADL_Overdrive5_Temperature_Get(0, 0, &adlTemp) == 0) {
            if (adlTemp.iTemperature > 0 && adlTemp.iTemperature <= 150000) {
                return adlTemp.iTemperature / 1000.0;
            }
        }
    }

    return -1.0;
}

void UpdateGPUTemp() {
    if (!g_config.showGPUTemp) return;
    if (g_config.useLibreHardware) {
        double measured = g_localTemperatures.gpu;
        if (measured < 0.0) measured = ReadNativeGpuTemperature();
        if (measured >= 0.0) {
            g_metrics.gpuTemp = measured;
            g_metrics.gpuTempEstimated = false;
            return;
        }
    }
    g_metrics.gpuTemp = EstimateTemperature(g_metrics.gpuUsage, g_metrics.gpuTemp,
                                            g_metrics.gpuTempEstimated, 36.0, 38.0);
    g_metrics.gpuTempEstimated = true;
}

void UpdateGPU() {
    if (!g_config.showGPU && !g_config.showGPUTemp) return;

    g_metrics.gpuUsage = -1.0;
    if (g_pdhReady && g_hGpuCounter) {
        DWORD bufferSize = static_cast<DWORD>(g_gpuBuffer.size()), itemCount = 0;
        PDH_STATUS status = PdhGetFormattedCounterArrayW(
            g_hGpuCounter, PDH_FMT_DOUBLE, &bufferSize, &itemCount,
            g_gpuBuffer.empty() ? NULL : reinterpret_cast<PDH_FMT_COUNTERVALUE_ITEM_W*>(g_gpuBuffer.data()));
        if (static_cast<DWORD>(status) == PDH_MORE_DATA && bufferSize > 0) {
            g_gpuBuffer.resize(bufferSize);
            status = PdhGetFormattedCounterArrayW(
                g_hGpuCounter, PDH_FMT_DOUBLE, &bufferSize, &itemCount,
                reinterpret_cast<PDH_FMT_COUNTERVALUE_ITEM_W*>(g_gpuBuffer.data()));
        }
        if (status == ERROR_SUCCESS && itemCount > 0) {
            const auto* pItems = reinterpret_cast<const PDH_FMT_COUNTERVALUE_ITEM_W*>(g_gpuBuffer.data());
            g_gpuUsage.Reset();
            for (DWORD i = 0; i < itemCount; i++) {
                if (pItems[i].FmtValue.CStatus == PDH_CSTATUS_VALID_DATA ||
                    pItems[i].FmtValue.CStatus == PDH_CSTATUS_NEW_DATA) {
                    g_gpuUsage.Add(pItems[i].szName, pItems[i].FmtValue.doubleValue);
                }
            }
            g_metrics.gpuUsage = g_gpuUsage.Usage();
        }
    }
    UpdateGPUTemp();
}

void UpdateDisk() {
    auto rate = [](PDH_HCOUNTER counter) {
        PDH_FMT_COUNTERVALUE v{};
        return g_pdhReady && counter && PdhGetFormattedCounterValue(counter,PDH_FMT_DOUBLE,nullptr,&v) == ERROR_SUCCESS &&
            (v.CStatus == PDH_CSTATUS_VALID_DATA || v.CStatus == PDH_CSTATUS_NEW_DATA) ? v.doubleValue : -1.0;
    };
    g_metrics.diskRead = rate(diskReadCounter);
    g_metrics.diskWrite = rate(diskWriteCounter);
    g_metrics.diskUsage = -1.0;
    if (g_pdhReady && g_hDiskCounter) {
        PDH_FMT_COUNTERVALUE cv;
        if (PdhGetFormattedCounterValue(g_hDiskCounter, PDH_FMT_DOUBLE, NULL, &cv) == ERROR_SUCCESS) {
            if (cv.CStatus == PDH_CSTATUS_VALID_DATA || cv.CStatus == PDH_CSTATUS_NEW_DATA) {
                g_metrics.diskUsage = std::clamp(cv.doubleValue, 0.0, 100.0);
            }
        }
    }

    if (!g_config.Shown(Series::FreeSpace) && !g_config.Watches(Alert::DiskFree)) return;
    ULARGE_INTEGER freeBytesAvailable, totalBytes, totalFreeBytes;
    if (GetDiskFreeSpaceExW(g_config.targetDrive, &freeBytesAvailable, &totalBytes, &totalFreeBytes)) {
        g_metrics.diskFreeGB = (double)freeBytesAvailable.QuadPart / (1024.0 * 1024.0 * 1024.0);
    } else {
        g_metrics.diskFreeGB = -1.0;
    }
}

void UpdateCPU() {
    if (!g_config.showCPU && !g_config.showCPUTemp) return;

    FILETIME idleTime, kernelTime, userTime;
    if (GetSystemTimes(&idleTime, &kernelTime, &userTime)) {
        ULONGLONG idle = FileTimeToUint64(idleTime);
        ULONGLONG kernel = FileTimeToUint64(kernelTime);
        ULONGLONG user = FileTimeToUint64(userTime);

        ULONGLONG prevIdle = FileTimeToUint64(g_prevIdleTime);
        ULONGLONG prevKernel = FileTimeToUint64(g_prevKernelTime);
        ULONGLONG prevUser = FileTimeToUint64(g_prevUserTime);

        ULONGLONG total = (kernel - prevKernel) + (user - prevUser);
        ULONGLONG totalIdle = idle - prevIdle;

        if (total > 0 && prevKernel != 0) {
            g_metrics.cpuUsage = std::clamp((double)(total - totalIdle) * 100.0 / total, 0.0, 100.0);
        }

        g_prevIdleTime = idleTime;
        g_prevKernelTime = kernelTime;
        g_prevUserTime = userTime;
    }

    g_metrics.cpuClockGHz = -1.0;
    if (g_pdhReady && g_hCpuFreqCounter && g_hCpuPerfCounter) {
        PDH_FMT_COUNTERVALUE freq = {}, perf = {};
        if (PdhGetFormattedCounterValue(g_hCpuFreqCounter, PDH_FMT_DOUBLE, NULL, &freq) == ERROR_SUCCESS &&
            PdhGetFormattedCounterValue(g_hCpuPerfCounter, PDH_FMT_DOUBLE, NULL, &perf) == ERROR_SUCCESS &&
            (freq.CStatus == PDH_CSTATUS_VALID_DATA || freq.CStatus == PDH_CSTATUS_NEW_DATA) &&
            (perf.CStatus == PDH_CSTATUS_VALID_DATA || perf.CStatus == PDH_CSTATUS_NEW_DATA) &&
            freq.doubleValue > 0.0 && perf.doubleValue > 0.0) {
            g_metrics.cpuClockGHz = (freq.doubleValue * perf.doubleValue) / 100000.0;
        }
    }

    UpdateCPUTemp();
}

void UpdateMemory() {
    if (!g_config.showRAM) return;

    MEMORYSTATUSEX memInfo;
    memInfo.dwLength = sizeof(MEMORYSTATUSEX);
    if (GlobalMemoryStatusEx(&memInfo)) {
        constexpr double GiB = 1024.0 * 1024.0 * 1024.0;
        g_metrics.memUsage = (double)memInfo.dwMemoryLoad;
        g_metrics.memTotalGB = (double)memInfo.ullTotalPhys / GiB;
        g_metrics.memUsedGB = (double)(memInfo.ullTotalPhys - memInfo.ullAvailPhys) / GiB;
        g_metrics.memCommitGB = memInfo.ullTotalPageFile >= memInfo.ullAvailPageFile
            ? (double)(memInfo.ullTotalPageFile - memInfo.ullAvailPageFile) / GiB : -1.0;
    }
}

// MibIfTableNormalWithoutStatistics (Windows 10 1703+) is missing from older MinGW headers.
static DWORD AdapterStates(PMIB_IF_TABLE2* table) {
    return GetIfTable2Ex(static_cast<MIB_IF_TABLE_LEVEL>(2), table);
}

static bool ReadNetworkSnapshot(bool statesOnly) {
    PMIB_IF_TABLE2 pIfTable = nullptr;
    if ((statesOnly ? AdapterStates(&pIfTable) : GetIfTable2(&pIfTable)) != NO_ERROR) return false;
    g_ifSnapshot.clear();
    const bool specific = g_config.netAdapter[0] != L'\0';
    bool hasHardwareUp = false;
    if (!specific) {
        for (ULONG i = 0; i < pIfTable->NumEntries; i++) {
            MIB_IF_ROW2* row = &pIfTable->Table[i];
            if (!IsIgnoredAdapter(row) && row->OperStatus == IfOperStatusUp &&
                row->InterfaceAndOperStatusFlags.HardwareInterface) {
                hasHardwareUp = true;
                break;
            }
        }
    }
    for (ULONG i = 0; i < pIfTable->NumEntries; i++) {
        MIB_IF_ROW2* row = &pIfTable->Table[i];
        if (IsIgnoredAdapter(row) || row->OperStatus != IfOperStatusUp) continue;
        if (specific) {
            wchar_t id[64];
            FormatAdapterGuid(row->InterfaceGuid, id, _countof(id));
            if (_wcsicmp(id, g_config.netAdapter) != 0) continue;
        } else if (hasHardwareUp && !row->InterfaceAndOperStatusFlags.HardwareInterface) {
            continue;
        }
        if (statesOnly && (GetIfEntry2(row) != NO_ERROR || row->OperStatus != IfOperStatusUp)) {
            FreeMibTable(pIfTable);
            return false;
        }
        g_ifSnapshot.push_back({row->InterfaceLuid.Value, {row->InOctets, row->OutOctets}});
    }
    FreeMibTable(pIfTable);
    return true;
}

void UpdateNetwork() {
    if (!g_config.showNet) {
        g_networkRate.Reset();
        return;
    }

    if (_wcsicmp(g_activeAdapter, g_config.netAdapter) != 0) {
        wcscpy_s(g_activeAdapter, g_config.netAdapter);
        g_networkRate = {};
    }

    // Retry with a complete table if the driver disappeared during sampling or Windows lacks the fast API.
    if (ReadNetworkSnapshot(true) || ReadNetworkSnapshot(false)) {
        g_networkRate.Sample(g_ifSnapshot, GetTickCount64());
        g_metrics.downloadSpeed = g_networkRate.download;
        g_metrics.uploadSpeed = g_networkRate.upload;
        g_metrics.receivedMB = g_networkRate.received / 1048576.0;
        g_metrics.sentMB = g_networkRate.sent / 1048576.0;
    } else {
        g_metrics.downloadSpeed = -1.0;
        g_metrics.uploadSpeed = -1.0;
        g_networkRate.Reset();
    }
}

void UpdateBattery() {
    if (!g_config.showBattery) return;

    SYSTEM_POWER_STATUS sps;
    if (GetSystemPowerStatus(&sps)) {
        if (sps.BatteryFlag != 128 && sps.BatteryFlag != 255 && sps.BatteryLifePercent != 255) {
            g_metrics.hasBattery = true;
            g_metrics.batteryPercent = (double)sps.BatteryLifePercent;
            g_metrics.batteryCharging = (sps.BatteryFlag & 8) != 0 || (sps.ACLineStatus == 1 && sps.BatteryLifePercent < 100);
            g_metrics.batterySeconds = (!g_metrics.batteryCharging && sps.BatteryLifeTime != (DWORD)-1 &&
                                        sps.BatteryLifeTime < 86400 * 14) ? (int)sps.BatteryLifeTime : -1;
        } else if (sps.ACLineStatus == 1) {
            g_metrics.hasBattery = false;
            g_metrics.batteryPercent = 100.0;
            g_metrics.batteryCharging = false;
            g_metrics.batterySeconds = -1;
        } else {
            g_metrics.hasBattery = false;
            g_metrics.batterySeconds = -1;
        }
    }
}

static double WifiQuality() {
    HANDLE client;
    DWORD version;
    if (WlanOpenHandle(2,nullptr,&version,&client) != ERROR_SUCCESS) return -1;
    WLAN_INTERFACE_INFO_LIST* list = nullptr;
    double result = -1;
    if (WlanEnumInterfaces(client,nullptr,&list) == ERROR_SUCCESS) {
        for (DWORD i = 0; i < list->dwNumberOfItems; ++i) {
            auto& item = list->InterfaceInfo[i];
            if (item.isState != wlan_interface_state_connected) continue;
            DWORD size;
            void* data = nullptr;
            if (WlanQueryInterface(client,&item.InterfaceGuid,wlan_intf_opcode_current_connection,nullptr,&size,&data,nullptr) == ERROR_SUCCESS) {
                if (size >= sizeof(WLAN_CONNECTION_ATTRIBUTES))
                    result = static_cast<WLAN_CONNECTION_ATTRIBUTES*>(data)->wlanAssociationAttributes.wlanSignalQuality;
                WlanFreeMemory(data);
                break;
            }
        }
        WlanFreeMemory(list);
    }
    WlanCloseHandle(client,nullptr);
    return result;
}

static double GatewayLatency() {
    MIB_IPFORWARD_TABLE2* table = nullptr;
    if (GetIpForwardTable2(AF_INET,&table) != NO_ERROR) return -1;
    ULONG best = ULONG_MAX, gateway = 0;
    for (ULONG i = 0; i < table->NumEntries; ++i) {
        const auto& route = table->Table[i];
        if (route.DestinationPrefix.PrefixLength || !route.NextHop.Ipv4.sin_addr.s_addr) continue;
        MIB_IPINTERFACE_ROW iface{};
        iface.Family = AF_INET;
        iface.InterfaceLuid = route.InterfaceLuid;
        if (GetIpInterfaceEntry(&iface) != NO_ERROR || !iface.Connected || route.Metric + iface.Metric >= best) continue;
        best = route.Metric + iface.Metric;
        gateway = route.NextHop.Ipv4.sin_addr.s_addr;
    }
    FreeMibTable(table);
    if (!gateway) return -1;
    HANDLE client = IcmpCreateFile();
    if (client == INVALID_HANDLE_VALUE) return -1;
    struct { ICMP_ECHO_REPLY reply; BYTE extra[32]; } buffer{};
    DWORD replies = IcmpSendEcho(client,gateway,nullptr,0,nullptr,&buffer,sizeof(buffer),120);
    IcmpCloseHandle(client);
    return replies && buffer.reply.Status == IP_SUCCESS ? double(buffer.reply.RoundTripTime) : -1;
}

void UpdateAllMetrics() {
    ULONGLONG now = GetTickCount64();
    if (!g_config.Shown(Series::Wifi)) lastWireless = 0;
    else if (!lastWireless || now - lastWireless >= 5000) {
        lastWireless = now;
        g_metrics.wifi = WifiQuality();
    }
    if (!g_config.Shown(Series::Latency)) lastPing = 0;
    else if (!lastPing || now - lastPing >= 2000) {
        lastPing = now;
        g_metrics.latency = GatewayLatency();
    }
    if (!g_config.useLibreHardware || !(g_config.selection >> Series::Vram)) {
        lastDetails = 0;
        g_metrics.hardware = {};
    } else if (!lastDetails || now - lastDetails >= 5000) {
        lastDetails = now;
        g_detailsRunning = true;
        g_metrics.hardware = ReadHardwareDetails(g_config.Shown(Series::SsdTemp),
            g_config.Shown(Series::Health) || g_config.Shown(Series::Discharge));
    }
    if (g_config.useLibreHardware && (g_config.showCPUTemp || g_config.showGPUTemp)) {
        if (g_lastSensorPoll == 0 || now - g_lastSensorPoll >= 2000) {
            g_lastSensorPoll = now;
            g_sensorStatus = ReadHardwareTemperatures();
            g_localTemperatures = g_sensorStatus.temperatures;
        }
    } else {
        g_lastSensorPoll = 0;
        g_localTemperatures = {};
    }
    if (!g_config.useLibreHardware) {
        if (g_sensorStatus.checked || g_detailsRunning) {
            CloseHardwareSensors();
            g_detailsRunning = false;
            g_sensorStatus = {};
        }
        if (g_gpuTemperatureApisInitialized) CloseGpuTemperatureApis();
    }
    ConfigureCounters(now, g_config.showGPUTemp && g_localTemperatures.gpu < 0);
    g_pdhReady = g_hPdhQuery && PdhCollectQueryData(g_hPdhQuery) == ERROR_SUCCESS;
    UpdateCPU();
    UpdateGPU();
    UpdateDisk();
    UpdateMemory();
    UpdateNetwork();
    UpdateBattery();
}

// ponytail: one worker coalesces refresh requests; split backends if sampling latency demands it.
static std::mutex g_mutex;
static std::condition_variable g_wake;
static std::thread g_thread;
static MonitorConfig g_pendingConfig;
static MonitorConfig g_sampleConfig;
static ULONGLONG g_sampleTime = 0;
static SystemMetrics g_snapshot = ::g_metrics;
static HardwareSensorStatus g_sensorSnapshot;
static bool g_requested = false;
static bool g_stop = false;
static bool g_probeRequested = false;
static DWORD g_threadId = 0;
static HWND g_notifyWindow = NULL;

static void Run() {
    HRESULT com = CoInitializeEx(NULL, COINIT_MULTITHREADED);
    bool cancellable = SUCCEEDED(com) && SUCCEEDED(CoEnableCallCancellation(NULL));
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        g_threadId = GetCurrentThreadId();
    }
    InitMetrics();
    for (;;) {
        MonitorConfig config;
        bool sample;
        bool probe;
        {
            std::unique_lock<std::mutex> lock(g_mutex);
            g_wake.wait(lock, [] { return g_stop || g_requested || g_probeRequested; });
            if (g_stop) break;
            config = g_pendingConfig;
            sample = g_requested;
            probe = g_probeRequested;
            g_requested = false;
            g_probeRequested = false;
        }
        if (sample) {
            g_config = config;
            g_config.showCPU |= config.Watches(Alert::Cpu) || config.Shown(Series::CpuClock);
            g_config.showGPU |= config.Watches(Alert::Gpu);
            g_config.showCPUTemp |= (config.Watches(Alert::CpuTemp) || config.rules.sensorLoss) && config.useLibreHardware;
            g_config.showGPUTemp |= (config.Watches(Alert::GpuTemp) || config.rules.sensorLoss) && config.useLibreHardware;
            g_config.showRAM |= config.Watches(Alert::Ram);
            g_config.showBattery |= config.Watches(Alert::Battery) || config.Shown(Series::Remaining) || config.Shown(Series::Discharge);
            g_config.showNet |= config.Shown(Series::Received) || config.Shown(Series::Sent);
            UpdateAllMetrics();
        }
        if (probe && config.useLibreHardware) g_sensorStatus = ReadHardwareTemperatures();
        {
            std::lock_guard<std::mutex> lock(g_mutex);
            g_snapshot = g_metrics;
            if (sample) {
                g_sampleConfig = config;
                g_sampleTime = GetTickCount64();
            }
            if (!g_probeRequested) g_sensorSnapshot = g_sensorStatus;
        }
        if (g_notifyWindow) PostMessageW(g_notifyWindow, WM_METRICS_READY, 0, 0);
    }
    CleanupMetrics();
    CloseHardwareSensors();
    if (cancellable) CoDisableCallCancellation(NULL);
    if (SUCCEEDED(com)) CoUninitialize();
}
} // namespace sampling

bool InitMetrics(HWND notifyWindow) {
    std::lock_guard<std::mutex> lock(sampling::g_mutex);
    if (sampling::g_thread.joinable()) return true;
    sampling::g_pendingConfig = g_config;
    sampling::g_config = g_config;
    sampling::g_metrics = sampling::g_snapshot = g_metrics;
    sampling::g_sensorSnapshot = {};
    sampling::g_notifyWindow = notifyWindow;
    sampling::g_threadId = 0;
    sampling::g_probeRequested = false;
    sampling::g_stop = false;
    sampling::g_requested = true;
    try { sampling::g_thread = std::thread(sampling::Run); }
    catch (const std::system_error&) { return false; }
    return true;
}

void CleanupMetrics() {
    DWORD threadId;
    {
        std::lock_guard<std::mutex> lock(sampling::g_mutex);
        sampling::g_stop = true;
        threadId = sampling::g_threadId;
    }
    sampling::g_wake.notify_one();
    if (threadId) CoCancelCall(threadId, 0);
    if (sampling::g_thread.joinable()) sampling::g_thread.join();
}

static bool dashboardSampling = false;

void SetDashboardSampling(bool enabled) {
    if (enabled == dashboardSampling) return;
    dashboardSampling = enabled;
    UpdateAllMetrics();
}

void UpdateAllMetrics() {
    std::lock_guard<std::mutex> lock(sampling::g_mutex);
    if (!sampling::g_thread.joinable()) return;
    sampling::g_pendingConfig = MonitoringConfig();
    if (dashboardSampling) {
        auto& c = sampling::g_pendingConfig;
        c.showCPU = c.showGPU = c.showCPUTemp = c.showGPUTemp = true;
        c.showRAM = c.showDisk = c.showNet = c.showBattery = true;
        c.selection |= Series::base | Series::bit(Series::CpuClock);
    }
    sampling::g_requested = true;
    sampling::g_wake.notify_one();
}

SystemMetrics GetLatestMetrics(MonitorConfig* sampled, ULONGLONG* sampledAt) {
    std::lock_guard<std::mutex> lock(sampling::g_mutex);
    if (sampled) *sampled = sampling::g_sampleConfig;
    if (sampledAt) *sampledAt = sampling::g_sampleTime;
    return sampling::g_snapshot;
}

bool RequestHardwareSensorRefresh() {
    std::lock_guard<std::mutex> lock(sampling::g_mutex);
    if (!g_config.useLibreHardware || !sampling::g_thread.joinable()) return false;
    sampling::g_probeRequested = true;
    sampling::g_sensorSnapshot = {};
    sampling::g_wake.notify_one();
    return true;
}

std::vector<NetworkAdapterInfo> ListNetworkAdapters() {
    std::vector<NetworkAdapterInfo> result;
    PMIB_IF_TABLE2 pIfTable = NULL;
    if (sampling::AdapterStates(&pIfTable) != NO_ERROR && GetIfTable2(&pIfTable) != NO_ERROR) return result;
    for (ULONG i = 0; i < pIfTable->NumEntries; i++) {
        MIB_IF_ROW2* row = &pIfTable->Table[i];
        if (sampling::IsIgnoredAdapter(row) || !row->Alias[0]) continue;
        wchar_t id[64];
        sampling::FormatAdapterGuid(row->InterfaceGuid, id, _countof(id));
        bool up = row->OperStatus == IfOperStatusUp;
        if (!up && !row->InterfaceAndOperStatusFlags.HardwareInterface) continue;
        result.push_back({id, row->Alias, up});
    }
    FreeMibTable(pIfTable);
    std::sort(result.begin(), result.end(), [](const NetworkAdapterInfo& a, const NetworkAdapterInfo& b) {
        if (a.up != b.up) return a.up > b.up;
        return _wcsicmp(a.name.c_str(), b.name.c_str()) < 0;
    });
    return result;
}

HardwareSensorStatus GetHardwareSensorStatus() {
    std::lock_guard<std::mutex> lock(sampling::g_mutex);
    return sampling::g_sensorSnapshot;
}
