#pragma once
#include "Common.h"
#include "TaskbarPlacement.h"

extern HWND g_hTaskbar;
extern bool g_overlayHidden; // Session only; survives Explorer replacing the monitor window.
extern TaskbarEdge g_taskbarEdge;
extern int g_availableLength; // Longest clear gap, or the full length until Explorer reports its layout.

void InitTaskbarHooks(HWND hWnd);
HWND SelectedTaskbar();
void CleanupTaskbarHooks();
void ShutdownTaskbarHooks();
void SyncWithTaskbar(HWND hWnd);
void RefreshOverlay(HWND hWnd);
void TickTaskbarPlacement(HWND hWnd);
bool IsAttachedToTaskbar(HWND hWnd, HWND taskbar);
