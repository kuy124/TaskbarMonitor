# <img src="assets/logo.svg" alt="" width="36" height="36"> TaskbarMonitor

Track network speeds, CPU and GPU usage, temperatures, and battery health on your Windows taskbar. Choose from 28 readings and hover over a value to see its recent range.

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="screenshots/taskbar-dark.png">
  <img src="screenshots/taskbar.png" alt="Two rows of taskbar readings showing network speeds, CPU and GPU usage, temperatures, memory, disk space, battery and uptime">
</picture>

**[Download TaskbarMonitor 1.2.14 for Windows x64](https://github.com/kuy124/TaskbarMonitor/releases/download/1.2.14/TaskbarMonitor.1.2.14.zip)** · [Release notes and SHA-256 checksum](https://github.com/kuy124/TaskbarMonitor/releases/tag/1.2.14) · [Latest release](https://github.com/kuy124/TaskbarMonitor/releases/latest)

Requires Windows 10 or 11 (x64). Built-in hardware sensors also require .NET Framework 4.7.2 or later.

<details>
<summary>New controls in the development build (after 1.2.14)</summary>

The download above is the published release. [Build from source](#setup-and-troubleshooting) to try these changes.

### Readings and appearance

- Press **Ctrl+F** in Settings to find a page, setting, or reading. Settings remembers the last page you closed. Drag the window edges to resize it.
- In **Metrics → Readings and styles**, search by name or filter by hardware group, enabled readings, available readings, or favorites. **Select all** and **Deselect all** change the taskbar visibility of the filtered results. The **Standard readings** preset selects the original 12 readings.
- Select several names with **Ctrl** or **Shift** to edit their colors, precision, icons, or units together. The checkboxes control taskbar visibility. **Live preview** uses the latest samples; a newly enabled reading may need **OK → Apply** before it has data.
- Use **Ranges** to choose four colors and the three values where the color changes. For example, `50`, `75`, and `90` give CPU usage four ranges. Alert and highlight colors take priority. The label and value color buttons also accept HEX and RGB.
- **Colors → Manage themes** previews, saves, renames, imports and exports six-color palettes (`.tbmtheme`). **Colors → Appearance** adjusts background opacity, rounded corners and mini graph gradients. Its `.tbmstyle` files also include font, spacing, rows, units, display mode, pins, favorites and per-reading styles. Turn off **Transparent** to use background opacity and corners.
- **Reset page** resets only the current page. **Undo** in Settings restores the last applied configuration. In the readings and alert editors it restores the values you opened the editor with.

### Charts and quick actions

Hover over a dashboard chart to see the sample time and value. Click the chart to expand it, then choose a second reading under **Compare**. The second line is dashed. Different units use separate scales. **Pause** freezes the view while sampling and alerts continue.

Right-click a taskbar reading to open statistics, edit its appearance, configure alerts, pin it, or hide it. Pins appear before the other readings and remain visible during rotation. If the pins leave too little room to scroll, the entire layout scrolls together. Turn off click-through mode to use the menu.

### Automatic profiles and refresh

Open **System → Automation and shortcuts**. Enter foreground app filenames such as `editor.exe; render.exe` beside a profile. App matches take priority, followed by Windows-detected fullscreen gaming, other fullscreen windows, the power source, then the default profile. Leave a rule on **Manual** to skip it. Automatic changes are temporary. You can also hide the monitor in full screen, minimize Settings to the tray, and change the two global shortcuts.

**Adaptive refresh** is optional. The defaults are 500 ms for gaming, 5 seconds after 2 minutes idle, and 10 seconds on battery. Battery takes priority over idle and gaming. Otherwise the normal interval comes from System or the active profile. Slower sampling can delay alerts or miss short spikes. Hardware sensors have their own polling limits.

**About** shows the active profile, refresh interval, sample age, memory use, sensor sources, and links to the changelog and GitHub. **Check for updates** works separately from scheduled checks. An elevated session opens the GitHub release page for a manual download.

</details>

## Get started

1. Right-click the ZIP, choose **Extract All**, then run `TaskbarMonitor.exe` inside the `TaskbarMonitor` folder.
2. Click a taskbar reading or right-click the tray icon and choose **Settings**.
3. Open **Metrics**, choose a preset, and click **Apply**. Use **Position → Reading rows** to choose one row, two rows, or **Automatic**.

| Essentials · one row | Performance · two rows |
| --- | --- |
| ![Network speeds, CPU usage and memory](screenshots/essentials.png) | ![CPU and GPU usage, temperatures, memory and disk readings](screenshots/performance.png) |

On a top or bottom taskbar, **scroll down to see readings to the right** and up to return to the left. On a side taskbar, readings stack vertically.

![Scrolling from network speed to battery and uptime](screenshots/scrolling.gif)

If clicks and scrolling pass through to the taskbar, right-click the tray icon and turn off **Click-through mode**. This also restores tooltips when **Hover details** is enabled.

## Choose individual readings

Open **Settings → Metrics → Readings and styles**. Click a checkbox or press <kbd>Space</kbd> to show or hide a reading. For example, you can show download speed without upload speed, or free space without disk activity.

Click a reading's name to change its label, icon, color, decimal places, or units. The upper preview shows that reading even when it's hidden. The lower preview shows how all checked readings fit together. Both use sample values.

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="screenshots/readings-dark.png">
  <img src="screenshots/readings.png" width="760" alt="Readings and styles with five readings checked, CPU usage renamed Processor, and mini graphs in both previews">
</picture>

- **Display mode:** Choose **Classic** for full units, **Compact** for shorter values, **Mini graphs** for trends, or **Rotating pairs** to show two readings at a time. For rotating pairs, set an interval of 1 to 300 seconds and choose the order in **Profiles**.
- **Highlight:** Change the value color when a reading reaches a limit. Check **At or below** for low values, or enter `0` to turn highlighting off. Use the unit beside the field, including °C for temperatures and bytes per second for transfer rates. Set up Windows notifications separately in **Activity**.
- **Reset style** restores only the selected reading's appearance. The **Metrics** presets replace your selection. Even **All readings** selects only the 12 standard readings, so add optional readings after choosing a preset.

For a shared color scheme, choose a preset in **Colors** and check **Apply custom palette to Settings & Dashboard**. To change the taskbar font, size, or weight, open **Text**.

**Saving changes:** Click **OK** in the editor, then **Apply** or **Save and close** in Settings. The **Unsaved changes** label stays visible across tabs until you save or undo your edits. If you close Settings first, you can [save, discard, or keep editing](screenshots/unsaved-dark.png).

<details>
<summary>Optional readings and hardware requirements</summary>

| Reading | Source and availability |
| --- | --- |
| CPU clock, disk read and write speeds | Windows performance counters. Choose the drive in **Metrics**. |
| Battery time left | Windows estimates the time remaining while the battery is discharging. |
| Data received and sent | Session totals for the adapter in **System → Network adapter**. Changing adapters resets both totals. |
| Gateway latency | TaskbarMonitor pings the default IPv4 gateway at most once every two seconds. Routers that ignore ping requests show `N/A`. |
| Wi-Fi signal | First connected Wi-Fi interface. Windows may require location access. |
| GPU memory, GPU clock, GPU fan RPM, CPU and GPU power | Enable **Temperatures → Use built-in hardware sensors**. GPU details use the adapter with the largest reported dedicated memory. |
| SSD temperature, battery discharge rate and health | Built-in hardware sensors. Temperature shows the hottest reported SSD sensor. Battery health is capped at 100%. |

Unavailable readings show `N/A`. TaskbarMonitor checks optional hardware sensors at most once every five seconds. Which readings are available depends on your hardware.

</details>

## Dashboard and statistics

Right-click the tray icon for live charts. Open **Settings → Dashboard** to choose **1 minute**, **5 minutes**, **15 minutes**, or **1 hour**. Click **Apply** to remember the range.

| Dashboard | Statistics |
| --- | --- |
| ![Dashboard with one minute of sample readings](screenshots/dashboard.png) | ![Sample CPU usage peaked at 78% in the last minute and 92% during the session](screenshots/statistics-dark.png) |

Choose **Statistics** to compare a reading's minimum, maximum, and average over the selected range with the whole session. Hover over a taskbar reading for the same figures and the source of CPU or GPU temperatures.

Charts keep the last sample from each second in memory for up to an hour. Gaps mean TaskbarMonitor couldn't get a value or wasn't sampling that reading. Session statistics use every available sample since launch. **Reset session statistics** starts a new comparison without clearing the charts.

## Profiles and shortcuts

In [**Profiles**](screenshots/profiles.png), drag one tile onto another to swap them, or focus a tile and use the arrow keys. Choose a screen under **Taskbar display**. If you disconnect it, readings move to the primary taskbar.

Choose **Gaming**, **Work**, or **Battery saver** and edit the name if you like. **Store current → Apply** saves the selected readings, their order, row count, refresh interval, and alert limits. Switch with **Load profile → Apply** or right-click the tray icon and choose **Profiles**.

Turn on **System → Enable global hotkeys**, then click **Apply**.

| Shortcut | Action |
| --- | --- |
| <kbd>Ctrl</kbd> + <kbd>Alt</kbd> + <kbd>M</kbd> | Show or hide the taskbar readings. |
| <kbd>Ctrl</kbd> + <kbd>Alt</kbd> + <kbd>P</kbd> | Switch to the next profile. |

## Alerts and quiet hours

In **Activity**, set warning limits for CPU, GPU, or memory usage, measured CPU or GPU temperatures, free disk space, or battery level while discharging. Disk and battery alerts trigger at or below the limit. Enter `0` to disable a limit.

<details>
<summary>Example: warn at 80% CPU usage and send a critical alert at 95%</summary>

1. In **Activity**, set **CPU usage (%)** to `80`. **Cooldown (s)** limits repeat notifications.
2. Open **Alert rules**, set the critical CPU limit to `95`, and set **Sustain limits (s)** to `10` to ignore shorter spikes.
3. Check **Notify on recovery** to get a notification when CPU usage drops back below the warning range. Click **OK → Apply**.

| Warning limits | Critical limits and quiet hours |
| --- | --- |
| ![CPU warning at 80% with a 60-second cooldown](screenshots/activity.png) | ![Critical CPU limit of 95% sustained for ten seconds, with quiet hours from 22:00 to 07:00](screenshots/rules-dark.png) |

</details>

In **Alert rules**, you can also request a notification if a CPU or GPU temperature sensor stops reporting. Set quiet hours in local time, for example `22:00` to `07:00` to mute notifications overnight. Set both times to the same value to disable quiet hours.

Open **Activity → History and mute** to review the last 100 events this session or mute notifications for 15 minutes, one hour, or until restart. Muting takes effect immediately. TaskbarMonitor still logs events during quiet hours and while muted.

## Setup and troubleshooting

<details>
<summary>Why does a temperature start with ~? How do I use hardware sensors or AIDA64?</summary>

`~54°C` is an estimate based on load. `54°C` is a sensor reading. Only measured temperatures can trigger temperature alerts.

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
| ![Start with Windows](screenshots/startup.png) | ![Startup in dark mode](screenshots/startup-dark.png) |
| ![Temperature choices](screenshots/temperature-choice.png) | ![Temperature choices in dark mode](screenshots/temperature-choice-dark.png) |
| ![Sensor access](screenshots/sensor-access.png) | ![Sensor access in dark mode](screenshots/sensor-access-dark.png) |
| ![Metrics with the standard readings selected](screenshots/settings.png) | ![Essentials with mini graphs and the Unsaved changes label](screenshots/settings-dark.png) |
| ![Automatic rows](screenshots/position.png) | ![One row](screenshots/position-dark.png) |
| ![Left taskbar](screenshots/position-left.png) | ![Right taskbar](screenshots/position-right-dark.png) |
| ![Text settings](screenshots/text.png) | ![Text in dark mode](screenshots/text-dark.png) |
| ![Light monitor palette](screenshots/colors.png) | ![Sakura palette applied to Settings and Dashboard](screenshots/colors-dark.png) |
| ![System settings](screenshots/system.png) | ![System in dark mode](screenshots/system-dark.png) |

</details>

<details>
<summary>Build from source</summary>

Use Windows, CMake, an x64 C++17 compiler, and .NET Framework 4.7.2 or later. The first build downloads and verifies the sensor dependencies.

```powershell
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
```

Run `build\TaskbarMonitor.exe` with a single-configuration generator such as Ninja, or `build\Release\TaskbarMonitor.exe` with Visual Studio.

</details>

[Report a bug](https://github.com/kuy124/TaskbarMonitor/issues/new) · MIT license · **Settings → Temperatures → Source and licenses**
