# <img src="assets/logo.svg" alt="" width="36" height="36"> TaskbarMonitor

See upload and download speeds, CPU and GPU usage and temperatures, memory, disk activity, free space, battery, and uptime in the Windows taskbar.

**[Download TaskbarMonitor for Windows](https://github.com/kuy124/TaskbarMonitor/releases/latest)** · [Taskbar layout](#fit-the-readings-to-your-taskbar) · [Screenshots](#screenshots) · [Temperature setup](#cpu-and-gpu-temperatures)

| Light taskbar | Dark taskbar |
| :---: | :---: |
| ![Two rows of example readings on a light taskbar](screenshots/taskbar.png) | ![The same readings on a dark taskbar](screenshots/taskbar-dark.png) |

## Quick start

1. Download the `TaskbarMonitor` ZIP under **Assets**, extract it, and run `TaskbarMonitor.exe`.
2. Choose whether to start with Windows. For temperatures, select **Use sensors**, **Use estimates**, or **Decide later**.
3. Double-click the tray icon to open **Settings**. If it’s hidden, look under the arrow beside the clock. For a compact layout, choose **Metrics → Essentials**, check the preview, then click **Apply**.

<details>
<summary>Setup screenshots: license, startup, temperature options, and sensor access</summary>

| Light | Dark |
| :---: | :---: |
| ![License agreement in light mode](screenshots/license.png) | ![License agreement in dark mode](screenshots/license-dark.png) |
| ![Choice to start with Windows in light mode](screenshots/startup.png) | ![Choice to start with Windows in dark mode](screenshots/startup-dark.png) |
| ![Sensor, estimate, and decide later options in light mode](screenshots/temperature-choice.png) | ![Sensor, estimate, and decide later options in dark mode](screenshots/temperature-choice-dark.png) |
| ![Sensor access prompt in light mode](screenshots/sensor-access.png) | ![Sensor access prompt in dark mode](screenshots/sensor-access-dark.png) |

</details>

## Fit the readings to your taskbar

TaskbarMonitor follows the main Windows taskbar when you move it to the **top, bottom, left, or right**. You can leave Settings open while you switch edges. The preview updates and keeps your unsaved selections.

<details>
<summary>Where to change the taskbar position in Windows</summary>

- **Windows 11:** Open **Settings → Personalization → Taskbar → Taskbar behaviors → Taskbar position**. Microsoft introduced this option gradually for [24H2 and 25H2](https://support.microsoft.com/en-us/servicing/os/windows-11/2026/08/kb5120998-windows-11-24h2-25h2-update) and [26H1](https://support.microsoft.com/en-us/servicing/os/windows-11/2026/09/kb5124006-windows-11-26h1-update). Some builds only offer bottom placement. The rollout notes list the smaller taskbar and Search box as top/bottom options only.
- **Windows 10:** [Unlock the taskbar](https://support.microsoft.com/en-us/windows/customize-the-taskbar-in-windows-0657a50f-0cc7-dbfd-ae6b-05020b195b07), then right-click it and choose **Taskbar settings → Taskbar location on screen**.

Windows controls which edges are available. TaskbarMonitor positions the readings within the taskbar you choose.

</details>

In **Metrics**, start with a preset, then check or clear individual readings:

- **Essentials** shows network speed, CPU usage, and memory.
- **Performance** shows CPU and GPU usage and temperatures, memory, disk activity, and free space.
- **All readings** combines both sets and adds battery and uptime.

**Drive** and **Network units** become available when you select their readings. If you disconnect a drive, Settings keeps its letter and marks it **offline**.

| Taskbar edge | Layout | Controls in **Position** |
| :--- | :--- | :--- |
| **Top or bottom** | **Automatic** uses one row on a short taskbar when it fits. Otherwise it pairs related readings in two rows. | Choose **One row** or **Two rows** to override Automatic. **Horizontal offset** moves the monitor along the bar. **Vertical nudge** moves the text up or down. |
| **Left or right** | Readings stack vertically with upright text. On narrow bars, labels sit above their values. Long values can use smaller text without changing your saved font size. | **Left** alignment becomes **Top**. Use **Vertical offset** to move along the bar and **Horizontal nudge** to shift the text sideways. **Reading rows** is disabled until you return to the top or bottom, when your previous choice takes effect again. |

**Monitor alignment** sets a preferred position. For example, choose **Next to system tray** and set the offset to **12** to leave 12 pixels before the tray when space allows. TaskbarMonitor looks for the nearest gap between Windows controls. On a crowded taskbar, readings can overlap app buttons. If the readings extend past the start of the system tray, the monitor scales them down to keep the tray accessible.

The preview in **Metrics**, **Position**, **Text**, and **Colors** shows sample values and the space they need in pixels. If the preview reports too little free space, try **Essentials**, reduce **Reading gap**, or clear a few readings. On a horizontal bar, **Two rows** can also save space.

Click **Apply** to save and see the layout on your taskbar while keeping Settings open. **Cancel** discards only changes you haven’t applied.

## Screenshots

The taskbar and Settings can follow Windows or use different themes. Choose **Colors → Monitor palette** for the taskbar and **System → Settings theme** for Settings and the tray menu. Select a screenshot to see it at full size.

| Settings | Light | Dark |
| :--- | :---: | :---: |
| **Metrics** | ![All readings in two rows on a top taskbar](screenshots/settings.png) | ![Essentials in one row on a short top taskbar](screenshots/settings-dark.png) |
| **Position: bottom** | ![Automatic rows, alignment, offsets, spacing, and dividers](screenshots/position.png) | ![One row selected in dark mode](screenshots/position-dark.png) |
| **Position: sides** | ![Left taskbar with all readings stacked vertically](screenshots/position-left.png) | ![Right taskbar with the compact Essentials selection](screenshots/position-right-dark.png) |
| **Text** | ![Preview the taskbar font, size, and weight](screenshots/text.png) | ![Text preview in dark mode](screenshots/text-dark.png) |
| **Colors** | ![Follow Windows with a transparent background and automatic contrast](screenshots/colors.png) | ![Custom palette with six editable color swatches](screenshots/colors-dark.png) |
| **System** | ![Set the refresh interval, theme, startup, click-through, and updates](screenshots/system.png) | ![System settings in dark mode](screenshots/system-dark.png) |
| **Temperatures** | ![Example CPU and GPU readings and their sensor sources](screenshots/temperatures.png) | ![Temperatures in dark mode](screenshots/temperatures-dark.png) |

Right-click the tray icon to open **Task Manager**, refresh the theme, or toggle **Click-through mode**. The menu opens toward the desktop from the current edge. With click-through on, clicks on the readings go to the taskbar underneath. You can still open Settings from the tray icon.

| Light tray menu | Dark tray menu |
| :---: | :---: |
| ![Tray menu with click-through off](screenshots/tray-menu.png) | ![Tray menu with click-through on](screenshots/tray-menu-dark.png) |

## CPU and GPU temperatures

The screenshots show example readings. Available sensors depend on your hardware. A `~` before a temperature means TaskbarMonitor estimated it from CPU or GPU activity.

To switch to measured temperatures, open **Settings → Temperatures**, turn on **Use built-in hardware sensors**, and click **Apply**. Choose **Refresh sensors**, then **Use detected readings** to show them on the taskbar.

If a sensor shows `N/A`, try **Enable sensor access** or **Install sensor driver** if offered. Windows may ask for administrator permission.

If you already use AIDA64, enable CPU/GPU sensor exports under **Preferences → Hardware Monitoring → External Applications**. TaskbarMonitor reads shared memory first, then Registry and WMI for missing readings. Keep AIDA64 running with the readings selected for export.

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

The layout tests simulate Explorer windows on a separate desktop, including edge changes, auto-hide, and crowded taskbars. The gallery shows Settings previews with sample dimensions. Native Explorer measurements were checked on a Windows 11 23H2 bottom taskbar. Top and side placement still need confirmation on Windows 10 and Windows 11 builds with movable taskbars.

</details>

TaskbarMonitor is MIT-licensed. For bundled components, see **Settings → Temperatures → Source and licenses**.
