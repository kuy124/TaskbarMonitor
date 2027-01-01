using System;
using System.Globalization;
using System.IO;
using System.Management;
using System.Runtime.InteropServices;
using System.Text.RegularExpressions;
using LibreHardwareMonitor.Hardware;
using LibreHardwareMonitor.PawnIo;
using Microsoft.Win32;

namespace TaskbarMonitor.Sensors
{
    internal static class SensorSource
    {
        internal static int Rank(int source, bool cpu)
        {
            if (cpu)
            {
                switch (source)
                {
                    case 5: return 100;
                    case 4: return 95;
                    case 3: return 90;
                    case 2: return 89;
                    case 1: return 88;
                    case 10: return 87;
                    case 9: return 84;
                    case 13: return 83;
                    case 7: return 82;
                    case 8: return 75;
                    case 6: return 70;
                    case 11: return 60;
                    case 12: return 50;
                    default: return -1;
                }
            }
            switch (source)
            {
                case 2: return 100;
                case 11: return 99;
                case 13: return 98;
                case 12: return 97;
                case 5: return 96;
                case 6: return 95;
                case 1: return 94;
                case 15: return 93;
                case 14: return 92;
                case 4: return 91;
                case 10: return 89;
                case 9: return 88;
                case 7: return 87;
                case 8: return 82;
                case 3: return 80;
                default: return -1;
            }
        }

        internal static bool Better(int candidate, int current, bool cpu)
        {
            return Rank(candidate, cpu) > Rank(current, cpu);
        }
    }

    internal static class HardwareEngine
    {
        [StructLayout(LayoutKind.Sequential)]
        private struct AdapterInfo
        {
            internal uint Handle;
            internal uint LuidLow;
            internal int LuidHigh;
            internal uint Sources;
            internal int PrecisePresentRegions;
        }

        [StructLayout(LayoutKind.Sequential)]
        private struct AdapterList
        {
            internal uint Count;
            internal IntPtr Adapters;
        }

        [StructLayout(LayoutKind.Sequential)]
        private struct AdapterPerformance
        {
            internal uint PhysicalAdapterIndex;
            internal ulong MemoryFrequency, MaxMemoryFrequency, MaxMemoryFrequencyOC, MemoryBandwidth, PcieBandwidth;
            internal uint FanRpm, Power, Temperature;
            internal byte PowerStateOverride;
        }

        [StructLayout(LayoutKind.Sequential)]
        private struct AdapterQuery
        {
            internal uint Handle;
            internal int Type;
            internal IntPtr Data;
            internal uint Size;
        }

        [StructLayout(LayoutKind.Sequential)]
        private struct ApplicationId
        {
            internal uint Data1;
            internal ushort Data2, Data3;
            [MarshalAs(UnmanagedType.ByValArray, SizeConst = 8)]
            internal byte[] Data4;
        }

        [StructLayout(LayoutKind.Sequential)]
        private struct InitArgs
        {
            internal uint Size;
            internal byte Version;
            internal uint AppVersion;
            internal uint Flags;
            internal uint SupportedVersion;
            internal ApplicationId ApplicationUID;
        }

        [StructLayout(LayoutKind.Sequential)]
        private struct ApiHandle { internal IntPtr Value; }
        [StructLayout(LayoutKind.Sequential)]
        private struct DeviceHandle { internal IntPtr Value; }
        [StructLayout(LayoutKind.Sequential)]
        private struct IntelTemperatureProperties { internal uint Size; internal byte Version; internal int Type; internal double Maximum; }
        [StructLayout(LayoutKind.Sequential)]
        private struct SysmanTemperatureProperties
        {
            internal uint TypeId; internal IntPtr Next; internal int Type; internal uint OnSubdevice, Subdevice;
            internal double Maximum; internal uint Critical, Threshold1, Threshold2;
        }

        [DllImport("gdi32.dll")]
        private static extern int D3DKMTEnumAdapters2(ref AdapterList adapters);
        [DllImport("gdi32.dll")]
        private static extern int D3DKMTQueryAdapterInfo(ref AdapterQuery query);
        [DllImport("gdi32.dll")]
        private static extern int D3DKMTCloseAdapter(ref uint handle);

        [DllImport("ControlLib.dll", CallingConvention = CallingConvention.Cdecl)]
        private static extern int ctlInit(ref InitArgs arguments, out ApiHandle handle);
        [DllImport("ControlLib.dll", CallingConvention = CallingConvention.Cdecl)]
        private static extern int ctlEnumerateDevices(ApiHandle api, ref uint count, [Out] DeviceHandle[] devices);
        [DllImport("ControlLib.dll", CallingConvention = CallingConvention.Cdecl)]
        private static extern int ctlEnumTemperatureSensors(DeviceHandle device, ref uint count, [Out] IntPtr[] sensors);
        [DllImport("ControlLib.dll", CallingConvention = CallingConvention.Cdecl)]
        private static extern int ctlTemperatureGetProperties(IntPtr sensor, ref IntelTemperatureProperties properties);
        [DllImport("ControlLib.dll", CallingConvention = CallingConvention.Cdecl)]
        private static extern int ctlTemperatureGetState(IntPtr sensor, out double value);
        [DllImport("ControlLib.dll", CallingConvention = CallingConvention.Cdecl)]
        private static extern int ctlClose(ApiHandle api);

        [DllImport("kernel32.dll", CharSet = CharSet.Unicode, ExactSpelling = true)]
        private static extern IntPtr LoadLibraryExW(string path, IntPtr reserved, uint flags);
        [DllImport("kernel32.dll", CharSet = CharSet.Ansi, ExactSpelling = true)]
        private static extern IntPtr GetProcAddress(IntPtr module, string name);
        [DllImport("kernel32.dll")]
        private static extern bool FreeLibrary(IntPtr module);

        private delegate int SysmanInit(uint flags);
        private delegate int SysmanDrivers(ref uint count, [Out] IntPtr[] drivers);
        private delegate int SysmanEnumerate(IntPtr parent, ref uint count, [Out] IntPtr[] items);
        private delegate int SysmanProperties(IntPtr sensor, ref SysmanTemperatureProperties properties);
        private delegate int SysmanState(IntPtr sensor, out double value);

        [DllImport("nvml.dll", CallingConvention = CallingConvention.Cdecl)]
        private static extern int nvmlInit_v2();
        [DllImport("nvml.dll", CallingConvention = CallingConvention.Cdecl)]
        private static extern int nvmlShutdown();
        [DllImport("nvml.dll", CallingConvention = CallingConvention.Cdecl)]
        private static extern int nvmlDeviceGetCount_v2(out uint count);
        [DllImport("nvml.dll", CallingConvention = CallingConvention.Cdecl)]
        private static extern int nvmlDeviceGetHandleByIndex_v2(uint index, out IntPtr device);
        [DllImport("nvml.dll", CallingConvention = CallingConvention.Cdecl)]
        private static extern int nvmlDeviceGetTemperature(IntPtr device, int sensor, out uint temperature);

        private static DateTime nextProbe;
        private static Computer sensorComputer;
        private static readonly Version MinimumPawnIoVersion = new Version(2, 1);
        private static readonly Regex CoreTemperatureName = new Regex(
            @"^(?:(?:CPU )?(?:[PE]-)?Core #[0-9]+|CCD[0-9]+ \(Tdie\))$", RegexOptions.CultureInvariant);
        private static readonly Regex CpuZoneName = new Regex(
            @"(?:^|[\\.\s_])(?:T?CPU(?:TEMP|S|T|Z)?|PROC(?:ESSOR)?)(?=[0-9]|$|[\\.\s_])",
            RegexOptions.IgnoreCase | RegexOptions.CultureInvariant);
        private static readonly Regex OtherZoneName = new Regex(
            @"(?:^|[\\.\s_])(?:[DI]?GPU|GFX|VGA|BAT(?:T|TERY)?|SKIN|VRM|SSD|NVME|PMIC)(?=[0-9]|$|[\\.\s_])",
            RegexOptions.IgnoreCase | RegexOptions.CultureInvariant);
        private static double cachedCpu = -1, cachedGpu = -1;
        private static int cachedCpuSource, cachedGpuSource;
        internal static bool DriverGpuSupported { get; private set; }
        private static bool igclAttempted, igclReady, nvmlAttempted, nvmlReady;
        private static IntPtr sysmanLibrary;
        private static DateTime nextSysmanProbe;
        private static ApiHandle igclApi;

        internal static bool Valid(double value)
        {
            return !Double.IsNaN(value) && !Double.IsInfinity(value) && value > 0 && value <= 150;
        }

        private static bool SupportsDirectCpu()
        {
            if (!Environment.Is64BitOperatingSystem) return false;
            string vendor = Registry.GetValue(@"HKEY_LOCAL_MACHINE\HARDWARE\DESCRIPTION\System\CentralProcessor\0",
                "VendorIdentifier", null) as string;
            return vendor == "GenuineIntel" || vendor == "AuthenticAMD";
        }

        internal static int CpuDriverStatus()
        {
            int flags = 0;
            TryRead(delegate {
                if (!SupportsDirectCpu()) return;
                flags = 4;
                if (PawnIo.IsInstalled && PawnIo.Version >= MinimumPawnIoVersion) flags |= 1;
            });
            return flags;
        }

        private static double Hottest(double current, double value)
        {
            return Valid(value) ? Math.Max(current, value) : current;
        }

        private static bool TryRead(Action action)
        {
            try { action(); return true; }
            catch (Exception error)
            {
                if (!(error is IOException || error is UnauthorizedAccessException ||
                    error is System.Security.SecurityException || error is DllNotFoundException ||
                    error is EntryPointNotFoundException || error is BadImageFormatException ||
                    error is ManagementException || error is COMException || error is ArgumentException ||
                    error is InvalidOperationException || error is OverflowException ||
                    error is TypeInitializationException || error is NotSupportedException)) throw;
                return false;
            }
        }

        private static void Offer(double value, int source, bool cpu, ref double target, ref int targetSource)
        {
            if (!Valid(value) || !SensorSource.Better(source, targetSource, cpu)) return;
            target = value;
            targetSource = source;
        }

        internal static void Read(ref double cpu, ref double gpu, ref int cpuSource, ref int gpuSource)
        {
            if (DateTime.UtcNow >= nextProbe)
            {
                cachedCpu = cachedGpu = -1;
                cachedCpuSource = cachedGpuSource = 0;
                TryRead(delegate { ReadCpu(ref cachedCpu, ref cachedCpuSource); });
                if (cachedCpuSource == 0) TryRead(delegate { WmiThermalZone(ref cachedCpu, ref cachedCpuSource); });
                if (cachedCpuSource == 0) TryRead(delegate { ThermalZoneCounters(ref cachedCpu, ref cachedCpuSource); });
                TryRead(delegate { EmbeddedGpu(ref cachedGpu, ref cachedGpuSource); });
                if (SensorSource.Better(11, cachedGpuSource, false))
                    TryRead(delegate { NvmlGpu(ref cachedGpu, ref cachedGpuSource); });
                if (SensorSource.Better(13, cachedGpuSource, false))
                    TryRead(delegate { AdlxGpu(ref cachedGpu, ref cachedGpuSource); });
                if (SensorSource.Better(5, cachedGpuSource, false))
                    TryRead(delegate { IntelGpu(ref cachedGpu, ref cachedGpuSource); });
                if (SensorSource.Better(6, cachedGpuSource, false))
                    TryRead(delegate { SysmanGpu(ref cachedGpu, ref cachedGpuSource); });
                if (SensorSource.Better(4, cachedGpuSource, false))
                    TryRead(delegate { WddmGpu(ref cachedGpu, ref cachedGpuSource); });
                nextProbe = DateTime.UtcNow.AddSeconds(5);
            }
            Offer(cachedCpu, cachedCpuSource, true, ref cpu, ref cpuSource);
            Offer(cachedGpu, cachedGpuSource, false, ref gpu, ref gpuSource);
        }

        internal static int CpuTemperatureSource(string name)
        {
            switch (name)
            {
                case "CPU Package": return 5;
                case "Core (Tdie)": return 4;
                case "Core (Tctl/Tdie)": return 3;
                case "Core Average": return 2;
                case "CPU Core":
                case "CPU Cores":
                case "Core Max":
                case "CCDs Max (Tdie)": return 1;
                default: return CoreTemperatureName.IsMatch(name) ? 1 : 0;
            }
        }

        private static Computer GetSensorComputer()
        {
            if (sensorComputer == null)
            {
                Computer computer = new Computer();
                try { computer.Open(); }
                catch { TryRead(computer.Close); throw; }
                TryRead(delegate { computer.IsCpuEnabled = SupportsDirectCpu(); });
                TryRead(delegate { computer.IsGpuEnabled = true; });
                sensorComputer = computer;
            }
            return sensorComputer;
        }

        // The native CLR host returns one Int32 per call. Cache one coherent probe in thousandths.
        private static readonly double[] details = new double[9];
        internal static int Detail(int index)
        {
            double value = details[index];
            return value >= 0 && value < 2000000 ? (int)Math.Round(value * 1000) : -1;
        }

        internal static int ReadDetails(string options)
        {
            for (int i = 0; i < details.Length; ++i) details[i] = -1;
            Computer computer = GetSensorComputer();
            TryRead(delegate { computer.IsStorageEnabled = options.Contains("S"); });
            TryRead(delegate { computer.IsBatteryEnabled = options.Contains("B"); });
            foreach (IHardware h in computer.Hardware)
            {
                HardwareType type = h.HardwareType;
                bool gpu = type == HardwareType.GpuNvidia || type == HardwareType.GpuAmd || type == HardwareType.GpuIntel;
                if (!gpu && type != HardwareType.Cpu && type != HardwareType.Storage && type != HardwareType.Battery) continue;
                if (!TryRead(h.Update)) continue;
                double used = -1, total = -1, clock = -1, watts = -1, fan = -1;
                foreach (ISensor s in h.Sensors)
                {
                    if (!s.Value.HasValue || float.IsNaN(s.Value.Value) || float.IsInfinity(s.Value.Value)) continue;
                    double v = s.Value.Value;
                    string name = s.Name;
                    if (type == HardwareType.Battery && name == "Degradation Level" && v <= 100) {
                        // A new battery can hold more than its nominal design capacity.
                        details[8] = Math.Min(100,100-v);
                        continue;
                    }
                    if (v < 0 || (v == 0 && s.SensorType == SensorType.Power)) continue;
                    if (gpu) {
                        if (s.SensorType == SensorType.SmallData) {
                            if (name == "GPU Memory Used" || name == "D3D Dedicated Memory Used") used = v / 1024;
                            if (name == "GPU Memory Total" || name == "D3D Dedicated Memory Total") total = v / 1024;
                        }
                        if (s.SensorType == SensorType.Clock && name == "GPU Core") clock = v;
                        if (s.SensorType == SensorType.Power && (name == "GPU Power" || name == "GPU Package" || name == "GPU Board Power" || name == "GPU PPT" || name == "GPU Total" || name == "GPU Core")) watts = Math.Max(watts,v);
                        if (s.SensorType == SensorType.Fan) fan = Math.Max(fan,v);
                    } else if (type == HardwareType.Cpu && s.SensorType == SensorType.Power && name == "CPU Package") details[3] = v;
                    else if (type == HardwareType.Battery) {
                        if (name == "Discharge Rate" && s.SensorType == SensorType.Power) details[7] = v;
                    } else if (type == HardwareType.Storage && s.SensorType == SensorType.Temperature && Valid(v)) {
                        var disk = h as LibreHardwareMonitor.Hardware.Storage.StorageDevice;
                        if (disk != null && (disk.Storage.IsSSD || disk.Storage.IsNVMe)) details[6] = Math.Max(details[6],v);
                    }
                }
                if (gpu && (total > details[1] || (details[1] < 0 && (used >= 0 || clock >= 0 || fan >= 0 || watts >= 0)))) {
                    details[0] = used; details[1] = total; details[2] = clock; details[4] = watts; details[5] = fan;
                }
            }
            return 0;
        }

        private static void ReadCpu(ref double cpu, ref int source)
        {
            if ((CpuDriverStatus() & 1) == 0) return;
            foreach (IHardware hardware in GetSensorComputer().Hardware)
            {
                if (hardware.HardwareType != HardwareType.Cpu || !TryRead(hardware.Update)) continue;
                foreach (ISensor sensor in hardware.Sensors)
                {
                    if (sensor.SensorType != SensorType.Temperature || !sensor.Value.HasValue) continue;
                    int candidate = CpuTemperatureSource(sensor.Name);
                    if (candidate == 0) continue;
                    double value = sensor.Value.Value;
                    if (candidate == source) cpu = Hottest(cpu, value);
                    else Offer(value, candidate, true, ref cpu, ref source);
                }
            }
        }

        private static int GpuTemperatureSource(string name)
        {
            switch (name)
            {
                case "GPU Core":
                case "GPU Edge":
                case "GPU Diode": return 2;
                case "GPU Hot Spot":
                case "GPU Junction": return 1;
                default: return 0;
            }
        }

        private static void EmbeddedGpu(ref double gpu, ref int source)
        {
            DriverGpuSupported = false;
            double core = -1, hotspot = -1;
            bool intelIntegrated = false;
            foreach (IHardware hardware in GetSensorComputer().Hardware)
            {
                HardwareType type = hardware.HardwareType;
                if (type != HardwareType.GpuAmd && type != HardwareType.GpuNvidia && type != HardwareType.GpuIntel) continue;
                if (type == HardwareType.GpuIntel && hardware.Identifier.ToString().StartsWith("/gpu-intel-integrated/", StringComparison.Ordinal))
                    intelIntegrated = true;
                if (!TryRead(hardware.Update)) continue;
                foreach (ISensor sensor in hardware.Sensors)
                {
                    if (sensor.SensorType != SensorType.Temperature || !sensor.Value.HasValue) continue;
                    int candidate = GpuTemperatureSource(sensor.Name);
                    if (candidate == 2) core = Hottest(core, sensor.Value.Value);
                    else if (candidate == 1) hotspot = Hottest(hotspot, sensor.Value.Value);
                }
            }
            Offer(core, 2, false, ref gpu, ref source);
            Offer(hotspot, 1, false, ref gpu, ref source);
            DriverGpuSupported = intelIntegrated && IntelGtTemperature.SupportsProcessor();
            if (DriverGpuSupported && SensorSource.Better(15, source, false) && (CpuDriverStatus() & 1) != 0)
                Offer(IntelGtTemperature.Read(), 15, false, ref gpu, ref source);
        }

        private static double Kelvin(double raw)
        {
            if (raw == 2732) return -1; // 0 °C rounded to the nearest tenth of a Kelvin.
            double value = raw / 10.0 - 273.15;
            return Valid(value) ? value : -1;
        }

        private static double ThermalCounterTemperature(double precise, double kelvin)
        {
            double value = Kelvin(precise);
            return Valid(value) ? value : Kelvin(kelvin * 10);
        }

        private static void PreferThermalZone(string name, double value, ref double best, ref int priority)
        {
            if (!Valid(value) || String.IsNullOrWhiteSpace(name) ||
                name.Equals("_Total", StringComparison.OrdinalIgnoreCase) || OtherZoneName.IsMatch(name)) return;
            int candidate = CpuZoneName.IsMatch(name) ? 2 : 1;
            if (candidate < priority || (candidate == priority && value <= best)) return;
            best = value;
            priority = candidate;
        }

        private static void WmiThermalZone(ref double cpu, ref int source)
        {
            double best = -1;
            int priority = 0;
            EnumerationOptions options = new EnumerationOptions { Timeout = TimeSpan.FromSeconds(1) };
            using (ManagementObjectSearcher searcher = new ManagementObjectSearcher(
                new ManagementScope(@"root\WMI"),
                new ObjectQuery("SELECT InstanceName, CurrentTemperature FROM MSAcipi_ThermalZoneTemperature"), options))
            using (ManagementObjectCollection zones = searcher.Get())
                foreach (ManagementObject zone in zones)
                    using (zone)
                    {
                        double value = Kelvin(Convert.ToDouble(zone["CurrentTemperature"], CultureInfo.InvariantCulture));
                        PreferThermalZone(Convert.ToString(zone["InstanceName"]), value, ref best, ref priority);
                    }
            Offer(best, 11, true, ref cpu, ref source);
        }

        private static void ThermalZoneCounters(ref double cpu, ref int source)
        {
            double best = -1;
            int priority = 0;
            EnumerationOptions options = new EnumerationOptions { Timeout = TimeSpan.FromSeconds(1) };
            using (ManagementObjectSearcher searcher = new ManagementObjectSearcher(
                new ManagementScope(@"root\CIMV2"),
                new ObjectQuery("SELECT * FROM Win32_PerfFormattedData_Counters_ThermalZoneInformation"), options))
            using (ManagementObjectCollection zones = searcher.Get())
                foreach (ManagementObject zone in zones)
                    using (zone)
                    {
                        double precise = 0;
                        foreach (PropertyData property in zone.Properties)
                            if (property.Name == "HighPrecisionTemperature")
                            {
                                precise = Convert.ToDouble(property.Value, CultureInfo.InvariantCulture);
                                break;
                            }
                        double kelvin = Convert.ToDouble(zone["Temperature"], CultureInfo.InvariantCulture);
                        PreferThermalZone(Convert.ToString(zone["Name"]), ThermalCounterTemperature(precise, kelvin),
                            ref best, ref priority);
                    }
            Offer(best, 12, true, ref cpu, ref source);
        }

        private static double DriverTemperature(int status, uint temperature)
        {
            return status >= 0 && temperature > 0 && temperature <= 1500 ? temperature / 10.0 : -1;
        }

        private static void WddmGpu(ref double gpu, ref int source)
        {
            const uint MaxAdapters = 256;
            AdapterList adapters = new AdapterList();
            if (D3DKMTEnumAdapters2(ref adapters) < 0 || adapters.Count == 0 || adapters.Count > MaxAdapters) return;
            uint capacity = adapters.Count;
            int stride = Marshal.SizeOf(typeof(AdapterInfo));
            adapters.Adapters = Marshal.AllocHGlobal((int)capacity * stride);
            IntPtr data = IntPtr.Zero;
            int opened = 0;
            try
            {
                if (D3DKMTEnumAdapters2(ref adapters) < 0) return;
                opened = (int)Math.Min(adapters.Count, capacity);
                int size = Marshal.SizeOf(typeof(AdapterPerformance));
                data = Marshal.AllocHGlobal(size);
                double result = -1;
                for (int i = 0; i < opened; ++i)
                {
                    uint handle = unchecked((uint)Marshal.ReadInt32(adapters.Adapters, i * stride));
                    result = Hottest(result, WddmAdapterTemperature(handle, data, size));
                }
                Offer(result, 4, false, ref gpu, ref source);
            }
            finally
            {
                if (data != IntPtr.Zero) Marshal.FreeHGlobal(data);
                for (int i = 0; i < opened; ++i)
                {
                    uint handle = unchecked((uint)Marshal.ReadInt32(adapters.Adapters, i * stride));
                    D3DKMTCloseAdapter(ref handle);
                }
                Marshal.FreeHGlobal(adapters.Adapters);
            }
        }

        private static double WddmAdapterTemperature(uint handle, IntPtr data, int size)
        {
            const int PhysicalAdapterCount = 30, AdapterPerfData = 62;
            Marshal.WriteInt32(data, 0);
            AdapterQuery query = new AdapterQuery { Handle = handle, Type = PhysicalAdapterCount, Data = data, Size = sizeof(uint) };
            int count = D3DKMTQueryAdapterInfo(ref query) >= 0 ? Marshal.ReadInt32(data) : 1;
            count = Math.Max(1, Math.Min(count, 64));
            query.Type = AdapterPerfData;
            query.Size = (uint)size;
            double result = -1;
            for (int i = 0; i < count; ++i)
            {
                Marshal.StructureToPtr(new AdapterPerformance { PhysicalAdapterIndex = (uint)i }, data, false);
                int status = D3DKMTQueryAdapterInfo(ref query);
                AdapterPerformance performance = (AdapterPerformance)Marshal.PtrToStructure(data, typeof(AdapterPerformance));
                result = Hottest(result, DriverTemperature(status, performance.Temperature));
            }
            return result;
        }

        internal static double IntelTemperature()
        {
            if (!igclAttempted)
            {
                igclAttempted = true;
                try
                {
                    InitArgs arguments = new InitArgs {
                        Size = (uint)Marshal.SizeOf(typeof(InitArgs)),
                        Version = 0,
                        AppVersion = 0x10001,
                        Flags = 1,
                        SupportedVersion = 0,
                        ApplicationUID = new ApplicationId { Data4 = new byte[8] }
                    };
                    ApiHandle api;
                    igclReady = ctlInit(ref arguments, out api) == 0;
                    if (igclReady) igclApi = api;
                }
                catch (Exception error)
                {
                    if (!(error is DllNotFoundException || error is EntryPointNotFoundException ||
                        error is BadImageFormatException)) throw;
                }
            }
            if (!igclReady) return -1;
            uint count = 0;
            if (ctlEnumerateDevices(igclApi, ref count, null) != 0 || count == 0 || count > 64) return -1;
            DeviceHandle[] devices = new DeviceHandle[count];
            if (ctlEnumerateDevices(igclApi, ref count, devices) != 0) return -1;
            double result = -1;
            for (int i = 0; i < Math.Min((int)count, devices.Length); ++i)
            {
                uint sensorCount = 0;
                if (ctlEnumTemperatureSensors(devices[i], ref sensorCount, null) != 0 ||
                    sensorCount == 0 || sensorCount > 64) continue;
                IntPtr[] sensors = new IntPtr[sensorCount];
                if (ctlEnumTemperatureSensors(devices[i], ref sensorCount, sensors) != 0) continue;
                for (int j = 0; j < Math.Min((int)sensorCount, sensors.Length); ++j)
                {
                    IntelTemperatureProperties properties = new IntelTemperatureProperties {
                        Size = (uint)Marshal.SizeOf(typeof(IntelTemperatureProperties))
                    };
                    double value;
                    if (ctlTemperatureGetProperties(sensors[j], ref properties) == 0 && properties.Type == 1 &&
                        ctlTemperatureGetState(sensors[j], out value) == 0) result = Hottest(result, value);
                }
            }
            return result;
        }

        private static void IntelGpu(ref double gpu, ref int source)
        {
            Offer(IntelTemperature(), 5, false, ref gpu, ref source);
        }

        private static T SysmanExport<T>(string name) where T : class
        {
            IntPtr address = GetProcAddress(sysmanLibrary, name);
            return address == IntPtr.Zero ? null : Marshal.GetDelegateForFunctionPointer<T>(address);
        }

        private static void CloseSysman()
        {
            if (sysmanLibrary != IntPtr.Zero) FreeLibrary(sysmanLibrary);
            sysmanLibrary = IntPtr.Zero;
        }

        private static double SysmanTemperature(ref bool keepLoaded)
        {
            var zesDriverGet = SysmanExport<SysmanDrivers>("zesDriverGet");
            var zesDeviceGet = SysmanExport<SysmanEnumerate>("zesDeviceGet");
            var zesDeviceEnumTemperatureSensors = SysmanExport<SysmanEnumerate>("zesDeviceEnumTemperatureSensors");
            var zesTemperatureGetProperties = SysmanExport<SysmanProperties>("zesTemperatureGetProperties");
            var zesTemperatureGetState = SysmanExport<SysmanState>("zesTemperatureGetState");
            if (zesDriverGet == null || zesDeviceGet == null || zesDeviceEnumTemperatureSensors == null ||
                zesTemperatureGetProperties == null || zesTemperatureGetState == null) return -1;
            // Only a complete, empty enumeration establishes that this driver has no sensors.
            keepLoaded = true;
            uint driverCount = 0;
            if (zesDriverGet(ref driverCount, null) != 0 || driverCount > 64) return -1;
            IntPtr[] drivers = new IntPtr[driverCount];
            if (driverCount != 0 && zesDriverGet(ref driverCount, drivers) != 0) return -1;
            keepLoaded = false;
            double result = -1;
            for (int d = 0; d < Math.Min((int)driverCount, drivers.Length); ++d)
            {
                uint deviceCount = 0;
                if (zesDeviceGet(drivers[d], ref deviceCount, null) != 0 || deviceCount > 64) { keepLoaded = true; continue; }
                if (deviceCount == 0) continue;
                IntPtr[] devices = new IntPtr[deviceCount];
                if (zesDeviceGet(drivers[d], ref deviceCount, devices) != 0) { keepLoaded = true; continue; }
                for (int j = 0; j < Math.Min((int)deviceCount, devices.Length); ++j)
                {
                    uint sensorCount = 0;
                    int status = zesDeviceEnumTemperatureSensors(devices[j], ref sensorCount, null);
                    if (status == 0 && sensorCount == 0) continue;
                    keepLoaded = true;
                    if (status != 0 || sensorCount > 64) continue;
                    IntPtr[] sensors = new IntPtr[sensorCount];
                    if (zesDeviceEnumTemperatureSensors(devices[j], ref sensorCount, sensors) != 0) continue;
                    for (int i = 0; i < Math.Min((int)sensorCount, sensors.Length); ++i)
                    {
                        SysmanTemperatureProperties properties = new SysmanTemperatureProperties { TypeId = 0x14 };
                        double value;
                        if (zesTemperatureGetProperties(sensors[i], ref properties) == 0 && properties.Type == 1 &&
                            zesTemperatureGetState(sensors[i], out value) == 0) result = Hottest(result, value);
                    }
                }
            }
            return result;
        }

        private static void SysmanGpu(ref double gpu, ref int source)
        {
            // P/Invoke pins the entire compute driver even on GPUs with zero temperature sensors.
            if (sysmanLibrary == IntPtr.Zero && DateTime.UtcNow < nextSysmanProbe) return;
            bool keepLoaded = false;
            try
            {
                if (sysmanLibrary == IntPtr.Zero)
                {
                    nextSysmanProbe = DateTime.MaxValue;
                    sysmanLibrary = LoadLibraryExW("ze_loader.dll", IntPtr.Zero, 0x800); // LOAD_LIBRARY_SEARCH_SYSTEM32
                    if (sysmanLibrary == IntPtr.Zero) return;
                    var init = SysmanExport<SysmanInit>("zesInit");
                    if (init == null || init(0) != 0) return;
                }
                nextSysmanProbe = DateTime.UtcNow.AddMinutes(5);
                Offer(SysmanTemperature(ref keepLoaded), 6, false, ref gpu, ref source);
            }
            finally { if (!keepLoaded) CloseSysman(); }
        }

        private static void NvmlGpu(ref double gpu, ref int source)
        {
            if (!nvmlAttempted)
            {
                nvmlAttempted = true;
                try { nvmlReady = nvmlInit_v2() == 0; }
                catch (Exception error)
                {
                    if (!(error is DllNotFoundException || error is EntryPointNotFoundException ||
                        error is BadImageFormatException)) throw;
                }
            }
            if (!nvmlReady) return;
            uint count = 0;
            if (nvmlDeviceGetCount_v2(out count) != 0 || count == 0 || count > 64) return;
            double result = -1;
            for (uint i = 0; i < count; ++i)
            {
                IntPtr device;
                uint temperature;
                if (nvmlDeviceGetHandleByIndex_v2(i, out device) == 0 &&
                    nvmlDeviceGetTemperature(device, 0, out temperature) == 0)
                    result = Hottest(result, temperature);
            }
            Offer(result, 11, false, ref gpu, ref source);
        }

        private static void AdlxGpu(ref double gpu, ref int source)
        {
            double core, hotspot;
            AmdAdlxTemperature.Read(out core, out hotspot);
            Offer(core, 13, false, ref gpu, ref source);
            Offer(hotspot, 14, false, ref gpu, ref source);
        }

        internal static void Reset()
        {
            nextProbe = DateTime.MinValue;
            cachedCpu = cachedGpu = -1;
            cachedCpuSource = cachedGpuSource = 0;
            IntelGtTemperature.Reset();
            TryRead(AmdAdlxTemperature.Reset);
            DriverGpuSupported = false;
            if (sensorComputer != null)
            {
                TryRead(sensorComputer.Close);
                sensorComputer = null;
            }
            if (igclReady)
            {
                try { ctlClose(igclApi); }
                catch (Exception error)
                {
                    if (!(error is DllNotFoundException || error is EntryPointNotFoundException ||
                        error is BadImageFormatException)) throw;
                }
            }
            igclReady = false;
            igclAttempted = false;
            if (nvmlReady)
            {
                try { nvmlShutdown(); }
                catch (Exception error)
                {
                    if (!(error is DllNotFoundException || error is EntryPointNotFoundException ||
                        error is BadImageFormatException)) throw;
                }
            }
            nvmlReady = false;
            nvmlAttempted = false;
            CloseSysman();
            nextSysmanProbe = DateTime.MinValue;
        }

        internal static void SelfCheck()
        {
            IntelGtTemperature.SelfCheck();
            if (GpuTemperatureSource("GPU Core") != 2 || GpuTemperatureSource("GPU Hot Spot") != 1 ||
                GpuTemperatureSource("GPU Memory Junction") != 0 || GpuTemperatureSource("GPU VR SoC") != 0 ||
                GpuTemperatureSource("CPU Package") != 0 || !SensorSource.Better(15, 9, false) ||
                !SensorSource.Better(2, 15, false))
                throw new InvalidOperationException("Direct GPU sensor classification and priority");
            if (CpuTemperatureSource("CPU Package") != 5 || CpuTemperatureSource("Core (Tdie)") != 4 ||
                CpuTemperatureSource("Core (Tctl/Tdie)") != 3 || CpuTemperatureSource("P-Core #1") != 1 ||
                CpuTemperatureSource("CCD1 (Tdie)") != 1 || CpuTemperatureSource("CPU GT Cores") != 0 ||
                CpuTemperatureSource("CPU Core #1 Distance to TjMax") != 0 || CpuTemperatureSource("Core (Tctl)") != 0 ||
                !SensorSource.Better(1, 10, true) || !SensorSource.Better(1, 9, true))
                throw new InvalidOperationException("Direct CPU sensor classification and priority");
            if (Math.Abs(ThermalCounterTemperature(3232, 350) - 50.05) > 0.001 ||
                Math.Abs(ThermalCounterTemperature(0, 323) - 49.85) > 0.001 ||
                ThermalCounterTemperature(2732, 0) != -1 || ThermalCounterTemperature(0, 500) != -1)
                throw new InvalidOperationException("Thermal zone conversion");
            double zone = -1;
            int zonePriority = 0;
            PreferThermalZone("_Total", 100, ref zone, ref zonePriority);
            PreferThermalZone(@"\_SB.DGPU", 90, ref zone, ref zonePriority);
            PreferThermalZone(@"\_SB.BAT0", 80, ref zone, ref zonePriority);
            PreferThermalZone(@"\_SB.TZ00", 60, ref zone, ref zonePriority);
            PreferThermalZone(@"\_SB.TZ01", 70, ref zone, ref zonePriority);
            if (zone != 70) throw new InvalidOperationException("Thermal zone exclusions and hottest fallback");
            PreferThermalZone(@"\_SB.CPU0_0", 58, ref zone, ref zonePriority);
            PreferThermalZone(@"\_SB.TZ02", 74, ref zone, ref zonePriority);
            if (zone != 58) throw new InvalidOperationException("CPU thermal zone priority");
            if (!Valid(49.85) || Valid(0) || Valid(Double.NaN) || Valid(151))
                throw new InvalidOperationException("Hardware reading validation");
            if (Marshal.SizeOf(typeof(AdapterInfo)) != 20 ||
                Marshal.SizeOf(typeof(AdapterList)) != IntPtr.Size * 2 ||
                Marshal.OffsetOf(typeof(AdapterList), "Adapters").ToInt32() != IntPtr.Size ||
                Marshal.SizeOf(typeof(AdapterPerformance)) != 64 ||
                Marshal.OffsetOf(typeof(AdapterPerformance), "Temperature").ToInt32() != 56 ||
                Marshal.SizeOf(typeof(AdapterQuery)) != (IntPtr.Size == 8 ? 24 : 16))
                throw new InvalidOperationException("WDDM ABI layout");
            if (DriverTemperature(0, 615) != 61.5 || DriverTemperature(-1, 615) != -1 ||
                DriverTemperature(0, 0) != -1 || DriverTemperature(0, 1501) != -1)
                throw new InvalidOperationException("WDDM temperature validation");
            if (Marshal.SizeOf(typeof(InitArgs)) != 36 || Marshal.OffsetOf(typeof(InitArgs), "ApplicationUID").ToInt32() != 20 ||
                Marshal.SizeOf(typeof(IntelTemperatureProperties)) != 24)
                throw new InvalidOperationException("Intel IGCL ABI layout");
            if (Marshal.SizeOf(typeof(SysmanTemperatureProperties)) != (IntPtr.Size == 8 ? 56 : 48) ||
                Marshal.OffsetOf(typeof(SysmanTemperatureProperties), "Maximum").ToInt32() != (IntPtr.Size == 8 ? 32 : 24))
                throw new InvalidOperationException("Intel Sysman ABI layout");
            if (SensorSource.Rank(5, true) <= SensorSource.Rank(11, true) ||
                SensorSource.Rank(10, true) <= SensorSource.Rank(11, true) ||
                SensorSource.Rank(2, false) <= SensorSource.Rank(3, false) ||
                SensorSource.Rank(11, false) <= SensorSource.Rank(4, false) ||
                !SensorSource.Better(10, 11, true) || SensorSource.Better(11, 10, true) ||
                !SensorSource.Better(11, 4, false) || SensorSource.Better(4, 11, false))
                throw new InvalidOperationException("Sensor source priority");
            if (!SensorSource.Better(13, 11, true) || !SensorSource.Better(11, 12, true) || !SensorSource.Better(5, 13, true) ||
                !SensorSource.Better(13, 14, false) || !SensorSource.Better(2, 13, false) ||
                !SensorSource.Better(14, 9, false) || !SensorSource.Better(15, 4, false))
                throw new InvalidOperationException("Core Temp and ADLX source priority");
            double cpu = -1, gpu = -1;
            int cpuSource = 0, gpuSource = 0;
            Offer(55, 11, true, ref cpu, ref cpuSource);
            Offer(60, 5, true, ref cpu, ref cpuSource);
            Offer(58, 10, true, ref cpu, ref cpuSource);
            if (cpu != 60 || cpuSource != 5) throw new InvalidOperationException("CPU provider priority");
            Offer(70, 4, false, ref gpu, ref gpuSource);
            Offer(66, 11, false, ref gpu, ref gpuSource);
            if (gpu != 66 || gpuSource != 11) throw new InvalidOperationException("GPU provider priority");
        }
    }
}
