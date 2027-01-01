#include "Theme.h"
#include "Config.h"
#include "WindowsUI.h"
#include <initializer_list>

COLORREF g_transparentKey = RGB(1, 1, 1);

static constexpr ThemeColors dark = {
    RGB(79,79,79), RGB(205,205,205), RGB(255,255,255), RGB(108,203,144), RGB(96,205,255), RGB(32,32,32)
};
static constexpr ThemeColors light = {
    RGB(180,184,190), RGB(66,70,78), RGB(22,24,28), RGB(15,112,54), RGB(0,90,175), RGB(238,240,243)
};
ThemeColors g_theme = dark;

static COLORREF TaskbarBackground() {
    const wchar_t* key = L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize";
    DWORD isLight = 0, tinted = 0, size = sizeof(DWORD);
    RegGetValueW(HKEY_CURRENT_USER, key, L"SystemUsesLightTheme", RRF_RT_REG_DWORD, nullptr, &isLight, &size);
    size = sizeof(DWORD);
    RegGetValueW(HKEY_CURRENT_USER, key, L"ColorPrevalence", RRF_RT_REG_DWORD, nullptr, &tinted, &size);
    DWORD color;
    BOOL opaque;
    if (tinted && SUCCEEDED(DwmGetColorizationColor(&color, &opaque)))
        return RGB(color >> 16, color >> 8, color);
    return isLight ? light.background : dark.background;
}

COLORREF Readable(COLORREF color, double background) {
    // Keep the original hue as far as possible, even on an accent-colored taskbar.
    const int target = background > .179 ? 0 : 255;
    COLORREF result = color;
    for (int step = 1; step <= 10; ++step) {
        double ratio = (ui::Luminance(result) + .05) / (background + .05);
        if (ratio >= 5.5 || ratio <= 1 / 5.5) break;
        auto blend = [=](int c) { return (c * (10 - step) + target * step) / 10; };
        result = RGB(blend(GetRValue(color)), blend(GetGValue(color)), blend(GetBValue(color)));
    }
    return result;
}

ThemeColors ResolveTheme(const MonitorConfig& config, COLORREF& surface) {
    const bool highContrast = ui::HighContrast();
    surface = highContrast ? GetSysColor(COLOR_WINDOW) : TaskbarBackground();
    const bool systemLight = ui::Luminance(surface) > .179;
    ThemeColors theme;
    if (config.themeMode == THEME_CUSTOM) {
        theme = {config.colDivider, config.colLabel, config.colValue,
                 config.colNetUp, config.colNetDown, config.colBackground};
    } else if (highContrast && config.themeMode == THEME_AUTO) {
        COLORREF text = GetSysColor(COLOR_WINDOWTEXT);
        theme = {text, text, text, text, text, surface};
    } else {
        bool useLight = config.themeMode == THEME_AUTO ? systemLight : config.themeMode == THEME_LIGHT;
        theme = useLight ? light : dark;
        if (config.transparentBg && config.autoContrast)
            theme.divider = systemLight ? light.divider : dark.divider;
    }

    if (!config.transparentBg) surface = theme.background;
    double background = ui::Luminance(surface);
    theme.luminance = background;
    theme.warning = background > .179 ? RGB(196, 43, 28) : RGB(255, 138, 128);
    if (config.autoContrast) {
        for (auto* color : {&theme.label, &theme.value, &theme.upload, &theme.download, &theme.warning})
            *color = Readable(*color, background);
        if (config.themeMode == THEME_CUSTOM) theme.divider = Readable(theme.divider, background);
    }
    return theme;
}

void UpdateThemeColors() {
    COLORREF surface;
    g_theme = ResolveTheme(g_config, surface);
    double background = ui::Luminance(surface);
    // Grayscale text edges blend with the key before the shell removes it.
    g_transparentKey = background > .179 ? RGB(254,254,254) : RGB(1,1,1);
    while (g_transparentKey == g_theme.background || g_transparentKey == g_theme.label ||
           g_transparentKey == g_theme.value || g_transparentKey == g_theme.upload ||
           g_transparentKey == g_theme.download || g_transparentKey == g_theme.divider || g_transparentKey == g_theme.warning)
        g_transparentKey += background > .179 ? -1 : 1;
}
