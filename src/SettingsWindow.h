#pragma once
#include "Common.h"

extern HWND g_hSettingsWnd;

void OpenSettingsWindow(HINSTANCE hInstance, HWND hParentWnd);
void CloseSettingsWindow();
void SetSettingsOwner(HWND owner);
void RefreshProfileSettings();
void RefreshHardwareSensorStatus();
void ShowTemperatureSettings();
void ShowReadingMenu(HWND monitor, POINT point, int id);
