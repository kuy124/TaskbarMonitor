#pragma once
#include "Common.h"
#include <array>
#include <string>
#include <vector>

struct ThemeColors {
    COLORREF divider;
    COLORREF label;
    COLORREF value;
    COLORREF upload;
    COLORREF download;
    COLORREF background;
    COLORREF warning = 0;
    double luminance = 0;
};

extern ThemeColors g_theme;
extern COLORREF g_transparentKey;

struct MonitorConfig;
ThemeColors ResolveTheme(const MonitorConfig& config, COLORREF& surface);
void UpdateThemeColors();
COLORREF Readable(COLORREF color, double background);

using Palette = std::array<COLORREF,6>; // Labels, values, upload, download, dividers, background.
struct CustomTheme {
    std::wstring name;
    Palette colors;
    bool operator==(const CustomTheme& other) const { return name == other.name && colors == other.colors; }
};
using ThemeLibrary = std::vector<CustomTheme>;
constexpr size_t MaxThemes = 64;
constexpr size_t MaxThemeName = 40;
std::wstring HexColor(COLORREF color);
bool ParseHex(const wchar_t* text, COLORREF& color);
bool ValidThemeName(const ThemeLibrary& library, const std::wstring& name, int except = -1);
std::wstring EncodeThemes(const ThemeLibrary& library);
ThemeLibrary LoadThemes();
bool ReadThemeFile(const wchar_t* path, CustomTheme& result);
bool WriteThemeFile(const wchar_t* path, const CustomTheme& theme);
bool ReadAppearanceFile(const wchar_t* path, MonitorConfig& config);
bool WriteAppearanceFile(const wchar_t* path, const MonitorConfig& config);
