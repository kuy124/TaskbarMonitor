#pragma once
#include "Common.h"

bool RenderOverlay(HWND hWnd, HDC hdc);
bool ScrollOverlay(int delta);
bool AdvanceScrollOverlay();
bool ScrollOverlayActive();

struct MonitorConfig;
struct OverlaySize { int width, height, rows; };
int PreviewRows(HWND monitor, const MonitorConfig& config);
OverlaySize RenderPreview(HWND monitor, HDC dc, RECT bounds, const MonitorConfig& config);
