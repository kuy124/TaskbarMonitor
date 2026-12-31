# <img src="assets/logo.svg" alt="" width="36" height="36"> TaskbarMonitor

See network speeds, CPU and GPU usage, temperatures, memory, disk activity, free space, battery level, and uptime on your Windows taskbar.

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="screenshots/taskbar-dark.png">
  <img src="screenshots/taskbar.png" alt="All readings in two rows, from upload and download speeds on the left to battery and uptime on the right">
</picture>

**[Download for Windows](https://github.com/kuy124/TaskbarMonitor/releases/latest)** · [Examples](#taskbar-examples) · [Scrolling](#scroll-through-readings) · [Layout](#fit-the-readings-to-your-taskbar) · [Temperatures](#cpu-and-gpu-temperatures) · [Screenshots](#screenshots)

## Quick start

1. Under **Assets** on the release page, download the ZIP with the app name and version, such as `TaskbarMonitor.1.2.12.zip`. Skip the **Source code** files.
2. Right-click the ZIP, choose **Extract All**, then open the `TaskbarMonitor` folder and run `TaskbarMonitor.exe`.
3. Review the license and choose whether to start with Windows. For temperatures, choose **Use sensors** for hardware readings, **Use estimates** to skip sensor setup, or **Decide later**.
4. Click the readings to open **Settings**. For a compact display, choose **Metrics → Essentials** and click **Apply**.

You can also open Settings by double-clicking the TaskbarMonitor icon in the system tray beside the clock. If the icon is hidden, click the up arrow to find it.

<details>
<summary>First-run screenshots: license, startup, and temperature choices</summary>

| Light | Dark |
| :---: | :---: |
| ![License agreement](screenshots/license.png) | ![License agreement in dark mode](screenshots/license-dark.png) |
| ![Start with Windows or keep the current setting](screenshots/startup.png) | ![Startup options in dark mode](screenshots/startup-dark.png) |
| ![Choose sensors, estimates, or decide later](screenshots/temperature-choice.png) | ![Temperature choices in dark mode](screenshots/temperature-choice-dark.png) |
| ![Prompt for administrator approval to read sensors](screenshots/sensor-access.png) | ![Sensor access prompt in dark mode](screenshots/sensor-access-dark.png) |

</details>

## Taskbar examples

In **Settings → Metrics**, pick a preset and adjust the checkboxes to choose what appears. To match the examples below, choose **One row** or **Two rows** under **Position → Reading rows**. The preview uses sample values. Click **Apply** to see live readings on your taskbar.

### Essentials in one row

Track network speed, CPU usage, and memory. Here, **↑** shows an upload speed of 2.6 Mbps and **↓** shows a download speed of 46.7 Mbps.

![Essentials showing upload, download, CPU usage, and memory in one row](screenshots/essentials.png)

### Performance in two rows

Compare CPU and GPU usage with their temperatures. The `~` marks an estimate. The last column shows 5% disk activity and 186 GB free on the C drive.

![Performance showing CPU and GPU usage, estimated temperatures, memory, and 186 GB free on C:](screenshots/performance.png)

### All readings

Choose **All readings** to combine both presets and add battery level and uptime, as shown at the top of this page.

<details>
<summary>Show the Metrics settings for All readings and Essentials</summary>

| All readings | Essentials |
| :---: | :---: |
| ![Metrics with all nine options selected and a two-row preview](screenshots/settings.png) | ![Metrics with Network speed, CPU usage, and Memory selected](screenshots/settings-dark.png) |

Select **Network speed** to switch **Network units** between bits per second (Mbps) and bytes per second (MB/s). Select **Disk activity and free space** to choose a **Drive**. A disconnected drive keeps its letter and appears as **offline**.

</details>

## Scroll through readings

If the readings don’t all fit, point at them and **use the mouse wheel or slide two fingers on the touchpad**. The thin bar shows your position and fades when you stop.

| Before scrolling | Scrolled to the end |
| :---: | :---: |
| ![Network speeds, CPU and GPU usage, and temperatures](screenshots/scroll-start.png) | ![Memory, disk, battery, and uptime with the scroll indicator at the right](screenshots/scroll-end.png) |

**Can’t click or scroll the readings?** Right-click the tray icon and turn off **Click-through mode**. Turn it on again when you want to use the taskbar buttons underneath the readings.

## Fit the readings to your taskbar

TaskbarMonitor follows the main Windows taskbar. Open **Settings → Position** to adjust the layout.

- **Top or bottom:** **Automatic** uses one row on a short taskbar when it fits. Choose **Two rows** to save horizontal space.
- **Left or right:** Readings stack vertically. On narrow bars, labels sit above the values. **Reading rows** becomes available again when you move the taskbar back to the top or bottom.
- **Near the clock:** Set **Monitor alignment** to **Next to system tray**. An offset of `12` leaves a 12-pixel gap when space allows.

If the preview says **only … px free**, reduce **Reading gap** or turn off a few readings in **Metrics**.

<details>
<summary>Position screenshots for horizontal and vertical taskbars</summary>

| Automatic, two rows | One row |
| :---: | :---: |
| ![Bottom taskbar with automatic rows and a 12-pixel horizontal offset](screenshots/position.png) | ![Bottom taskbar with one row selected](screenshots/position-dark.png) |

| Left taskbar | Right taskbar |
| :---: | :---: |
| ![All readings stacked on a left taskbar](screenshots/position-left.png) | ![Essentials stacked on a right taskbar](screenshots/position-right-dark.png) |

**Offset** moves the readings along the taskbar. **Nudge** moves them across it.

Windows controls which edges you can use. On Windows 11, look for **Settings → Personalization → Taskbar → Taskbar behaviors → Taskbar position**. Some versions only support the bottom edge. On Windows 10, unlock the taskbar and choose **Taskbar settings → Taskbar location on screen**.

</details>

## CPU and GPU temperatures

`~54°C` means TaskbarMonitor estimated the temperature from activity. `54°C` is a sensor reading. `N/A` means the reading is unavailable.

To use hardware sensors:

1. Open **Settings → Temperatures**, turn on **Use built-in hardware sensors**, and click **Apply**.
2. Click **Refresh sensors**. When readings appear, click **Use detected readings** to show them on the taskbar.

If a reading is missing, try **Enable sensor access** or **Install sensor driver** if offered. Windows may ask for administrator approval to read sensors or install the PawnIO driver. Sensor availability depends on your hardware.

<details>
<summary>Temperature screenshots and AIDA64 setup</summary>

| Light | Dark |
| :---: | :---: |
| ![Measured temperatures from CPU Package and GPU Core](screenshots/temperatures.png) | ![Detected sensors and temperature controls in dark mode](screenshots/temperatures-dark.png) |

If you use **AIDA64**, open **Preferences → Hardware Monitoring → External Applications** in AIDA64. Select the CPU and GPU temperatures to export and keep AIDA64 running. TaskbarMonitor checks shared memory first, then the Registry and WMI for missing readings.

</details>

## Screenshots

Right-click the tray icon to open **Settings** or **Task Manager**, refresh the theme, toggle click-through, or exit. A check mark means click-through is on.

| Click-through off | Click-through on |
| :---: | :---: |
| ![Light tray menu with Click-through mode unchecked](screenshots/tray-menu.png) | ![Dark tray menu with Click-through mode checked](screenshots/tray-menu-dark.png) |

<details>
<summary>Text, colors, startup, and updates in light and dark mode</summary>

**Text** lets you preview the font, size, and weight. In **Colors → Monitor palette**, select **Follow Windows** or choose **Custom** to edit individual colors.

| Light | Dark |
| :---: | :---: |
| ![Taskbar font and size preview](screenshots/text.png) | ![Font preview in dark mode](screenshots/text-dark.png) |
| ![Follow Windows with a transparent background and automatic contrast](screenshots/colors.png) | ![Custom palette with separate upload and download colors](screenshots/colors-dark.png) |

In **System**, set the refresh interval (`1000` ms is one second), startup, and automatic update checks. **Settings theme** changes Settings and the tray menu independently of the taskbar colors.

| Light | Dark |
| :---: | :---: |
| ![System settings with automatic updates on](screenshots/system.png) | ![Startup, click-through, and update controls in dark mode](screenshots/system-dark.png) |

</details>

## Remove TaskbarMonitor

Turn off **Settings → System → Start with Windows** and click **Apply**. Right-click the tray icon, choose **Exit Monitor**, then delete the extracted `TaskbarMonitor` folder.

<details>
<summary>Build from source</summary>

On Windows, use CMake with an x64 C++17 toolchain (MinGW-w64 or MSVC) and .NET Framework 4.7.2 or later.

```powershell
cmake -S . -B build
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
```

The layout tests simulate Explorer windows on a separate desktop, including edge changes, auto-hide, and crowded taskbars. The Settings previews use sample dimensions. Native Explorer measurements were checked on a Windows 11 23H2 bottom taskbar. Top and side placement still need confirmation across Windows versions with movable taskbars.

</details>

TaskbarMonitor uses the MIT license. For bundled components, see **Settings → Temperatures → Source and licenses**.
