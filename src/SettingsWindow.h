#pragma once
#include "Common.h"

extern HWND g_hSettingsWnd;

void OpenSettingsWindow(HINSTANCE hInstance, HWND hParentWnd);
void CloseSettingsWindow();
void SetSettingsOwner(HWND owner);
void RefreshHardwareSensorStatus();
void ShowTemperatureSettings();
