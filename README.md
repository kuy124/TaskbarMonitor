# <img src="assets/logo.svg" alt="" width="36" height="36"> TaskbarMonitor

See network speed, CPU and GPU usage, temperatures, memory, and more on your Windows taskbar.

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="screenshots/taskbar-dark.png">
  <img src="screenshots/taskbar.png" alt="All readings in two rows, from network speed to battery and uptime">
</picture>

**Requirements:** Windows 10 or 11 (x64). Built-in sensors need .NET Framework 4.7.2 or later.

1. **[Download for Windows](https://github.com/kuy124/TaskbarMonitor/releases/latest)**. Under **Assets**, choose the TaskbarMonitor ZIP.
2. Select **Extract All**, then run `TaskbarMonitor.exe`.
3. Click a reading to open **Settings**. Select **Metrics**, pick a preset, and click **Apply**.

## Examples

**Essentials** · Network, CPU, and memory in one row

![Essentials in one row](screenshots/essentials.png)

**Performance** · Usage, temperatures, memory, and storage in two rows

![Performance in two rows](screenshots/performance.png)

Choose one or two rows in **Position → Reading rows**. On a top or bottom taskbar, scroll down to see readings to the right and up to return to the left.

![Scrolling from network speed to battery and uptime](screenshots/scrolling.gif)

## Choose individual readings

Open **Settings → Metrics → Readings and styles**. Click a checkbox or press **Space** in the list to show or hide a reading. Click its name to edit the style. Sample values show how the selected reading looks, even when hidden, and how the checked readings fit together on the taskbar. **Reset style** restores just the selected reading's appearance. Click **OK → Apply** to save.

Upload and download, memory usage and used GB, and disk activity and free space can each be shown separately. The three quick presets restore standard readings; extra readings start off.

| Optional readings | Source and availability |
| --- | --- |
| CPU clock, disk read and write speeds, battery time left | Windows counters for the selected drive and Windows battery estimates. Time left requires a discharging battery. |
| Data received and sent | Traffic counted while monitoring the selected adapter this session. Changing adapters resets both totals. |
| Gateway latency | One echo request to the default IPv4 gateway every two seconds at most. A router that blocks echo requests shows `N/A`. |
| Wi-Fi signal | First connected Wi-Fi interface. Windows may require location access. |
| GPU memory, GPU clock, GPU fan RPM, CPU and GPU power | Enable **Temperatures → Use built-in hardware sensors**. GPU details use the adapter with the largest reported dedicated memory. |
| SSD temperature, battery discharge rate and health | Built-in hardware sensors. Temperature shows the hottest reported SSD sensor. Battery health is capped at 100%. |

Unavailable readings show `N/A`. Optional hardware details refresh at most every five seconds. A device can expose some sensors and omit others.

**Appearance:** Choose Classic, Compact, Mini graphs or Rotating pairs. Rotation follows the order in Profiles. Change a reading's short label, icon, color, decimal places or units. The Fahrenheit switch applies to temperature displays. Highlight limits use the units printed beside the field, including °C for temperature and bytes per second for transfer rates. Highlights do not send notifications.

<details>
<summary>Dashboard, alerts, profiles and multiple displays</summary>

Right-click the tray icon for live charts. In **Settings → Dashboard**, select **1 minute**, **5 minutes**, **15 minutes** or **1 hour**. Click **Apply** to remember the range. Charts keep the last sample per second for up to one hour in memory. Gaps mean a reading was unavailable or was not being sampled.

Hover over a taskbar reading for its current value, source for CPU/GPU temperatures, and minimum, maximum and average. **Dashboard → Statistics** shows the same details and a larger graph for the selected reading. Range statistics use the chart points. Session statistics use every available sample since launch or **Reset session statistics**. Resetting statistics leaves the charts intact. Click-through mode disables hover details.

![Settings opens on Dashboard with 60 seconds of sample readings](screenshots/dashboard.png)

- **Activity:** Set alerts for high CPU, GPU or memory usage (%), high measured CPU or GPU temperature (°C), low free disk space (GB) or low battery (%) while discharging. A limit of `0` turns that alert off. A recovery margin (hysteresis) and a configurable cooldown prevent repeated notifications near the limit.
- **Activity → Alert rules:** Set separate critical limits and how long a reading must stay beyond a limit. Enable recovery notifications or alerts when a previously measured CPU or GPU temperature disappears. Quiet hours use local time and can cross midnight. Matching start and end times disable quiet hours.
- **Activity → History and mute:** Review the latest 100 events this session. Mute notifications immediately for 15 minutes, an hour or until restart. Events still appear in the log while notifications are muted.
- **Profiles:** Drag one tile onto another to swap them. For example, put Battery beside Download. Check the preview and click **Apply**.
- **Save a layout:** Choose **Gaming**, **Work** or **Battery saver**, then **Store current → Apply**. Restore it with **Load profile → Apply**.
- **Profiles → Taskbar display:** Choose one screen with a Windows taskbar. If you disconnect it, readings move to the primary screen.

| Activity | Profiles |
| --- | --- |
| ![Alert limits](screenshots/activity.png) | ![Battery beside Download in the layout preview](screenshots/profiles.png) |

</details>

<details>
<summary>Scrolling and click-through</summary>

| Before scrolling | At the end |
| --- | --- |
| ![Network, CPU, GPU, and temperatures](screenshots/scroll-start.png) | ![Memory, disk, battery, uptime, and scroll indicator](screenshots/scroll-end.png) |

Can’t click or scroll? Right-click the tray icon and turn off **Click-through mode**.

| Off | On |
| --- | --- |
| ![Mini dashboard with click-through off](screenshots/tray-menu.png) | ![Mini dashboard with click-through on](screenshots/tray-menu-dark.png) |

</details>

<details>
<summary>Temperatures and AIDA64</summary>

`~54°C` is an estimate. `54°C` is a sensor reading.

In **Settings → Temperatures**, enable **Use built-in hardware sensors**. Click **Apply**, **Refresh sensors**, then **Use detected readings**. Windows may request administrator approval for sensor access or the PawnIO driver.

For **AIDA64**, enable shared memory under **Preferences → Hardware Monitoring → External Applications**, select the temperatures to export, and keep AIDA64 running.

| Light | Dark |
| --- | --- |
| ![Detected CPU and GPU temperatures](screenshots/temperatures.png) | ![Temperatures in dark mode](screenshots/temperatures-dark.png) |

</details>

<details>
<summary>Setup and Settings screenshots</summary>

| Light | Dark |
| --- | --- |
| ![License](screenshots/license.png) | ![License in dark mode](screenshots/license-dark.png) |
| ![Start with Windows](screenshots/startup.png) | ![Startup in dark mode](screenshots/startup-dark.png) |
| ![Temperature choices](screenshots/temperature-choice.png) | ![Temperature choices in dark mode](screenshots/temperature-choice-dark.png) |
| ![Sensor access](screenshots/sensor-access.png) | ![Sensor access in dark mode](screenshots/sensor-access-dark.png) |
| ![All readings](screenshots/settings.png) | ![Essentials](screenshots/settings-dark.png) |
| ![Automatic rows](screenshots/position.png) | ![One row](screenshots/position-dark.png) |
| ![Left taskbar](screenshots/position-left.png) | ![Right taskbar](screenshots/position-right-dark.png) |
| ![Text settings](screenshots/text.png) | ![Text in dark mode](screenshots/text-dark.png) |
| ![Follow Windows colors](screenshots/colors.png) | ![Custom palette](screenshots/colors-dark.png) |
| ![System settings](screenshots/system.png) | ![System in dark mode](screenshots/system-dark.png) |

</details>

<details>
<summary>Build from source</summary>

Windows, CMake, an x64 C++17 compiler, and .NET Framework 4.7.2 or later.

```powershell
cmake -S . -B build
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
```

</details>

[Report a bug](https://github.com/kuy124/TaskbarMonitor/issues/new) · MIT license · **Settings → Temperatures → Source and licenses**
