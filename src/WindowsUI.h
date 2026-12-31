#pragma once
#include "Common.h"

enum class TaskbarEdge;

namespace ui {
UINT WindowDpi(HWND window);
const wchar_t* IconFace();
double Luminance(COLORREF color);
bool HighContrast();
void FitWindow(HWND window, int width, int height);
void StyleDialog(HWND dialog, int primary);
UINT ShowTrayMenu(HWND owner, RECT icon, TaskbarEdge edge, int mode, bool clickThrough);
struct Style;
using DrawMenuHeader = void (*)(HDC, RECT, const Style&);
UINT TrackTrayMenu(HWND owner, RECT icon, TaskbarEdge edge, int mode, bool clickThrough, DrawMenuHeader drawHeader);
void RefreshTrayHeader();
bool GraphicsReady();
void Fill(HDC dc, RECT rect, COLORREF color);
void Box(HDC dc, RECT rect, int radius, COLORREF fill, COLORREF border = CLR_INVALID, int stroke = 1);
void Text(HDC dc, RECT rect, HFONT font, COLORREF color, const wchar_t* text, UINT align = DT_LEFT);
LRESULT Background(HDC dc, COLORREF color, COLORREF text);

struct Style {
    UINT dpi = 96;
    bool dark = false, highContrast = false;
    COLORREF window, card, control, edge, stroke, text, secondary, accent, onAccent, hover, selected, disabled;
    HFONT title = nullptr, body = nullptr, strong = nullptr, caption = nullptr, icons = nullptr, symbols = nullptr;

    int px(int value) const { return MulDiv(value, dpi, 96); }
    void SetTheme(HWND hwnd, int mode = 0);
    void SetDpi(HWND hwnd, UINT value, int titleSize);
    void ClearFonts();
    void Focus(HDC dc, RECT rect, HWND hwnd, COLORREF color) const;
    void Button(const NMCUSTOMDRAW& draw, COLORREF backdrop, bool primary,
                COLORREF swatch = CLR_INVALID, bool shield = false) const;
};
}
