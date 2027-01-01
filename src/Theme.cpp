#include "Theme.h"
#include "Config.h"
#include "WindowsUI.h"
#include <initializer_list>
#include <cwctype>
#include <iomanip>
#include <sstream>

COLORREF g_transparentKey = RGB(1, 1, 1);

std::wstring HexColor(COLORREF color) {
    wchar_t text[8];
    swprintf_s(text,L"#%02X%02X%02X",GetRValue(color),GetGValue(color),GetBValue(color));
    return text;
}

bool ParseHex(const wchar_t* text, COLORREF& color) {
    if (*text == L'#') ++text;
    if (wcslen(text) != 6 || wcsspn(text,L"0123456789ABCDEFabcdef") != 6) return false;
    unsigned n = wcstoul(text,nullptr,16);
    color = RGB(n >> 16,n >> 8,n);
    return true;
}

bool ValidThemeName(const ThemeLibrary& library, const std::wstring& name, int except) {
    if (name.empty() || name.size() > MaxThemeName || iswspace(name.front()) || iswspace(name.back()) ||
        !WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,name.data(),int(name.size()),nullptr,0,nullptr,nullptr)) return false;
    for (auto c : name) if (iswcntrl(c) || c == L'\0') return false;
    if (!_wcsicmp(name.c_str(),L"Custom / None")) return false;
    for (auto& preset : themePresets) if (!_wcsicmp(name.c_str(),preset.name)) return false;
    for (int i=0; i<int(library.size()); ++i)
        if (i != except && !_wcsicmp(library[i].name.c_str(),name.c_str())) return false;
    return true;
}

// One line per theme: six #RRGGBB values in swatch order, then the display name.
std::wstring EncodeThemes(const ThemeLibrary& library) {
    std::wstring text;
    for (const auto& theme : library) {
        for (auto color : theme.colors) text += HexColor(color) + L" ";
        text += theme.name + L"\n";
    }
    return text;
}

static bool DecodeTheme(const std::wstring& line, CustomTheme& result) {
    CustomTheme theme;
    size_t pos = 0;
    for (auto& color : theme.colors) {
        if (pos+8 > line.size() || line[pos] != L'#' || line[pos+7] != L' ' ||
            !ParseHex(line.substr(pos,7).c_str(),color)) return false;
        pos += 8;
    }
    theme.name = line.substr(pos);
    if (!ValidThemeName({},theme.name)) return false;
    result = theme;
    return true;
}

ThemeLibrary LoadThemes() {
    wchar_t text[MaxThemes * (6*8 + MaxThemeName + 1) + 1]{};
    DWORD size = sizeof(text);
    if (RegGetValueW(HKEY_CURRENT_USER,CONFIG_REGISTRY_KEY,L"CustomThemesV1",RRF_RT_REG_SZ,nullptr,text,&size) != ERROR_SUCCESS) return {};
    ThemeLibrary library;
    const wchar_t* start = text;
    while (const wchar_t* end = wcschr(start,L'\n')) {
        CustomTheme theme;
        if (DecodeTheme(std::wstring(start,end),theme) && ValidThemeName(library,theme.name)) library.push_back(theme);
        if (library.size() == MaxThemes) break;
        start = end + 1;
    }
    return library;
}

static constexpr wchar_t ThemeHeader[] = L"TaskbarMonitor Theme 1\r\n";

static bool ReadText(const wchar_t* path, std::wstring& text) {
    HANDLE file = CreateFileW(path,GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
    if (file == INVALID_HANDLE_VALUE) return false;
    char bytes[16384];
    DWORD size = 0;
    bool ok = GetFileType(file) == FILE_TYPE_DISK && ReadFile(file,bytes,sizeof(bytes),&size,nullptr);
    CloseHandle(file);
    if (!ok || !size || size >= sizeof(bytes)) return false;
    text.resize(size);
    int n = MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,bytes,size,text.data(),size);
    text.resize(n);
    return n && text.find(L'\0') == std::wstring::npos;
}

bool ReadThemeFile(const wchar_t* path, CustomTheme& result) {
    std::wstring text;
    if (!ReadText(path,text)) return false;
    if (text.rfind(ThemeHeader,0) != 0 || text.back() != L'\n') return false;
    text.pop_back();
    return DecodeTheme(text.substr(_countof(ThemeHeader)-1),result);
}

static bool WriteText(const wchar_t* path, const std::wstring& text) {
    char bytes[16384];
    int n = WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,text.data(),int(text.size()),bytes,sizeof(bytes),nullptr,nullptr);
    if (!n || n >= int(sizeof(bytes))) return false;
    std::wstring temp = std::wstring(path) + L".tmp";
    HANDLE file = CreateFileW(temp.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
    if (file == INVALID_HANDLE_VALUE) return false;
    DWORD written;
    bool ok = WriteFile(file,bytes,n,&written,nullptr) && written == DWORD(n) && FlushFileBuffers(file);
    CloseHandle(file);
    if (ok && MoveFileExW(temp.c_str(),path,MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) return true;
    DeleteFileW(temp.c_str());
    return false;
}

bool WriteThemeFile(const wchar_t* path, const CustomTheme& theme) {
    return ValidThemeName({},theme.name) && WriteText(path,ThemeHeader + EncodeThemes({theme}));
}

bool WriteAppearanceFile(const wchar_t* path, const MonitorConfig& c) {
    std::wostringstream out;
    const auto& a = c.appearance;
    const auto& v = c.visuals;
    out << L"TaskbarMonitor Style 1\n" << c.themeMode << ' ' << c.settingsTheme << ' ' << c.themeSettingsUi << ' '
        << c.transparentBg << ' ' << c.autoContrast << ' ' << v.opacity << ' ' << v.radius << ' ' << v.gradient << '\n'
        << c.colLabel << ' ' << c.colValue << ' ' << c.colNetUp << ' ' << c.colNetDown << ' ' << c.colDivider << ' ' << c.colBackground << '\n'
        << std::quoted(c.fontFamily) << ' ' << c.fontSize << ' ' << c.fontWeight << ' ' << c.itemSpacing << ' ' << c.showDividers << ' '
        << c.rowMode << ' ' << c.netUnit << ' ' << a.mode << ' ' << a.rotationSec << ' ' << a.fahrenheit << ' ' << a.tooltips << ' '
        << v.favorites << ' ' << v.pinned << '\n';
    for (int i=0;i<Series::Count;++i) {
        const auto& r = a.reading[i];
        const auto& s = v.scale[i];
        out << std::quoted(r.label) << ' ' << r.color << ' ' << r.decimals << ' ' << r.labelMode << ' ' << r.warning << ' '
            << r.hideUnits << ' ' << r.low << ' ' << s.label << ' ' << s.enabled;
        for (auto limit : s.limits) out << ' ' << limit;
        for (auto color : s.colors) out << ' ' << color;
        out << '\n';
    }
    return out && WriteText(path,out.str());
}

bool ReadAppearanceFile(const wchar_t* path, MonitorConfig& config) {
    std::wstring text, name;
    if (!ReadText(path,text)) return false;
    std::wistringstream in(text);
    if (!std::getline(in,name) || name != L"TaskbarMonitor Style 1") return false;
    auto c = config;
    auto& a = c.appearance;
    auto& v = c.visuals;
    in >> c.themeMode >> c.settingsTheme >> c.themeSettingsUi >> c.transparentBg >> c.autoContrast >> v.opacity >> v.radius >> v.gradient;
    for (auto color : {&c.colLabel,&c.colValue,&c.colNetUp,&c.colNetDown,&c.colDivider,&c.colBackground})
        if (!(in >> *color) || *color > 0xffffff) return false;
    in >> std::quoted(name) >> c.fontSize >> c.fontWeight >> c.itemSpacing >> c.showDividers >> c.rowMode >> c.netUnit
       >> a.mode >> a.rotationSec >> a.fahrenheit >> a.tooltips >> v.favorites >> v.pinned;
    if (!in || name.empty() || name.size() >= _countof(c.fontFamily) || name.find_first_of(L"\r\n\t") != name.npos ||
        c.themeMode < 0 || c.themeMode > THEME_CUSTOM || c.settingsTheme < 0 || c.settingsTheme > THEME_LIGHT ||
        c.fontSize < 1 || c.fontSize > 24 || (c.fontWeight != 400 && c.fontWeight != 500 && c.fontWeight != 600 && c.fontWeight != 700) ||
        c.itemSpacing < 0 || c.itemSpacing > 100 || c.rowMode < 0 || c.rowMode > ROW_TWO || c.netUnit < 0 || c.netUnit > NET_UNIT_BITS ||
        a.mode < Classic || a.mode > Rotating || a.rotationSec < 1 || a.rotationSec > 300 || a.fahrenheit > 1 || a.tooltips > 1) return false;
    wcscpy_s(c.fontFamily,name.c_str());
    for (int i=0;i<Series::Count;++i) {
        auto& r = a.reading[i];
        auto& s = v.scale[i];
        in >> std::quoted(name) >> r.color >> r.decimals >> r.labelMode >> r.warning >> r.hideUnits >> r.low >> s.label >> s.enabled;
        for (auto& limit : s.limits) in >> limit;
        for (auto& color : s.colors) in >> color;
        if (!in || name.size() >= _countof(r.label) || name.find_first_of(L"\r\n\t") != name.npos || r.decimals < -1 || r.decimals > 3 ||
            r.labelMode < 0 || r.labelMode > 3 || r.warning < 0 || r.hideUnits > 1 || r.low > 1 || (r.color != CLR_INVALID && r.color > 0xffffff)) return false;
        wcscpy_s(r.label,name.c_str());
    }
    if (!(in >> std::ws).eof() || !v.Valid()) return false;
    config = c;
    return true;
}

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

    if (!config.transparentBg) {
        auto mix = [&](int fg,int bg) { return (fg * config.visuals.opacity + bg * (100-config.visuals.opacity))/100; };
        surface = RGB(mix(GetRValue(theme.background),GetRValue(surface)),mix(GetGValue(theme.background),GetGValue(surface)),
                      mix(GetBValue(theme.background),GetBValue(surface)));
    }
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
