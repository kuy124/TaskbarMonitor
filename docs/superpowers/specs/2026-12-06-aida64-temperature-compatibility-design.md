# AIDA64 temperature compatibility

## Approved scope

Add read-only support for AIDA64's Registry and WMI sensor exports alongside its existing shared-memory reader. Reuse the existing CPU/GPU label classification, valid-temperature range, source priority, five-second polling cache, and unavailable-provider handling. Do not add dependencies, settings, drivers, or vendor-specific probing.

## Data flow

- Keep the shared-memory reader as the first AIDA64 route.
- Read `HKEY_CURRENT_USER\Software\FinalWire\AIDA64\SensorValues` using paired `Label.<ID>` and `Value.<ID>` entries. Accept only temperature IDs (`T` prefix), recognised CPU/GPU labels, and finite Celsius values greater than zero and at most 150.
- Query `root\WMI:AIDA64_SensorValues` for temperature records (`Type = 'T'`), using their `ID`, `Label`, and `Value` fields and the same validation.
- Use Registry and then WMI to fill CPU/GPU readings missing from earlier AIDA64 routes. A failure or absence of any route must not prevent the next route or other providers from running.
- Keep AIDA64 source code 7 and its existing priority. Change its displayed CPU/GPU source name to `AIDA64`, covering all three transports without changing the native/managed protocol.
- Recognise AIDA64's default numbered labels (`CPU1 Package`, `GPU1 Diode`, `CPU #1 / Core #2`) and `CPU Diode` through the shared classifier, preserving its exclusions for memory, limits, and distance to TjMax. These labels appear in the official sensor list and shared-memory example.
- Open and dispose Registry/WMI resources on each probe. Never write to AIDA64's Registry or WMI data, retain stale handles, or cache a measured reading beyond the existing probe interval.

## Checks

Add runnable regression checks for paired Registry entries, WMI record validation, CPU/GPU classification, non-temperature IDs, missing fields, malformed/non-finite/out-of-range values, route fallback, source priority, and source labels. Use temporary test Registry data rather than modifying the real AIDA64 key. Verify the embedded bridge self-check, build, and existing CTest suite. Record any hardware-only checks that cannot be exercised on this machine.

## Compatibility limits

AIDA64 must be running with the relevant export enabled and CPU/GPU entries selected. The Registry belongs to the current Windows user. These exports provide no per-reading timestamp; reopening them avoids retaining deleted data but cannot identify every stale record left after a publisher crash. No claim of universal hardware support is made.

## Research

- [AIDA64 external applications](https://www.aida64.com/user-manual/hardware-monitoring/external-applications?language_content_entity=en): official Registry path, WMI class, Celsius units, English labels, and removal on exit.
- [AIDA64 sensor IDs](https://www.aida64.com/user-manual/hardware-monitoring/external-applications/complete-sensor-value-list?language_content_entity=en): sensor types and IDs.
- [AIDA64.SensorValues.Net Registry reader](https://github.com/Seraksab/AIDA64.SensorValues.Net/blob/main/AIDA64.SensorValues/Readers/RegistryReader.cs): corroborates paired Registry names and `T` temperature IDs; no dependency or code copied.
- [FanControl AIDA64 reader](https://github.com/Brian-E-Taylor/FanControl.AIDA64/blob/main/AIDA64Plugin.cs): corroborates WMI field names and temperature type; no dependency or code copied.
- [LibreHardwareMonitor releases](https://github.com/LibreHardwareMonitor/LibreHardwareMonitor/releases): the project already pins the latest stable version, 0.9.6.
- [HWiNFO licenses](https://www.hwinfo.com/licenses/): optional shared-memory support and the free edition's 12-hour limit.

## Verification — 2026-12-06

- Built the complete Release application with CMake/Ninja and MinGW-w64 in `build-verify/aida64`.
- All nine CTest checks passed, including the new AIDA64 check and the real embedded bridge self-check. The new check uses a temporary Registry key and synthetic WMI field values; it creates no WMI classes and does not modify AIDA64's data.
- The live device probe completed without crashing. This unelevated machine returned no measured CPU/GPU readings and had no AIDA64 export running, so live AIDA64 Registry/WMI readings remain unverified.
