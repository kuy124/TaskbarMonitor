#pragma once
#include "Common.h"

bool RenderOverlay(HWND hWnd, HDC hdc, DWORD* targetPixels = nullptr, int targetStride = 0);
bool ScrollOverlay(int delta);
bool AdvanceScrollOverlay();
bool ScrollOverlayActive();
int ReadingAt(POINT point);

struct MonitorConfig;
struct OverlaySize { int width, height, rows; };
int PreviewRows(HWND monitor, const MonitorConfig& config);
OverlaySize RenderPreview(HWND monitor, HDC dc, RECT bounds, const MonitorConfig& config, int onlyReading = -1, bool live = false);
