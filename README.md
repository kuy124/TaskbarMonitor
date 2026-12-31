# <img src="assets/logo.svg" alt="" width="36" height="36"> TaskbarMonitor

Check network speeds, CPU and GPU temperatures, and memory use right on your Windows taskbar. Choose which readings to keep beside the clock.

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="screenshots/taskbar-dark.png">
  <img src="screenshots/taskbar.png" alt="All readings in two rows, from upload and download speeds on the left to battery and uptime on the right">
</picture>

**[Download for Windows](https://github.com/kuy124/TaskbarMonitor/releases/latest)** · [Examples](#taskbar-examples) · [Scrolling](#scroll-through-readings) · [Layout](#fit-the-readings-to-your-taskbar) · [Temperatures](#cpu-and-gpu-temperatures) · [Settings](#settings-and-screenshots)

## Quick start

1. **Download the app.** Under **Assets** on the [latest release](https://github.com/kuy124/TaskbarMonitor/releases/latest) page, choose the versioned ZIP (for example, `TaskbarMonitor.1.2.12.zip`). Skip the **Source code** files.
2. **Unzip and run.** Right-click the ZIP, select **Extract All**, then open the `TaskbarMonitor` folder and double-click `TaskbarMonitor.exe`.
3. **Choose when to start.** Review the license and decide whether the app should start with Windows.
4. **Choose how to show temperatures.** Select **Use estimates** to get started without a driver, **Use sensors** for measured temperatures, or **Decide later**. You can change this in **Settings → Temperatures**.

**To open Settings**, click a reading on the taskbar or double-click the TaskbarMonitor icon in the system tray. If the icon is hidden, click the up arrow beside the clock.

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

Start with a preset in **Settings → Metrics**. You can then check or uncheck individual readings. The preview shows sample values. **Apply** saves your changes and keeps Settings open so you can check the live readings.

### Essentials: network speed, CPU, and memory

Choose **Essentials**, then set **Position → Reading rows → One row**.

![Essentials showing upload, download, CPU usage, and memory in one row](screenshots/essentials.png)

**↑** is upload (2.6 Mbps) and **↓** is download (46.7 Mbps). **RAM 46%** and **Used 7.4 GB** show the same memory use in two ways.

### Performance: usage, temperatures, and storage

Choose **Performance**, then set **Position → Reading rows → Two rows**.

![Performance showing CPU and GPU usage, estimated temperatures, memory, and 186 GB free on C:](screenshots/performance.png)

Here the CPU is at 28% usage and its [estimated temperature](#cpu-and-gpu-temperatures) is `~54°C`. **Disk 5%** shows activity. **C: 186 GB** is the space left on the drive.

### All readings: add battery and uptime

Choose **All readings** for the full layout shown at the top of this page. The last column shows 86% battery and 46 hours 50 minutes since Windows started. If you see **AC**, Windows hasn’t reported a battery.

<details>
<summary>Show the Metrics settings for All readings and Essentials</summary>

| All readings | Essentials |
| :---: | :---: |
| ![Metrics with all nine options selected and a two-row preview](screenshots/settings.png) | ![Metrics with Network speed, CPU usage, and Memory selected](screenshots/settings-dark.png) |

</details>

## Scroll through readings

If the readings don’t all fit, point at them and **use the mouse wheel or slide two fingers on the touchpad**. The thin bar shows your position and fades when you stop.

| Before scrolling | Scrolled to the end |
| :---: | :---: |
| ![Network speeds, CPU and GPU usage, and temperatures](screenshots/scroll-start.png) | ![Memory, disk, battery, and uptime with the scroll indicator at the right](screenshots/scroll-end.png) |

**Can’t click or scroll the readings?** Right-click the tray icon. If **Click-through mode** is checked, click it to turn it off. Turn it back on to send clicks to the taskbar underneath.

<details>
<summary>Where to find Click-through mode in the tray menu</summary>

| Click-through off | Click-through on |
| :---: | :---: |
| ![Light tray menu with Click-through mode unchecked](screenshots/tray-menu.png) | ![Dark tray menu with Click-through mode checked](screenshots/tray-menu-dark.png) |

</details>

## Fit the readings to your taskbar

TaskbarMonitor follows the main Windows taskbar. Open **Settings → Position** to adjust the layout.

- **Move readings near the clock:** Set **Monitor alignment** to **Next to system tray**. An offset of `12` leaves a 12-pixel gap when space allows.
- **Save space on a top or bottom taskbar:** Set **Reading rows** to **Two rows**. **Automatic** uses one row on short taskbars when it fits.
- **Use a left or right taskbar:** Readings stack vertically. On narrow bars, labels sit above the values. **Reading rows** is available only on top and bottom taskbars.

If the preview says **only … px free**, reduce **Reading gap**, turn off a few readings in **Metrics**, or [scroll through them](#scroll-through-readings).

<details>
<summary>Position screenshots for horizontal and vertical taskbars</summary>

| Automatic, two rows | One row |
| :---: | :---: |
| ![Bottom taskbar with automatic rows and a 12-pixel horizontal offset](screenshots/position.png) | ![Bottom taskbar with one row selected](screenshots/position-dark.png) |

| Left taskbar | Right taskbar |
| :---: | :---: |
| ![All readings stacked on a left taskbar](screenshots/position-left.png) | ![Essentials stacked on a right taskbar](screenshots/position-right-dark.png) |

**Offset** moves the readings along the taskbar. **Nudge** moves them across it.

To move the taskbar itself, use Windows settings:

- **Windows 11:** Look under **Settings → Personalization → Taskbar → Taskbar behaviors → Taskbar position**. Some versions only support the bottom edge.
- **Windows 10:** Unlock the taskbar, then right-click it and choose **Taskbar settings → Taskbar location on screen**.

</details>

## CPU and GPU temperatures

**Check for a `~` before the number.** `~54°C` is an estimate based on activity. `54°C` is a sensor reading. `N/A` means the reading is unavailable.

To switch from estimates to measured temperatures:

1. Open **Settings → Temperatures**, turn on **Use built-in hardware sensors**, and click **Apply**.
2. Click **Refresh sensors**. Look for the temperature and its source, such as **CPU Package** or **GPU Core**.
3. Click **Use detected readings** to show the available measurements on the taskbar.

**Still seeing a `~`?** If a sensor is unavailable, TaskbarMonitor can keep showing an estimate for that component. Try **Enable sensor access** or **Install sensor driver** if offered. Windows may ask for administrator approval to read sensors or install the PawnIO driver.

<details>
<summary>Temperature screenshots and AIDA64 setup</summary>

| Light | Dark |
| :---: | :---: |
| ![Measured temperatures from CPU Package and GPU Core](screenshots/temperatures.png) | ![Detected sensors and temperature controls in dark mode](screenshots/temperatures-dark.png) |

If you use **AIDA64**, open **Preferences → Hardware Monitoring → External Applications** in AIDA64. Enable shared memory, select the CPU and GPU temperatures to export, and keep AIDA64 running. In TaskbarMonitor, enable hardware sensors and click **Refresh sensors**. TaskbarMonitor checks shared memory first, then the Registry and WMI for missing readings.

</details>

## Settings and screenshots

Right-click the tray icon to open **Settings** or **Task Manager**, refresh the theme, or exit. In Settings, choose **Save and close** when you’re done.

| What to change | Where to find it |
| --- | --- |
| Network speed units | **Metrics → Network units**. Enable **Network speed** first, then choose **Bits per second** (Mbps) or **Bytes per second** (MB/s). |
| Which drive shows free space | **Metrics → Drive**. Enable **Disk activity and free space** first. A disconnected drive appears as **offline**. |
| Font size and weight | **Text**. Check the preview before applying. |
| Taskbar colors | **Colors → Monitor palette**. Select **Follow Windows** or **Custom**. |
| Settings and tray menu colors | **System → Settings theme**. This leaves the taskbar colors unchanged. |
| How often readings update | **System → Refresh interval (ms)**. Enter `1000` for once a second. |
| Startup and updates | **System → Start with Windows** or **Check for updates automatically**. |

<details>
<summary>Text, colors, startup, and updates in light and dark mode</summary>

| Light | Dark |
| :---: | :---: |
| ![Taskbar font and size preview](screenshots/text.png) | ![Font preview in dark mode](screenshots/text-dark.png) |
| ![Follow Windows with a transparent background and automatic contrast](screenshots/colors.png) | ![Custom palette with separate upload and download colors](screenshots/colors-dark.png) |
| ![System settings with automatic updates on](screenshots/system.png) | ![Startup, click-through, and update controls in dark mode](screenshots/system-dark.png) |

</details>

## Remove TaskbarMonitor

1. Turn off **Settings → System → Start with Windows** and click **Save and close**.
2. Right-click the tray icon and choose **Exit Monitor**.
3. Delete the extracted `TaskbarMonitor` folder.

## Build and license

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
