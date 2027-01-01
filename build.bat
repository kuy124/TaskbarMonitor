@echo off
setlocal enabledelayedexpansion

powershell -NoProfile -ExecutionPolicy Bypass -File tools\build_sensors.ps1 -Output build\sensors
if errorlevel 1 exit /b %errorlevel%

echo [BUILD] Compiling embedded Windows manifest and version resources...
windres -I build/sensors -i src/TaskbarMonitor.rc -o build/TaskbarMonitor.res.o
if errorlevel 1 exit /b %errorlevel%

echo [BUILD] Compiling TaskbarMonitor C++ sources...
g++ -std=c++17 -O3 -mwindows -municode -static src/Config.cpp src/Theme.cpp src/WindowsUI.cpp src/Metrics.cpp src/HardwareSensors.cpp src/Renderer.cpp src/Activity.cpp src/TaskbarSync.cpp src/SettingsWindow.cpp src/StartupDialog.cpp src/License.cpp src/Updater.cpp src/Elevation.cpp src/Main.cpp build/TaskbarMonitor.res.o -o build/TaskbarMonitor.exe -ld2d1 -ldwrite -liphlpapi -lwlanapi -lgdi32 -lgdiplus -ldwmapi -lpdh -lpsapi -lshell32 -lcomctl32 -lcomdlg32 -lole32 -loleaut32 -luiautomationcore -luuid -lwbemuuid

if %errorlevel% neq 0 (
    echo [ERROR] Build failed.
    exit /b %errorlevel%
)

echo [OK] Successfully compiled build\TaskbarMonitor.exe!
echo [SIGN] Applying local code signature to prevent Unknown Publisher security warnings...

powershell -NoProfile -ExecutionPolicy Bypass -File tools\sign.ps1 build\TaskbarMonitor.exe
