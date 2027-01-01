#include "WindowsUI.h"
#include "Config.h"
#include "Resource.h"
#include "TaskbarPlacement.h"
#include <objidl.h>
#include <oleacc.h>
#include <gdiplus.h>
#include <algorithm>
#include <new>

namespace ui {
UINT WindowDpi(HWND window) {
    using GetDpi = UINT (WINAPI*)(HWND);
    static const auto getDpi = reinterpret_cast<GetDpi>(GetProcAddress(GetModuleHandleW(L"user32"), "GetDpiForWindow"));
    if (getDpi) return getDpi(window);
    HDC dc = GetDC(window);
    UINT dpi = dc ? GetDeviceCaps(dc, LOGPIXELSX) : 96;
    if (dc) ReleaseDC(window, dc);
    return dpi;
}

void FitWindow(HWND window, int width, int height) {
    RECT frame, client;
    GetWindowRect(window, &frame);
    GetClientRect(window, &client);
    const UINT dpi = WindowDpi(window);
    width = MulDiv(width, dpi, 96) + frame.right - frame.left - client.right;
    height = MulDiv(height, dpi, 96) + frame.bottom - frame.top - client.bottom;
    MONITORINFO monitor = {sizeof(monitor)};
    GetMonitorInfoW(MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST), &monitor);
    const RECT& area = monitor.rcWork;
    width = std::min(width, int(area.right - area.left));
    height = std::min(height, int(area.bottom - area.top));
    SetWindowPos(window, NULL, (area.left + area.right - width) / 2, (area.top + area.bottom - height) / 2,
                 width, height, SWP_NOZORDER | SWP_NOACTIVATE);
}

void Fill(HDC dc, RECT rect, COLORREF color) {
    SetDCBrushColor(dc, color);
    FillRect(dc, &rect, (HBRUSH)GetStockObject(DC_BRUSH));
}

bool GraphicsReady() {
    struct GraphicsSession {
        ULONG_PTR token = 0;
        GraphicsSession() {
            Gdiplus::GdiplusStartupInput input;
            Gdiplus::GdiplusStartup(&token, &input, nullptr);
        }
        ~GraphicsSession() { if (token) Gdiplus::GdiplusShutdown(token); }
    };
    static GraphicsSession session;
    return session.token != 0;
}

void Box(HDC dc, RECT rect, int radius, COLORREF fill, COLORREF border, int stroke) {
    if (!GraphicsReady()) {
        if (fill != CLR_INVALID) Fill(dc, rect, fill);
        if (border != CLR_INVALID) {
            SetDCBrushColor(dc, border);
            FrameRect(dc, &rect, (HBRUSH)GetStockObject(DC_BRUSH));
        }
        return;
    }
    using namespace Gdiplus;
    Graphics g(dc);
    g.SetSmoothingMode(SmoothingModeAntiAlias);
    g.SetPixelOffsetMode(PixelOffsetModeHalf);
    REAL inset = border == CLR_INVALID ? 0.0f : stroke * 0.5f;
    REAL x = rect.left + inset, y = rect.top + inset;
    REAL right = rect.right - inset, bottom = rect.bottom - inset;
    REAL d = std::min({2 * (radius - inset), right - x, bottom - y});
    if (d <= 0) return;
    GraphicsPath path;
    path.AddArc(x, y, d, d, 180, 90);
    path.AddArc(right - d, y, d, d, 270, 90);
    path.AddArc(right - d, bottom - d, d, d, 0, 90);
    path.AddArc(x, bottom - d, d, d, 90, 90);
    path.CloseFigure();
    auto color = [](COLORREF c) { return Color(255, GetRValue(c), GetGValue(c), GetBValue(c)); };
    if (fill != CLR_INVALID) {
        SolidBrush brush(color(fill));
        g.FillPath(&brush, &path);
    }
    if (border != CLR_INVALID) {
        Pen pen(color(border), static_cast<REAL>(stroke));
        g.DrawPath(&pen, &path);
    }
}

void Text(HDC dc, RECT rect, HFONT font, COLORREF color, const wchar_t* text, UINT align) {
    HGDIOBJ old = SelectObject(dc, font);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, color);
    DrawTextW(dc, text, -1, &rect, DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS | align);
    SelectObject(dc, old);
}

LRESULT Background(HDC dc, COLORREF color, COLORREF text) {
    SetBkColor(dc, color);
    SetTextColor(dc, text);
    SetDCBrushColor(dc, color);
    return (LRESULT)GetStockObject(DC_BRUSH);
}

double Luminance(COLORREF c) {
    auto linear = [](double v) { v /= 255; return v <= .04045 ? v / 12.92 : pow((v + .055) / 1.055, 2.4); };
    return .2126 * linear(GetRValue(c)) + .7152 * linear(GetGValue(c)) + .0722 * linear(GetBValue(c));
}

bool HighContrast() {
    HIGHCONTRASTW hc = {sizeof(hc)};
    return SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof(hc), &hc, 0) && (hc.dwFlags & HCF_HIGHCONTRASTON);
}

void Style::SetTheme(HWND hwnd, int mode) {
    DWORD light = 1, size = sizeof(light);
    RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                 L"AppsUseLightTheme", RRF_RT_REG_DWORD, nullptr, &light, &size);
    dark = mode == THEME_DARK || (mode == THEME_AUTO && !light);
    highContrast = HighContrast();
    if (highContrast) {
        window = card = control = hover = GetSysColor(COLOR_WINDOW);
        edge = stroke = text = secondary = GetSysColor(COLOR_WINDOWTEXT);
        accent = selected = GetSysColor(COLOR_HIGHLIGHT);
        onAccent = GetSysColor(COLOR_HIGHLIGHTTEXT);
        disabled = GetSysColor(COLOR_GRAYTEXT);
        dark = Luminance(window) < .18;
    } else {
        for (auto& c : chartColors) c = 0;
        window = dark ? RGB(32,32,32) : RGB(228,231,235);
        card = dark ? RGB(43,43,43) : RGB(248,249,250);
        control = dark ? RGB(55,55,55) : RGB(255,255,255);
        edge = dark ? RGB(65,65,65) : RGB(180,185,193);
        stroke = dark ? RGB(162,162,162) : RGB(92,98,107);
        text = dark ? RGB(255,255,255) : RGB(17,19,24);
        secondary = dark ? RGB(205,205,205) : RGB(68,74,84);
        disabled = dark ? RGB(155,155,155) : RGB(102,108,118);
        hover = dark ? RGB(49,49,49) : RGB(218,222,228);
        selected = dark ? RGB(58,58,58) : RGB(205,212,222);
        accent = dark ? RGB(96,205,255) : RGB(0,82,163);
        // Windows stores the accent ramp from lightest to darkest. Use a shade
        // that stays legible against the check marks and primary button text.
        DWORD palette[8];
        size = sizeof(palette);
        if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Accent",
                         L"AccentPalette", RRF_RT_REG_BINARY, nullptr, palette, &size) == ERROR_SUCCESS && size == sizeof(palette)) {
            for (int i = dark ? 1 : 4; i >= 0 && i <= 6; i += dark ? -1 : 1) {
                COLORREF shade = palette[i] & 0xffffff;
                if (dark ? Luminance(shade) >= .30 : Luminance(shade) <= .18) {
                    accent = shade;
                    break;
                }
            }
        }
        onAccent = dark ? RGB(0,0,0) : RGB(255,255,255);
    }
    if (!hwnd) return;
    BOOL immersive = dark;
    DWORD round = 2, backdrop = highContrast ? 1 : 2; // DWMSBT_NONE or DWMSBT_MAINWINDOW (Mica)
    DwmSetWindowAttribute(hwnd, DWMWA_USE_IMMERSIVE_DARK_MODE, &immersive, sizeof(immersive));
    DwmSetWindowAttribute(hwnd, DWMWA_WINDOW_CORNER_PREFERENCE, &round, sizeof(round));
    DwmSetWindowAttribute(hwnd, 38 /* DWMWA_SYSTEMBACKDROP_TYPE */, &backdrop, sizeof(backdrop));
    RedrawWindow(hwnd, NULL, NULL, RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN | RDW_FRAME);
}

void Style::ApplyCustomPalette(HWND hwnd, COLORREF background, COLORREF label, COLORREF value,
                               COLORREF upload, COLORREF download, COLORREF divider, COLORREF accentColor) {
    if (highContrast) return;
    auto mix = [](COLORREF a, COLORREF b, int t) {
        auto ch = [t](int x, int y) { return (x * (100 - t) + y * t) / 100; };
        return RGB(ch(GetRValue(a), GetRValue(b)), ch(GetGValue(a), GetGValue(b)), ch(GetBValue(a), GetBValue(b)));
    };
    // Custom swatches can be identical. Adjust the UI copy, keeping the user's colors intact.
    dark = Luminance(background) < .179;
    const COLORREF ink = dark ? RGB(255,255,255) : RGB(0,0,0);
    auto readable = [&](COLORREF c, COLORREF surface, double minimum) {
        double base = Luminance(surface) + .05;
        for (int t = 0; t < 100; t += 5) {
            COLORREF candidate = mix(c, ink, t);
            double ratio = (Luminance(candidate) + .05) / base;
            if (dark ? ratio >= minimum : ratio <= 1 / minimum) return candidate;
        }
        return ink;
    };
    window = background;
    auto surface = [&](COLORREF base, COLORREF tint, int amount) {
        COLORREF result = mix(base, tint, amount);
        double level = Luminance(result);
        return (dark ? level <= .18 : level >= .18) ? result : background;
    };
    card = surface(background, ink, dark ? 6 : 3);
    control = surface(background, ink, dark ? 11 : 1);
    hover = surface(card, ink, 7);
    selected = surface(card, accentColor, dark ? 18 : 14);
    COLORREF worst = window;
    for (auto c : {card, control, hover, selected})
        if (dark ? Luminance(c) > Luminance(worst) : Luminance(c) < Luminance(worst)) worst = c;
    text = readable(value, worst, 4.5);
    secondary = readable(label, worst, 4.5);
    disabled = readable(mix(label, background, 40), card, 4.5);
    edge = readable(divider, control, 3);
    stroke = readable(mix(label, background, 15), worst, 3);
    accent = readable(accentColor, worst, 3);
    onAccent = Luminance(accent) > .179 ? RGB(0,0,0) : RGB(255,255,255);
    chartColors[0] = chartColors[4] = readable(download, card, 3);
    chartColors[1] = accent;
    chartColors[2] = chartColors[5] = readable(upload, card, 3);
    chartColors[3] = readable(mix(upload, accentColor, 50), card, 3);
    if (!hwnd) return;
    BOOL immersive = dark;
    DWORD round = 2, backdrop = 1; // Disable Mica so the tinted window background shows through.
    DwmSetWindowAttribute(hwnd, DWMWA_USE_IMMERSIVE_DARK_MODE, &immersive, sizeof(immersive));
    DwmSetWindowAttribute(hwnd, DWMWA_WINDOW_CORNER_PREFERENCE, &round, sizeof(round));
    DwmSetWindowAttribute(hwnd, 38 /* DWMWA_SYSTEMBACKDROP_TYPE */, &backdrop, sizeof(backdrop));
    RedrawWindow(hwnd, NULL, NULL, RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN | RDW_FRAME);
}

void Style::ClearFonts() {
    for (HFONT font : {title, body, strong, caption, icons, symbols}) if (font) DeleteObject(font);
    title = body = strong = caption = icons = symbols = nullptr;
}

static bool FontAvailable(const wchar_t* name) {
    HDC dc = GetDC(NULL);
    LOGFONTW lf = {};
    lf.lfCharSet = DEFAULT_CHARSET;
    wcscpy_s(lf.lfFaceName, name);
    bool found = false;
    EnumFontFamiliesExW(dc, &lf, [](const LOGFONTW*, const TEXTMETRICW*, DWORD, LPARAM data) -> int {
        *reinterpret_cast<bool*>(data) = true;
        return 0;
    }, reinterpret_cast<LPARAM>(&found), 0);
    ReleaseDC(NULL, dc);
    return found;
}

const wchar_t* IconFace() {
    static const auto face = FontAvailable(L"Segoe Fluent Icons") ? L"Segoe Fluent Icons" : L"Segoe MDL2 Assets";
    return face;
}

void Style::SetDpi(HWND hwnd, UINT value, int titleSize) {
    ClearFonts();
    dpi = value;
    auto make = [&](int size, int weight, const wchar_t* name) {
        return CreateFontW(-px(size), 0, 0, 0, weight, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                           OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, name);
    };
    const wchar_t* face = FontAvailable(L"Segoe UI Variable Text") ? L"Segoe UI Variable Text" : L"Segoe UI";
    title = make(titleSize, FW_SEMIBOLD, FontAvailable(L"Segoe UI Variable Display") ? L"Segoe UI Variable Display" : face);
    body = make(14, FW_NORMAL, face);
    strong = make(14, FW_SEMIBOLD, face);
    caption = make(12, FW_NORMAL, face);
    icons = make(18, FW_NORMAL, IconFace());
    symbols = make(12, FW_NORMAL, IconFace());
    if (hwnd) EnumChildWindows(hwnd, [](HWND child, LPARAM font) -> BOOL {
        SendMessageW(child, WM_SETFONT, font, FALSE);
        return TRUE;
    }, (LPARAM)body);
}

void Style::Focus(HDC dc, RECT rect, HWND hwnd, COLORREF color) const {
    if (GetFocus() != hwnd || (SendMessageW(hwnd, WM_QUERYUISTATE, 0, 0) & UISF_HIDEFOCUS)) return;
    InflateRect(&rect, -1, -1);
    Box(dc, rect, px(4), CLR_INVALID, color, px(2));
}

void Style::Button(const NMCUSTOMDRAW& draw, COLORREF backdrop, bool primary, COLORREF swatch, bool shield) const {
    auto hwnd = draw.hdr.hwndFrom;
    HDC dc = draw.hdc;
    RECT r = draw.rc;
    bool enabled = IsWindowEnabled(hwnd);
    bool down = draw.uItemState & CDIS_SELECTED, hot = draw.uItemState & CDIS_HOT;
    bool active = primary && enabled;
    COLORREF fill = !enabled ? card : down ? selected : hot ? hover : control;
    COLORREF ink = !enabled ? disabled : text;
    if (active || (highContrast && enabled && (down || hot))) {
        fill = accent;
        ink = onAccent;
        if ((hot || down) && !highContrast) {
            int n = down ? 80 : 90;
            auto fade = [n](int a, int b) { return (a * n + b * (100 - n)) / 100; };
            fill = RGB(fade(GetRValue(accent), GetRValue(window)), fade(GetGValue(accent), GetGValue(window)),
                       fade(GetBValue(accent), GetBValue(window)));
        }
    }
    Fill(dc, r, backdrop);
    Box(dc, r, px(4), fill, active ? CLR_INVALID : edge);
    wchar_t label[128];
    GetWindowTextW(hwnd, label, _countof(label));
    if (swatch != CLR_INVALID) {
        int y = (r.top + r.bottom - px(20)) / 2;
        Box(dc, {r.left + px(12), y, r.left + px(32), y + px(20)}, px(4), swatch, stroke);
        r.left += px(44);
    } else if (shield) {
        SIZE size = {};
        HGDIOBJ old = SelectObject(dc, body);
        GetTextExtentPoint32W(dc, label, int(wcslen(label)), &size);
        SelectObject(dc, old);
        int x = (r.right - size.cx - px(24)) / 2;
        DrawIconEx(dc, x, (r.bottom - px(16)) / 2, LoadIconW(NULL, IDI_SHIELD), px(16), px(16), 0, NULL, DI_NORMAL);
        r.left += px(24);
    }
    Text(dc, r, body, ink, label, swatch == CLR_INVALID ? DT_CENTER : DT_LEFT);
    Focus(dc, draw.rc, hwnd, ink);
}

static void DialogFonts(HWND dialog, Style& style) {
    style.SetDpi(dialog, WindowDpi(dialog), 20);
    SendDlgItemMessageW(dialog, IDC_DIALOG_TITLE, WM_SETFONT, (WPARAM)style.title, FALSE);
    SendDlgItemMessageW(dialog, IDC_DIALOG_NOTE, WM_SETFONT, (WPARAM)style.caption, FALSE);
}

// Leave sizing, keyboard traversal and default-button behavior to the dialog manager.
static LRESULT CALLBACK DialogProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR primary, DWORD_PTR data) {
    Style& style = *reinterpret_cast<Style*>(data);
    switch (msg) {
    case WM_DPICHANGED: {
        LRESULT result = DefSubclassProc(hwnd, msg, wp, lp);
        DialogFonts(hwnd, style);
        RedrawWindow(hwnd, NULL, NULL, RDW_INVALIDATE | RDW_ALLCHILDREN);
        return result;
    }
    case WM_SETTINGCHANGE:
    case WM_THEMECHANGED:
    case WM_SYSCOLORCHANGE:
    case WM_DWMCOLORIZATIONCOLORCHANGED:
        style.SetTheme(hwnd);
        break;
    case WM_ERASEBKGND:
        return TRUE;
    case WM_PRINTCLIENT:
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = msg == WM_PAINT ? BeginPaint(hwnd, &ps) : (HDC)wp;
        RECT client, cancel;
        GetClientRect(hwnd, &client);
        GetWindowRect(GetDlgItem(hwnd, IDCANCEL), &cancel);
        MapWindowPoints(NULL, hwnd, (POINT*)&cancel, 2);
        int split = cancel.top - (client.bottom - cancel.bottom);
        Fill(dc, {0, 0, client.right, split}, style.card);
        Fill(dc, {0, split, client.right, split + 1}, style.edge);
        Fill(dc, {0, split + 1, client.right, client.bottom}, style.window);
        if (msg == WM_PAINT) EndPaint(hwnd, &ps);
        return 0;
    }
    case WM_CTLCOLORSTATIC:
        return Background((HDC)wp, style.card, GetDlgCtrlID((HWND)lp) == IDC_DIALOG_NOTE ? style.secondary : style.text);
    case WM_NOTIFY: {
        const auto& draw = *reinterpret_cast<NMCUSTOMDRAW*>(lp);
        if (draw.hdr.code == NM_CUSTOMDRAW && draw.dwDrawStage == CDDS_PREPAINT) {
            style.Button(draw, style.window, draw.hdr.idFrom == primary);
            return CDRF_SKIPDEFAULT;
        }
        break;
    }
    case WM_NCDESTROY:
        RemoveWindowSubclass(hwnd, DialogProc, primary);
        style.ClearFonts();
        delete &style;
        break;
    }
    return DefSubclassProc(hwnd, msg, wp, lp);
}

void StyleDialog(HWND dialog, int primary) {
    auto* style = new (std::nothrow) Style;
    if (!style || !SetWindowSubclass(dialog, DialogProc, primary, (DWORD_PTR)style)) {
        delete style;
        return;
    }
    DialogFonts(dialog, *style);
    style->SetTheme(dialog);
}

struct TrayItem {
    MSAAMENUINFO accessible; // Windows reads this at the start of owner-drawn item data.
    UINT id;
    const wchar_t* icon;
    wchar_t label[32];
};

struct TrayPopup {
    Style style;
    DrawMenuHeader drawHeader;
    HWND window = nullptr;
    RECT header{};
};
static TrayPopup* activePopup;

void RefreshTrayHeader() {
    auto* popup = activePopup;
    if (!popup || !IsWindowVisible(popup->window) || IsRectEmpty(&popup->header)) return;
    // The menu owns its background. Replace only the header, leaving hover and focus intact.
    if (HDC dc = GetDC(popup->window)) {
        popup->drawHeader(dc, popup->header, popup->style);
        ReleaseDC(popup->window, dc);
    }
}

static LRESULT CALLBACK MenuProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR, DWORD_PTR data) {
    auto& popup = *reinterpret_cast<TrayPopup*>(data);
    const Style& style = popup.style;
    if (msg == WM_ENTERIDLE && wp == MSGF_MENU && !popup.window) popup.window = (HWND)lp;
    if (msg == WM_MEASUREITEM && !wp) {
        auto& measure = *reinterpret_cast<MEASUREITEMSTRUCT*>(lp);
        measure.itemWidth = style.px(320);
        measure.itemHeight = style.px(measure.itemID ? 34 : measure.itemData ? 9 : 243);
        return TRUE;
    }
    if (msg == WM_DRAWITEM && !wp) {
        const auto& draw = *reinterpret_cast<DRAWITEMSTRUCT*>(lp);
        RECT r = draw.rcItem;
        if (!draw.itemData) {
            popup.header = r;
            popup.drawHeader(draw.hDC, r, style);
            return TRUE;
        }
        Fill(draw.hDC, r, style.card);
        if (!draw.itemID) {
            int y = (r.top + r.bottom) / 2;
            Fill(draw.hDC, {r.left, y, r.right, y + 1}, style.edge);
            return TRUE;
        }
        const auto& item = *reinterpret_cast<TrayItem*>(draw.itemData);
        InflateRect(&r, -style.px(4), -1);
        if (draw.itemState & ODS_SELECTED) Box(draw.hDC, r, style.px(4), style.selected);
        Text(draw.hDC, {r.left, r.top, r.left + style.px(38), r.bottom}, style.icons, style.text, item.icon, DT_CENTER);
        r.left += style.px(40);
        RECT label = r;
        if (draw.itemState & ODS_CHECKED) label.right -= style.px(38);
        Text(draw.hDC, label, draw.itemState & ODS_DEFAULT ? style.strong : style.body, style.text, item.label);
        if (draw.itemState & ODS_CHECKED) {
            r.right -= style.px(12);
            Text(draw.hDC, r, style.icons, style.accent, L"\xe73e", DT_RIGHT);
        }
        return TRUE;
    }
    return DefSubclassProc(hwnd, msg, wp, lp);
}

UINT TrackTrayMenu(HWND owner, RECT icon, TaskbarEdge edge, int mode, bool clickThrough, DrawMenuHeader drawHeader,
                   const TrayOptions* options) {
    HMENU menu = CreatePopupMenu();
    if (!menu) return 0;
    const bool hasProfiles = options && options->profileNames[0];
    HMENU profilesMenu = hasProfiles ? CreatePopupMenu() : nullptr;
    TrayItem profileItems[3]{};
    if (hasProfiles) {
        for (int i = 0; i < 3; ++i) {
            profileItems[i].id = ID_TRAY_PROFILE_BASE + i;
            profileItems[i].icon = L"\xe8fd";
            wcscpy_s(profileItems[i].label, options->profileNames[i] ? options->profileNames[i] : L"");
        }
    }
    TrayItem items[] = {
        {{}, ID_TRAY_SETTINGS, L"\xe713", L"Settings"},
        {{}, ID_TRAY_PROFILES, L"\xe8fd", L"Profiles"},
        {{}, ID_TRAY_TASKMGR, L"\xe9d9", L"Task Manager"},
        {{}, ID_TRAY_REFRESH, L"\xe72c", L"Refresh theme"},
        {{}, ID_TRAY_CLICKTHROUGH, L"\xe962", L"Click-through mode"},
        {{}, 0, nullptr, L""},
        {{}, ID_TRAY_EXIT, L"\xe7e8", L"Exit Monitor"}
    };
    TrayPopup popup{{}, drawHeader};
    auto& style = popup.style;
    style.SetTheme(nullptr, mode);
    if (options && options->customPalette) {
        style.ApplyCustomPalette(nullptr, options->bg, options->label, options->value,
                                 options->upload, options->download, options->divider, options->accent);
    }
    bool header = SetWindowSubclass(owner, MenuProc, 1, (DWORD_PTR)&popup);
    bool custom = header && !style.highContrast;
    HBRUSH background = nullptr;
    if (header) {
        UINT dpi = WindowDpi(owner);
        MONITORINFO monitor{sizeof(monitor)};
        if (GetMonitorInfoW(MonitorFromRect(&icon, MONITOR_DEFAULTTONEAREST), &monitor)) {
            auto& work = monitor.rcWork;
            dpi = std::min({dpi, UINT(MulDiv(work.bottom-work.top, 96, 480)), UINT(MulDiv(work.right-work.left, 96, 356))});
        }
        style.SetDpi(nullptr, dpi, 20);
        AppendMenuW(menu, MF_OWNERDRAW | MF_SEPARATOR, 0, nullptr);
        activePopup = &popup;
    }
    if (custom) {
        background = CreateSolidBrush(style.card);
        MENUINFO info = {sizeof(info), MIM_BACKGROUND, 0, 0, background};
        SetMenuInfo(menu, &info);
        if (profilesMenu) SetMenuInfo(profilesMenu, &info);
    }
    if (profilesMenu) {
        for (int i = 0; i < 3; ++i) {
            auto& pi = profileItems[i];
            pi.accessible = {MSAA_MENU_SIG, (DWORD)wcslen(pi.label), pi.label};
            MENUITEMINFOW info = {sizeof(info)};
            info.fMask = MIIM_FTYPE | MIIM_ID | MIIM_STATE | MIIM_STRING | MIIM_DATA;
            info.wID = pi.id;
            info.fType = MFT_STRING | (custom ? MFT_OWNERDRAW : 0);
            if (options->activeProfile == i) info.fState = MFS_CHECKED;
            info.dwTypeData = pi.label;
            info.dwItemData = (ULONG_PTR)&pi;
            InsertMenuItemW(profilesMenu, -1, TRUE, &info);
        }
    }
    for (auto& item : items) {
        if (item.id == ID_TRAY_PROFILES && !profilesMenu) continue;
        item.accessible = {MSAA_MENU_SIG, (DWORD)wcslen(item.label), item.label};
        MENUITEMINFOW info = {sizeof(info)};
        info.fMask = MIIM_FTYPE | MIIM_ID | MIIM_STATE | MIIM_STRING | MIIM_DATA;
        info.wID = item.id;
        info.fType = (item.id ? MFT_STRING : MFT_SEPARATOR) | (custom ? MFT_OWNERDRAW : 0);
        if (item.id == ID_TRAY_PROFILES && profilesMenu) {
            info.fMask |= MIIM_SUBMENU;
            info.hSubMenu = profilesMenu;
        }
        if (item.id == ID_TRAY_CLICKTHROUGH && clickThrough) info.fState = MFS_CHECKED;
        info.dwTypeData = item.label;
        info.dwItemData = (ULONG_PTR)&item;
        InsertMenuItemW(menu, -1, TRUE, &info);
    }
    SetMenuDefaultItem(menu, ID_TRAY_SETTINGS, FALSE);
    SetForegroundWindow(owner);
    POINT anchor = {(icon.left + icon.right) / 2, (icon.top + icon.bottom) / 2};
    UINT flags = TPM_RETURNCMD | TPM_RIGHTBUTTON;
    if (IsSideTaskbar(edge)) {
        anchor.x = edge == TaskbarEdge::Left ? icon.right : icon.left;
        flags |= TPM_VCENTERALIGN | (edge == TaskbarEdge::Left ? TPM_LEFTALIGN : TPM_RIGHTALIGN);
    } else {
        anchor.y = edge == TaskbarEdge::Top ? icon.bottom : icon.top;
        flags |= TPM_VERTICAL | TPM_CENTERALIGN | (edge == TaskbarEdge::Top ? TPM_TOPALIGN : TPM_BOTTOMALIGN);
    }
    TPMPARAMS params = {sizeof(params), icon};
    UINT command = TrackPopupMenuEx(menu, flags, anchor.x, anchor.y, owner, &params);
    PostMessageW(owner, WM_NULL, 0, 0);
    activePopup = nullptr;
    if (header) RemoveWindowSubclass(owner, MenuProc, 1);
    DestroyMenu(menu); // Also destroys attached profilesMenu submenu.
    if (background) DeleteObject(background);
    style.ClearFonts();
    return command;
}
}
