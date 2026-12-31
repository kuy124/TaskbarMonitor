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

Choose one or two rows in **Position → Reading rows**. Scroll with the mouse wheel or two fingers to see more.

![Scrolling from network speed to battery and uptime](screenshots/scrolling.gif)

<details>
<summary>Dashboard, alerts, profiles and multiple displays</summary>

Right-click the TaskbarMonitor tray icon (under **^** if hidden) to see live charts above the menu options. Open **Settings** for the full **Dashboard** and 60 seconds of history.

![Settings opens on Dashboard with 60 seconds of sample readings](screenshots/dashboard.png)

- **Activity:** Set CPU or GPU alerts for usage (%) or measured temperature (°C). A limit of `0` turns that alert off.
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
