#pragma once
#include "Common.h"

struct ThemeColors {
    COLORREF divider;
    COLORREF label;
    COLORREF value;
    COLORREF upload;
    COLORREF download;
    COLORREF background;
};

extern ThemeColors g_theme;
extern COLORREF g_transparentKey;

struct MonitorConfig;
ThemeColors ResolveTheme(const MonitorConfig& config, COLORREF& surface);
void UpdateThemeColors();
