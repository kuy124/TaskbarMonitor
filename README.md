# <img src="assets/logo.svg" alt="" width="36" height="36"> TaskbarMonitor

See upload and download speeds, CPU and GPU usage and temperatures, memory, disk activity, free space, battery, and uptime in the Windows taskbar.

**[Download TaskbarMonitor for Windows](https://github.com/kuy124/TaskbarMonitor/releases/latest)** · [Screenshots](#screenshots) · [Temperature setup](#cpu-and-gpu-temperatures)

| Light taskbar | Dark taskbar |
| :---: | :---: |
| ![Two rows of example readings on a light taskbar](screenshots/taskbar.png) | ![The same readings on a dark taskbar](screenshots/taskbar-dark.png) |

## Quick start

1. Download the `TaskbarMonitor` ZIP under **Assets**, extract it, and run `TaskbarMonitor.exe`.
2. Choose whether to start with Windows. For temperatures, select **Use sensors**, **Use estimates**, or **Decide later**.
3. Double-click the tray icon to open **Settings**. If it’s hidden, look under the arrow beside the clock. Choose your readings under **Metrics**, then click **Apply**.

<details>
<summary>Setup screenshots: license, startup, temperature options, and sensor access</summary>

| Light | Dark |
| :---: | :---: |
| ![License agreement in light mode](screenshots/license.png) | ![License agreement in dark mode](screenshots/license-dark.png) |
| ![Choice to start with Windows in light mode](screenshots/startup.png) | ![Choice to start with Windows in dark mode](screenshots/startup-dark.png) |
| ![Sensor, estimate, and decide later options in light mode](screenshots/temperature-choice.png) | ![Sensor, estimate, and decide later options in dark mode](screenshots/temperature-choice-dark.png) |
| ![Sensor access prompt in light mode](screenshots/sensor-access.png) | ![Sensor access prompt in dark mode](screenshots/sensor-access-dark.png) |

</details>

## Screenshots

The taskbar and Settings can follow Windows or use different themes. Choose **Colors → Monitor palette** for the taskbar and **System → Settings theme** for Settings and the tray menu. Select a screenshot to see it at full size.

| Settings | Light | Dark |
| :--- | :---: | :---: |
| **Metrics** | ![Choose readings, drive, and network units](screenshots/settings.png) | ![Metrics in dark mode](screenshots/settings-dark.png) |
| **Position** | ![Adjust alignment, offsets, spacing, and dividers](screenshots/position.png) | ![Position in dark mode](screenshots/position-dark.png) |
| **Text** | ![Preview the taskbar font, size, and weight](screenshots/text.png) | ![Text preview in dark mode](screenshots/text-dark.png) |
| **Colors** | ![Follow Windows with a transparent background and automatic contrast](screenshots/colors.png) | ![Custom palette with six editable color swatches](screenshots/colors-dark.png) |
| **System** | ![Set the refresh interval, theme, startup, click-through, and updates](screenshots/system.png) | ![System settings in dark mode](screenshots/system-dark.png) |
| **Temperatures** | ![Example CPU and GPU readings and their sensor sources](screenshots/temperatures.png) | ![Temperatures in dark mode](screenshots/temperatures-dark.png) |

Right-click the tray icon to open **Task Manager**, refresh the theme, or toggle **Click-through mode**. With click-through on, clicks on the readings go to the taskbar underneath. You can still open Settings from the tray icon.

| Light tray menu | Dark tray menu |
| :---: | :---: |
| ![Tray menu with click-through off](screenshots/tray-menu.png) | ![Tray menu with click-through on](screenshots/tray-menu-dark.png) |

## CPU and GPU temperatures

The screenshots show example readings. Available sensors depend on your hardware. A `~` before a temperature means TaskbarMonitor estimated it from CPU or GPU activity.

To switch to measured temperatures, open **Settings → Temperatures**, turn on **Use built-in hardware sensors**, and click **Apply**. Choose **Refresh sensors**, then **Use detected readings** to show them on the taskbar.

If a sensor shows `N/A`, try **Enable sensor access** or **Install sensor driver** if offered. Windows may ask for administrator permission.

## Remove TaskbarMonitor

Turn off **Start with Windows** under **Settings → System**, choose **Exit Monitor** from the tray menu, and delete the extracted app folder.

<details>
<summary>Build from source</summary>

On Windows, use CMake with an x64 C++17 toolchain (MinGW-w64 or MSVC) and .NET Framework 4.7.2 or later.

```powershell
cmake -S . -B build
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
```

</details>

TaskbarMonitor is MIT-licensed. For bundled components, see **Settings → Temperatures → Source and licenses**.
