#include "Renderer.h"
#include "Config.h"
#include "Theme.h"
#include "Metrics.h"
#include "Activity.h"
#include "NetworkRate.h"
#include "TaskbarSync.h"
#include "TemperatureEstimate.h"
#include "WindowsUI.h"
#include <d2d1.h>
#include <dwrite.h>
#include <algorithm>
#include <cmath>

enum Group { Network, Load, Temperature, Memory, Disk, System, GroupCount };
static int g_scrollContentLength = 0, g_scrollViewportLength = 0;
static SmoothScrollPosition g_scrollPosition;
static bool g_scrollable = false;
static bool g_scrollIndicatorActive = false;
static ULONGLONG g_scrollLastInput = 0, g_scrollLastFrame = 0;
static int g_scrollLastAlpha = 0;

struct FontCache {
    int height = 0, weight = 0;
    wchar_t family[64]{};
    HFONT label = nullptr, value = nullptr, icons = nullptr;
    void Ensure(int h, const wchar_t* fam, int w) {
        if (label && value && icons && height == h && weight == w && wcscmp(family, fam) == 0) return;
        Clear();
        height = h; weight = w; wcscpy_s(family, fam);
        auto make = [](int sz, const wchar_t* f, int wt) {
            // Grayscale antialiasing avoids colored edges on the transparent taskbar.
            return CreateFontW(sz, 0, 0, 0, wt, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                               OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY, DEFAULT_PITCH, f);
        };
        label = make(h, fam, FW_NORMAL);
        value = make(h, fam, w);
        icons = make(MulDiv(h, 9, 10), ui::IconFace(), FW_NORMAL);
    }
    void Clear() {
        if (icons) DeleteObject(icons);
        if (label) DeleteObject(label);
        if (value) DeleteObject(value);
        icons = label = value = nullptr;
        height = weight = 0;
    }
    ~FontCache() { Clear(); }
};
static FontCache g_fonts;

static struct ScratchSurface {
    HDC dc = nullptr;
    HBITMAP bitmap = nullptr;
    HGDIOBJ oldBitmap = nullptr;
    void* pixels = nullptr;
    int width = 0, height = 0;
    HDC Ensure(HDC ref, int w, int h) {
        if (!dc) dc = CreateCompatibleDC(ref);
        if (!dc) return nullptr;
        if (!bitmap || w > width || h > height) {
            if (oldBitmap) { SelectObject(dc, oldBitmap); oldBitmap = nullptr; }
            if (bitmap) { DeleteObject(bitmap); bitmap = nullptr; }
            width = std::max(w, width);
            height = std::max(h, height);
            BITMAPINFO info = {};
            info.bmiHeader = {sizeof(BITMAPINFOHEADER), width, -height, 1, 32, BI_RGB};
            pixels = nullptr;
            bitmap = CreateDIBSection(dc, &info, DIB_RGB_COLORS, &pixels, nullptr, 0);
            if (!bitmap) { width = height = 0; return nullptr; }
            oldBitmap = SelectObject(dc, bitmap);
        }
        return dc;
    }
    ~ScratchSurface() {
        if (dc && oldBitmap) SelectObject(dc, oldBitmap);
        if (bitmap) DeleteObject(bitmap);
        if (dc) DeleteDC(dc);
    }
} g_scratch;

// Direct2D + DirectWrite renderer for transparent overlays so glyph coverage
// emits true premultiplied alpha without GDI color-key halos or distorted stems.
static struct D2DRenderer {
    ID2D1Factory* factory = nullptr;
    IDWriteFactory* dwrite = nullptr;
    ID2D1DCRenderTarget* rt = nullptr;
    ID2D1SolidColorBrush* brush = nullptr;
    IDWriteTextFormat* fLabel = nullptr;
    IDWriteTextFormat* fValue = nullptr;
    IDWriteTextFormat* fIcon = nullptr;
    float cachedEm = 0.f;
    int cachedWeight = 0;
    wchar_t cachedFamily[64]{};
    wchar_t cachedIconFamily[64]{};
    bool initFailed = false;

    bool EnsureTarget() {
        if (initFailed) return false;
        if (rt && brush) return true;
        if (!factory && FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, &factory))) {
            initFailed = true; return false;
        }
        if (!dwrite && FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
                                                  reinterpret_cast<IUnknown**>(&dwrite)))) {
            initFailed = true; return false;
        }
        D2D1_RENDER_TARGET_PROPERTIES props = D2D1::RenderTargetProperties(
            D2D1_RENDER_TARGET_TYPE_SOFTWARE,
            D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED),
            96.0f, 96.0f);
        if (FAILED(factory->CreateDCRenderTarget(&props, &rt)) || !rt) {
            initFailed = true; return false;
        }
        rt->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
        if (FAILED(rt->CreateSolidColorBrush(D2D1::ColorF(1, 1, 1, 1), &brush)) || !brush) {
            initFailed = true; return false;
        }
        return true;
    }

    void ReleaseFormats() {
        if (fIcon) { fIcon->Release(); fIcon = nullptr; }
        if (fLabel) { fLabel->Release(); fLabel = nullptr; }
        if (fValue) { fValue->Release(); fValue = nullptr; }
        cachedEm = 0.f;
        cachedWeight = 0;
        cachedFamily[0] = 0;
    }

    bool EnsureFormats(float em, const wchar_t* family, int weight) {
        if (!EnsureTarget()) return false;
        const wchar_t* iconFam = ui::IconFace();
        if (fLabel && fValue && fIcon && fabsf(cachedEm - em) < 0.01f &&
            cachedWeight == weight && wcscmp(cachedFamily, family) == 0 &&
            wcscmp(cachedIconFamily, iconFam) == 0)
            return true;
        ReleaseFormats();
        auto w = static_cast<DWRITE_FONT_WEIGHT>(std::clamp(weight, 100, 900));
        dwrite->CreateTextFormat(family, nullptr, DWRITE_FONT_WEIGHT_NORMAL,
                                 DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, em, L"", &fLabel);
        dwrite->CreateTextFormat(family, nullptr, w,
                                 DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, em, L"", &fValue);
        dwrite->CreateTextFormat(iconFam, nullptr, DWRITE_FONT_WEIGHT_NORMAL,
                                 DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, em * 0.78f, L"", &fIcon);
        if (!fLabel || !fValue || !fIcon) {
            ReleaseFormats();
            return false;
        }
        for (auto* f : {fLabel, fValue, fIcon}) {
            f->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
            f->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
        }
        cachedEm = em;
        cachedWeight = weight;
        wcscpy_s(cachedFamily, family);
        wcscpy_s(cachedIconFamily, iconFam);
        return true;
    }

    float Measure(IDWriteTextFormat* fmt, const wchar_t* text) const {
        if (!dwrite || !fmt || !text || !*text) return 0.f;
        IDWriteTextLayout* layout = nullptr;
        if (FAILED(dwrite->CreateTextLayout(text, static_cast<UINT32>(wcslen(text)), fmt, 1000.f, 200.f, &layout)) || !layout)
            return 0.f;
        DWRITE_TEXT_METRICS m = {};
        layout->GetMetrics(&m);
        layout->Release();
        return std::ceil(m.widthIncludingTrailingWhitespace);
    }

    void SetColor(COLORREF c, float alpha = 1.f) {
        brush->SetColor(D2D1::ColorF(GetRValue(c) / 255.f, GetGValue(c) / 255.f, GetBValue(c) / 255.f, alpha));
    }

    ~D2DRenderer() {
        ReleaseFormats();
        if (brush) brush->Release();
        if (rt) rt->Release();
        if (dwrite) dwrite->Release();
        if (factory) factory->Release();
    }
} g_d2d;

static bool SeriesAlerted(int series, unsigned mask) {
    switch (series) {
    case Series::Cpu: return (mask & (1u << Alert::Cpu)) != 0;
    case Series::Gpu: return (mask & (1u << Alert::Gpu)) != 0;
    case Series::CpuTemp: return (mask & (1u << Alert::CpuTemp)) != 0;
    case Series::GpuTemp: return (mask & (1u << Alert::GpuTemp)) != 0;
    case Series::Ram: return (mask & (1u << Alert::Ram)) != 0;
    case Series::FreeSpace: return (mask & (1u << Alert::DiskFree)) != 0;
    case Series::Battery: return (mask & (1u << Alert::Battery)) != 0;
    default: return false;
    }
}

bool ScrollOverlay(int delta) {
    if (!g_scrollable || !delta) return false;
    const bool wasAnimating = g_scrollPosition.Animating();
    if (!g_scrollPosition.ScrollBy(delta, g_scrollContentLength, g_scrollViewportLength)) return false;
    g_scrollLastInput = GetTickCount64();
    if (!wasAnimating) g_scrollLastFrame = g_scrollLastInput;
    g_scrollLastAlpha = 255;
    g_scrollIndicatorActive = true;
    return true;
}

bool AdvanceScrollOverlay() {
    ULONGLONG now = GetTickCount64();
    int oldOffset = g_scrollPosition.Offset();
    int elapsed = static_cast<int>(std::min<ULONGLONG>(now - g_scrollLastFrame, 100));
    g_scrollPosition.Advance(elapsed);
    g_scrollLastFrame = now;
    int alpha = ScrollIndicatorOpacity(now, g_scrollLastInput, 500, 180);
    bool changed = oldOffset != g_scrollPosition.Offset() || alpha != g_scrollLastAlpha;
    g_scrollLastAlpha = alpha;
    if (!alpha) g_scrollIndicatorActive = false;
    return changed;
}

bool ScrollOverlayActive() {
    return g_scrollPosition.Animating() || (g_scrollIndicatorActive && ScrollIndicatorOpacity(
        GetTickCount64(), g_scrollLastInput, 500, 180) > 0);
}

struct MetricRow {
    Group group;
    const wchar_t *label, *sample;
    COLORREF color;
    wchar_t value[64];
    int id, prefix;
    bool icon, graph;
    const wchar_t* symbol;
};

struct MetricColumn {
    MetricRow rows[2];
    int count, labelWidth, width;
    bool stacked;
};

static std::array<RECT,Series::Count> hitAreas{};

int ReadingAt(POINT point) {
    if (IsSideTaskbar(g_taskbarEdge)) point.y += g_scrollPosition.Offset();
    else point.x += g_scrollPosition.Offset();
    for (int i = 0; i < Series::Count; ++i) if (PtInRect(&hitAreas[i],point)) return i;
    return -1;
}

template<class Line> static void MiniGraph(int id, RECT bounds, bool preview, Line draw) {
    auto points = RecentValues(id);
    if (preview) points = {2,3,1,5,4,7,8,5,6,4,6,8};
    double peak = std::max(1.0,*std::max_element(points.begin(),points.end()));
    int x = 0, y = 0;
    for (int i = 0; i < int(points.size()); ++i) {
        int nextX = bounds.left + i * (bounds.right-bounds.left-1) / 11;
        int nextY = bounds.bottom-2-int(std::max(0.0,points[i])/peak * (bounds.bottom-bounds.top-4));
        if (i && points[i] >= 0 && points[i-1] >= 0) draw(x,y,nextX,nextY);
        x = nextX; y = nextY;
    }
}

static void BlitPreview(HDC hdc, const RECT& area, COLORREF background, HDC dc, int width, int height) {
    int w = area.right - area.left, h = area.bottom - area.top;
    ui::Fill(hdc, area, background);
    double scale = std::min({1.0, double(w) / width, double(h) / height});
    int destW = int(width * scale), destH = int(height * scale);
    int saved = SaveDC(hdc);
    SetStretchBltMode(hdc, HALFTONE);
    SetBrushOrgEx(hdc, 0, 0, NULL);
    StretchBlt(hdc, area.left + (w - destW) / 2, area.top + (h - destH) / 2,
               destW, destH, dc, 0, 0, width, height, SRCCOPY);
    RestoreDC(hdc, saved);
}

static bool DrawReadingsD2D(HDC hdc, int thickness, UINT dpi, const MonitorConfig& config,
                            const MetricColumn (&columns)[Series::Count], int count, int lines,
                            const ThemeColors& theme, const RECT& area, bool single, int sideLimit,
                            DWORD* targetPixels, int targetStride, COLORREF background,
                            OverlaySize& outSize, bool& needPairOrFit, int& outFit) {
    needPairOrFit = false;
    outFit = 0;
    const bool side = IsSideTaskbar(g_taskbarEdge);
    const int limit = side ? thickness / 3 : (thickness - 4) / lines;
    // Match Windows DPI scaling cleanly (pt -> px) while honoring compact taskbars.
    const float em = float(sideLimit ? sideLimit : std::min(MulDiv(config.fontSize, dpi, 72), std::max(8, limit)));
    // DirectWrite renders Segoe UI Variable Text with noticeably crisper small-size metrics than Display.
    const wchar_t* family = wcscmp(config.fontFamily, L"Segoe UI Variable Display") == 0
        ? L"Segoe UI Variable Text" : config.fontFamily;
    if (!g_d2d.EnsureFormats(em, family, config.fontWeight)) return false;

    auto labelFmt = [&](const MetricRow& row) { return row.icon ? g_d2d.fIcon : g_d2d.fLabel; };
    const int idealLine = std::max(1, int(std::round(em * 1.44f)));
    const int line = side ? idealLine : std::min(idealLine, std::max(1, (thickness - 2) / lines));
    const bool compact = config.appearance.mode == Compact;
    const int gap = MulDiv(compact ? 2 : 4, dpi, 96), edge = MulDiv(compact ? 3 : 6, dpi, 96);
    const int innerWidth = std::max(1, thickness - 2 * MulDiv(2, dpi, 96));

    MetricColumn localCols[Series::Count];
    for (int i = 0; i < count; ++i) localCols[i] = columns[i];

    int length = edge;
    if (side) lines = 0;
    for (int ci = 0; ci < count; ++ci) {
        auto& column = localCols[ci];
        if (!column.count) continue;
        int valueWidth = 0;
        for (int i = 0; i < column.count; ++i) {
            const auto& row = column.rows[i];
            column.labelWidth = std::max(column.labelWidth, row.prefix + int(g_d2d.Measure(labelFmt(row), row.label)));
            valueWidth = std::max({valueWidth, int(g_d2d.Measure(g_d2d.fValue, row.sample)),
                                   int(g_d2d.Measure(g_d2d.fValue, row.value))});
        }
        column.width = column.labelWidth + gap + valueWidth;
        if (length > edge) length += config.itemSpacing;
        if (side) {
            column.stacked = column.width > innerWidth;
            int rows = column.count * (column.stacked ? 2 : 1);
            lines += rows;
            length += rows * line;
        } else {
            length += column.width;
        }
    }
    length += edge;
    const int width = side ? thickness : std::max(40, length);
    const int height = side ? length : thickness;

    if (single && config.rowMode == ROW_AUTO && g_availableLength >= 0 && width > g_availableLength) {
        needPairOrFit = true;
        return true;
    }
    if (side && !sideLimit && g_availableLength >= 0 && height > g_availableLength) {
        int room = g_availableLength - 2 * edge - (count - 1) * config.itemSpacing;
        int target = std::max(MulDiv(7, dpi, 72), room / lines);
        if (target < int(em)) {
            needPairOrFit = true;
            outFit = target;
            return true;
        }
    }

    outSize = {width, height, lines};
    const bool preview = !targetPixels;
    if (preview && IsRectEmpty(&area)) return true;
    HDC dc = g_scratch.Ensure(hdc, width, height);
    if (!dc || !g_scratch.pixels) return false;
    RECT bindRect = {0, 0, width, height};
    if (FAILED(g_d2d.rt->BindDC(dc, &bindRect))) return false;

    auto centered = [&](int extent) {
        int room = std::max(0, thickness - extent);
        return room / 2 + std::clamp(config.offsetY, -room / 2, room - room / 2);
    };

    g_d2d.rt->BeginDraw();
    g_d2d.rt->Clear(preview ? D2D1::ColorF(GetRValue(background) / 255.f, GetGValue(background) / 255.f,
                                         GetBValue(background) / 255.f) : D2D1::ColorF(0, 0, 0, 0));
    const int top = side ? 0 : centered(lines * line);
    int cursor = edge;
    for (int ci = 0; ci < count; ++ci) {
        const auto& column = localCols[ci];
        if (!column.count) continue;
        if (cursor > edge) {
            if (config.showDividers && config.itemSpacing > 0) {
                int divider = cursor + config.itemSpacing / 2;
                int inset = std::min(gap, lines * line / 5);
                g_d2d.SetColor(theme.divider, 0.8f);
                if (side) {
                    float dy = float(divider) + 0.5f;
                    g_d2d.rt->DrawLine(D2D1::Point2F(float(edge), dy), D2D1::Point2F(float(width - edge), dy), g_d2d.brush, 1.f);
                } else {
                    float dx = float(divider) + 0.5f;
                    g_d2d.rt->DrawLine(D2D1::Point2F(dx, float(top + inset)), D2D1::Point2F(dx, float(top + lines * line - inset)), g_d2d.brush, 1.f);
                }
            }
            cursor += config.itemSpacing;
        }
        int x = side ? centered(column.stacked ? column.labelWidth : column.width) : cursor;
        int y = side ? cursor : top;
        for (int i = 0; i < column.count; ++i, y += line) {
            const auto& row = column.rows[i];
            if (!preview) hitAreas[row.id] = {side ? 0 : x,y,side ? width : x+column.width,y+line*(column.stacked ? 2 : 1)};
            int left = x;
            if (row.graph) {
                g_d2d.SetColor(row.color);
                int graphWidth = MulDiv(32,dpi,96);
                MiniGraph(row.id,{x,y,x+graphWidth-gap,y+line},preview,[](int x1,int y1,int x2,int y2) {
                    g_d2d.rt->DrawLine(D2D1::Point2F(float(x1),float(y1)),D2D1::Point2F(float(x2),float(y2)),g_d2d.brush,1.4f);
                });
                left += graphWidth;
            }
            if (left < x + row.prefix) {
                g_d2d.SetColor(theme.label);
                g_d2d.fIcon->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
                g_d2d.rt->DrawText(row.symbol,1,g_d2d.fIcon,D2D1::RectF(float(left),float(y),float(x+row.prefix),float(y+line)),g_d2d.brush);
            }
            auto* lf = labelFmt(row);
            lf->SetTextAlignment(column.stacked || row.icon ? DWRITE_TEXT_ALIGNMENT_CENTER : DWRITE_TEXT_ALIGNMENT_LEADING);
            g_d2d.SetColor(row.group == Network ? row.color : theme.label);
            g_d2d.rt->DrawText(row.label, static_cast<UINT32>(wcslen(row.label)), lf,
                               D2D1::RectF(float(x + row.prefix), float(y), float(x + column.labelWidth), float(y + line)), g_d2d.brush);
            if (column.stacked) {
                y += line;
                IDWriteTextFormat* vf = g_d2d.fValue;
                IDWriteTextFormat* tempFmt = nullptr;
                float textW = g_d2d.Measure(vf, row.value);
                if (textW > float(innerWidth) && textW > 0.f) {
                    float fitEm = std::max(6.f, em * float(innerWidth) / textW);
                    auto w = static_cast<DWRITE_FONT_WEIGHT>(std::clamp(config.fontWeight, 100, 900));
                    if (SUCCEEDED(g_d2d.dwrite->CreateTextFormat(family, nullptr, w, DWRITE_FONT_STYLE_NORMAL,
                            DWRITE_FONT_STRETCH_NORMAL, fitEm, L"", &tempFmt)) && tempFmt) {
                        tempFmt->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
                        tempFmt->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
                        vf = tempFmt;
                    }
                }
                float leftX = float(centered(innerWidth));
                vf->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
                g_d2d.SetColor(row.color);
                g_d2d.rt->DrawText(row.value, static_cast<UINT32>(wcslen(row.value)), vf,
                                   D2D1::RectF(leftX, float(y), leftX + float(innerWidth), float(y + line)), g_d2d.brush);
                if (tempFmt) tempFmt->Release();
            } else {
                g_d2d.fValue->SetTextAlignment(side ? DWRITE_TEXT_ALIGNMENT_TRAILING : DWRITE_TEXT_ALIGNMENT_LEADING);
                g_d2d.SetColor(row.color);
                g_d2d.rt->DrawText(row.value, static_cast<UINT32>(wcslen(row.value)), g_d2d.fValue,
                                   D2D1::RectF(float(x + column.labelWidth + gap), float(y),
                                               float(x + column.width + 2), float(y + line)), g_d2d.brush);
            }
        }
        cursor = side ? y : x + column.width;
    }
    if (FAILED(g_d2d.rt->EndDraw())) {
        if (g_d2d.brush) { g_d2d.brush->Release(); g_d2d.brush = nullptr; }
        if (g_d2d.rt) { g_d2d.rt->Release(); g_d2d.rt = nullptr; }
        return false;
    }

    if (preview) {
        BlitPreview(hdc, area, background, dc, width, height);
        return true;
    }
    GdiFlush();
    int w = area.right - area.left, h = area.bottom - area.top;
    g_scrollContentLength = side ? height : width;
    int viewportLength = side ? h : w;
    g_scrollable = g_scrollContentLength > viewportLength;
    g_scrollViewportLength = viewportLength;
    g_scrollPosition.Clamp(g_scrollContentLength, g_scrollViewportLength);
    if (!g_scrollable) g_scrollIndicatorActive = false;
    int scrollOffset = g_scrollPosition.Offset();
    const int cw = side ? std::min(w, width) : std::min(w, width - scrollOffset);
    const int ch = side ? std::min(h, height - scrollOffset) : std::min(h, height);
    const DWORD empty = 0x01000000u;
    for (int y = 0; y < h; ++y)
        std::fill_n(targetPixels + static_cast<size_t>(y) * targetStride, w, empty);
    const DWORD* src = static_cast<const DWORD*>(g_scratch.pixels);
    for (int y = 0; y < ch; ++y) {
        const int sy = side ? y + scrollOffset : y;
        const int sx = side ? 0 : scrollOffset;
        const DWORD* sr = src + static_cast<size_t>(sy) * g_scratch.width + sx;
        DWORD* dr = targetPixels + static_cast<size_t>(y) * targetStride;
        for (int x = 0; x < cw; ++x)
            dr[x] = sr[x] ? sr[x] : empty;
    }
    int alpha = g_scrollable && g_scrollIndicatorActive
        ? ScrollIndicatorOpacity(GetTickCount64(), g_scrollLastInput, 500, 180) : 0;
    if (alpha) {
        int trackLength = viewportLength;
        int thumbLength = ScrollbarThumbLength(trackLength, viewportLength, g_scrollContentLength, MulDiv(16, dpi, 96));
        int maxOffset = g_scrollContentLength - g_scrollViewportLength;
        int thumbOffset = ScrollbarThumbOffset(trackLength, thumbLength, scrollOffset, maxOffset);
        int barSize = std::max(2, MulDiv(3, dpi, 96));
        RECT bar = side
            ? (g_taskbarEdge == TaskbarEdge::Right
                ? RECT{area.left, area.top + thumbOffset, area.left + barSize, area.top + thumbOffset + thumbLength}
                : RECT{area.right - barSize, area.top + thumbOffset, area.right, area.top + thumbOffset + thumbLength})
            : (g_taskbarEdge == TaskbarEdge::Bottom
                ? RECT{area.left + thumbOffset, area.top, area.left + thumbOffset + thumbLength, area.top + barSize}
                : RECT{area.left + thumbOffset, area.bottom - barSize, area.left + thumbOffset + thumbLength, area.bottom});
        DWORD a = DWORD(alpha);
        DWORD thumbPx = (a << 24) | (((DWORD(GetRValue(theme.label)) * a + 127) / 255) << 16) |
                        (((DWORD(GetGValue(theme.label)) * a + 127) / 255) << 8) |
                        ((DWORD(GetBValue(theme.label)) * a + 127) / 255);
        int x0 = std::max(0, int(bar.left - area.left)), x1 = std::min(w, int(bar.right - area.left));
        int y0 = std::max(0, int(bar.top - area.top)), y1 = std::min(h, int(bar.bottom - area.top));
        for (int y = y0; y < y1; ++y)
            std::fill(targetPixels + static_cast<size_t>(y) * targetStride + x0,
                      targetPixels + static_cast<size_t>(y) * targetStride + x1, thumbPx);
    }
    return true;
}

static OverlaySize DrawReadings(HDC hdc, int thickness, UINT dpi, const MonitorConfig& config,
                                const SystemMetrics& metrics, const ThemeColors& theme,
                                COLORREF background, const RECT& area, bool preview, bool single,
                                int sideLimit = 0, DWORD* targetPixels = nullptr, int targetStride = 0, int onlyReading = -1) {
    const bool side = IsSideTaskbar(g_taskbarEdge);
    const unsigned alertMask = preview ? 0 : GetActiveAlertMask();
    MetricRow values[Series::Count] = {};
    wchar_t drive[] = {config.targetDrive[0], L':', 0};
    wchar_t battery[] = L"\xe7e8";
    if (metrics.hasBattery) {
        int level = std::clamp(int(metrics.batteryPercent / 10), 0, 10);
        battery[0] = metrics.batteryCharging ? L'\xe945' : level == 10 ? L'\xe83f' : L'\xe850' + level;
    }
    const wchar_t* symbols[] = {L"\xe950",L"\xe7f4",L"\xe9ca",L"\xe9ca",L"\xe74a",L"\xe74b",L"\xe964",L"\xe964",L"\xeda2",L"\xeda2",battery,L"\xe916",
        L"\xe823",L"\xe74b",L"\xe74a",L"\xe701",L"\xe896",L"\xe898",L"\xe916",L"\xe701",L"\xe964",L"\xe823",L"\xe945",L"\xe945",L"\xe895",L"\xe9ca",L"\xe945",L"\xe95e"};
    constexpr Group groups[] = {Load,Load,Temperature,Temperature,Network,Network,Memory,Memory,Disk,Disk,System,System,
        Load,Disk,Disk,Network,Network,Network,System,Network,Memory,Load,Load,Load,Load,Temperature,System,System};
    static_assert(_countof(groups) == Series::Count && _countof(symbols) == Series::Count);
    auto numbers = ReadingSnapshot(metrics,preview ? 9300000 : GetTickCount64());
    const auto& a = config.appearance;
    int visible = 0;
    if (!preview) hitAreas = {};
    for (int id = 0; id < Series::Count; ++id) {
        if (onlyReading >= 0 ? id != onlyReading : !config.Shown(id)) continue;
        ++visible;
        auto& r = values[id];
        const auto& style = a.reading[id];
        r.id = id; r.group = groups[id]; r.symbol = symbols[id];
        r.icon = style.labelMode == 2 || (!style.labelMode && !style.label[0] && (id == Series::Battery || id == Series::Uptime || id == Series::Upload || id == Series::Download));
        r.label = r.icon ? r.symbol : style.label[0] ? style.label : id == Series::FreeSpace ? drive : Series::labels[id];
        r.graph = a.mode == MiniGraphs && (!side || thickness >= MulDiv(100,dpi,96));
        r.prefix = (r.graph ? MulDiv(32,dpi,96) : 0) + (style.labelMode == 3 ? MulDiv(config.fontSize,dpi,72)+MulDiv(4,dpi,96) : 0);
        r.color = id == Series::Upload ? theme.upload : id == Series::Download ? theme.download : theme.value;
        if (style.color != CLR_INVALID) r.color = config.autoContrast ? Readable(style.color,theme.luminance) : style.color;
        bool estimated = (id == Series::CpuTemp && metrics.cpuTempEstimated) || (id == Series::GpuTemp && metrics.gpuTempEstimated);
        double v = numbers[id];
        if (SeriesAlerted(id,alertMask) || (style.warning && !estimated && v >= 0 && (style.low ? v <= style.warning : v >= style.warning))) r.color = theme.warning;
        auto text = ReadingText(id,v,config,estimated,true);
        if (id == Series::Battery && !metrics.hasBattery) text = L"AC";
        if (id == Series::Vram && v >= 0 && metrics.hardware.vramTotal > 0 && a.mode != Compact && !style.hideUnits) {
            text.resize(text.size()-3);
            text += L"/" + ReadingText(id,metrics.hardware.vramTotal,config,false,true);
        }
        wcscpy_s(r.value,text.c_str());
        r.sample = r.value;
        if (a.mode != Compact && !style.hideUnits && style.decimals == -1) {
            if (id == Series::Upload || id == Series::Download) r.sample = config.netUnit == NET_UNIT_BITS ? L"1000 Mbps" : L"1024 MB/s";
            else if (Series::Temperature(id)) r.sample = L"~100\u00b0C";
            else if (id == Series::Used) r.sample = L"99.9 GB";
            else if (id == Series::FreeSpace) r.sample = L"999 GB";
            else if (id == Series::Uptime || id == Series::Remaining) r.sample = L"999h 59m";
            else if (*Series::units[id] == L'%') r.sample = L"100%";
        }
    }
    int first = a.mode == Rotating && visible && !IsRectEmpty(&area) ? int(GetTickCount64() / (1000 * a.rotationSec) % ((visible+1)/2))*2 : 0;
    int index = 0;
    MetricColumn columns[Series::Count] = {};
    int count = 0, lines = 0;
    for (auto id : config.order) {
        const auto& row = values[id];
        if (!row.label) continue;
        if (a.mode == Rotating && (index++ / 2 != first / 2)) continue;
        if (single || !count || columns[count - 1].count == 2 ||
            (side && columns[count - 1].rows[0].group != row.group)) ++count;
        auto& column = columns[count - 1];
        column.rows[column.count++] = row;
        lines = std::max(lines, column.count);
    }
    if (!count) {
        if (targetPixels) {
            GdiFlush();
            for (int y = 0; y < area.bottom - area.top; ++y)
                std::fill_n(targetPixels + static_cast<size_t>(y) * targetStride, area.right - area.left, 0u);
        } else {
            ui::Fill(hdc, area, preview ? background : g_transparentKey);
        }
        return side ? OverlaySize{thickness, 40, 0} : OverlaySize{40, thickness, 0};
    }

    if (config.transparentBg && (targetPixels || preview)) {
        OverlaySize d2dSize = {};
        bool needRetry = false;
        int retryFit = 0;
        if (DrawReadingsD2D(hdc, thickness, dpi, config, columns, count, lines, theme, area, single, sideLimit,
                            targetPixels, targetStride, background, d2dSize, needRetry, retryFit)) {
            if (needRetry)
                return DrawReadings(hdc, thickness, dpi, config, metrics, theme, background, area, preview, false,
                                    retryFit, targetPixels, targetStride, onlyReading);
            return d2dSize;
        }
    }

    const int limit = side ? thickness / 3 : (thickness - 4) / lines;
    const int fontHeight = sideLimit ? sideLimit : std::min(MulDiv(config.fontSize, dpi, 72), std::max(8, limit));
    g_fonts.Ensure(fontHeight, config.fontFamily, config.fontWeight);
    HFONT label = g_fonts.label, value = g_fonts.value, icons = g_fonts.icons;
    auto labelFont = [&](const MetricRow& row) { return row.icon ? icons : label; };

    HDC measureDc = g_scratch.Ensure(hdc, 1, 1);
    if (!measureDc) return {40, thickness, 0};
    HGDIOBJ oldFont = SelectObject(measureDc, value);
    TEXTMETRICW tm = {};
    GetTextMetricsW(measureDc, &tm);
    const int line = tm.tmHeight;
    auto centered = [&](int extent) {
        int room = std::max(0, thickness - extent);
        return room / 2 + std::clamp(config.offsetY, -room / 2, room - room / 2);
    };
    const bool compact = config.appearance.mode == Compact;
    const int gap = MulDiv(compact ? 2 : 4, dpi, 96), edge = MulDiv(compact ? 2 : 4, dpi, 96);
    const int innerWidth = std::max(1, thickness - 2 * MulDiv(2, dpi, 96));
    auto measure = [measureDc](HFONT font, const wchar_t* text) {
        SelectObject(measureDc, font);
        // Match ui::Text: glyph overhang can cost DrawText an extra pixel (e.g. '%').
        RECT bounds = {};
        DrawTextW(measureDc, text, -1, &bounds, DT_CALCRECT | DT_SINGLELINE | DT_NOPREFIX);
        return int(bounds.right);
    };
    // Reserve the same space as readings change, including the estimate prefix.
    int length = edge;
    if (side) lines = 0;
    for (auto& column : columns) {
        if (!column.count) continue;
        int valueWidth = 0;
        for (int i = 0; i < column.count; ++i) {
            const auto& row = column.rows[i];
            column.labelWidth = std::max(column.labelWidth, row.prefix + measure(labelFont(row), row.label));
            valueWidth = std::max({valueWidth, measure(value, row.sample), measure(value, row.value)});
        }
        column.width = column.labelWidth + gap + valueWidth;
        if (length > edge) length += config.itemSpacing;
        if (side) {
            column.stacked = column.width > innerWidth;
            int rows = column.count * (column.stacked ? 2 : 1);
            lines += rows;
            length += rows * line;
        } else length += column.width;
    }
    length += edge;
    const int width = side ? thickness : std::max(40, length);
    const int height = side ? length : thickness;
    // Remeasure once if the nearest usable gap needs a more compact layout.
    bool pairRows = single && config.rowMode == ROW_AUTO && g_availableLength >= 0 && width > g_availableLength;
    int fit = 0;
    if (side && !sideLimit && g_availableLength >= 0 && height > g_availableLength) {
        int room = g_availableLength - 2 * edge - (count - 1) * config.itemSpacing;
        int target = std::max(MulDiv(7, dpi, 72), room / lines);
        if (target < fontHeight) fit = target;
    }
    if (pairRows || fit) {
        SelectObject(measureDc, oldFont);
        return DrawReadings(hdc, thickness, dpi, config, metrics, theme, background, area, preview, false, fit,
                            targetPixels, targetStride, onlyReading);
    }

    if (preview && IsRectEmpty(&area)) {
        SelectObject(measureDc, oldFont);
        return {width, height, lines};
    }

    HDC dc = g_scratch.Ensure(hdc, width, height);
    if (!dc) {
        SelectObject(measureDc, oldFont);
        return {width, height, lines};
    }
    ui::Fill(dc, {0, 0, width, height}, background);
    // A long rate or uptime can exceed even a full line on a narrow side bar.
    // Fit that value alone, without changing the height as the numbers update.
    auto stackedValue = [&](const MetricRow& row, int y) {
        HFONT fitted = value;
        int size = fontHeight;
        int extent = measure(value, row.value);
        while (extent > innerWidth && size > 1) {
            size = std::max(1, size * innerWidth / extent);
            SelectObject(dc, value);
            if (fitted != value) DeleteObject(fitted);
            fitted = CreateFontW(size, 0, 0, 0, config.fontWeight, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                                 OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY, DEFAULT_PITCH, config.fontFamily);
            extent = measure(fitted, row.value);
        }
        int x = centered(extent);
        ui::Text(dc, {x, y, x + extent, y + line}, fitted, row.color, row.value);
        SelectObject(dc, value);
        if (fitted != value) DeleteObject(fitted);
    };
    const int top = side ? 0 : centered(lines * line);
    int cursor = edge;
    for (const auto& column : columns) {
        if (!column.count) continue;
        if (cursor > edge) {
            if (config.showDividers && config.itemSpacing > 0) {
                int divider = cursor + config.itemSpacing / 2;
                int inset = std::min(gap, lines * line / 5);
                if (side) ui::Fill(dc, {edge, divider, width - edge, divider + 1}, theme.divider);
                else ui::Fill(dc, {divider, top + inset, divider + 1, top + lines * line - inset}, theme.divider);
            }
            cursor += config.itemSpacing;
        }
        int x = side ? centered(column.stacked ? column.labelWidth : column.width) : cursor;
        int y = side ? cursor : top;
        for (int i = 0; i < column.count; ++i, y += line) {
            const auto& row = column.rows[i];
            if (!preview) hitAreas[row.id] = {side ? 0 : x,y,side ? width : x+column.width,y+line*(column.stacked ? 2 : 1)};
            int left = x;
            if (row.graph) {
                int graphWidth = MulDiv(32,dpi,96);
                auto pen = SelectObject(dc,GetStockObject(DC_PEN));
                SetDCPenColor(dc,row.color);
                MiniGraph(row.id,{x,y,x+graphWidth-gap,y+line},preview,[dc](int x1,int y1,int x2,int y2) {
                    MoveToEx(dc,x1,y1,nullptr); LineTo(dc,x2,y2);
                });
                SelectObject(dc,pen);
                left += graphWidth;
            }
            if (left < x + row.prefix) ui::Text(dc,{left,y,x+row.prefix,y+line},icons,theme.label,row.symbol,DT_CENTER);
            ui::Text(dc, {x + row.prefix, y, x + column.labelWidth, y + line}, labelFont(row),
                      row.group == Network ? row.color : theme.label, row.label,
                     column.stacked || row.icon ? DT_CENTER : DT_LEFT);
            if (column.stacked) {
                y += line;
                stackedValue(row, y);
            } else {
                ui::Text(dc, {x + column.labelWidth + gap, y, x + column.width, y + line}, value,
                         row.color, row.value, side ? DT_RIGHT : DT_LEFT);
            }
        }
        cursor = side ? y : x + column.width;
    }
    int w = area.right - area.left, h = area.bottom - area.top;
    if (preview) {
        BlitPreview(hdc, area, background, dc, width, height);
    } else {
        g_scrollContentLength = side ? height : width;
        int viewportLength = side ? h : w;
        g_scrollable = g_scrollContentLength > viewportLength;
        g_scrollViewportLength = viewportLength;
        g_scrollPosition.Clamp(g_scrollContentLength, g_scrollViewportLength);
        if (!g_scrollable) g_scrollIndicatorActive = false;
        int scrollOffset = g_scrollPosition.Offset();
        ui::Fill(hdc, area, background);
        if (side) {
            BitBlt(hdc, area.left, area.top, std::min(w, width),
                   std::min(h, height - scrollOffset), dc, 0, scrollOffset, SRCCOPY);
        } else {
            BitBlt(hdc, area.left, area.top, std::min(w, width - scrollOffset),
                   std::min(h, height), dc, scrollOffset, 0, SRCCOPY);
        }
        int alpha = g_scrollable && g_scrollIndicatorActive
            ? ScrollIndicatorOpacity(GetTickCount64(), g_scrollLastInput, 500, 180) : 0;
        if (alpha) {
            int trackLength = viewportLength;
            int thumbLength = ScrollbarThumbLength(trackLength, viewportLength, g_scrollContentLength,
                                                   MulDiv(16, dpi, 96));
            int maxOffset = g_scrollContentLength - g_scrollViewportLength;
            int thumbOffset = ScrollbarThumbOffset(trackLength, thumbLength, scrollOffset, maxOffset);
            int barSize = std::max(2, MulDiv(3, dpi, 96));
            COLORREF under = background, over = theme.label;
            COLORREF thumb = RGB(
                (GetRValue(under) * (255 - alpha) + GetRValue(over) * alpha) / 255,
                (GetGValue(under) * (255 - alpha) + GetGValue(over) * alpha) / 255,
                (GetBValue(under) * (255 - alpha) + GetBValue(over) * alpha) / 255);
            RECT bar = side
                ? (g_taskbarEdge == TaskbarEdge::Right
                    ? RECT{area.left, area.top + thumbOffset, area.left + barSize, area.top + thumbOffset + thumbLength}
                    : RECT{area.right - barSize, area.top + thumbOffset, area.right, area.top + thumbOffset + thumbLength})
                : (g_taskbarEdge == TaskbarEdge::Bottom
                    ? RECT{area.left + thumbOffset, area.top, area.left + thumbOffset + thumbLength, area.top + barSize}
                    : RECT{area.left + thumbOffset, area.bottom - barSize, area.left + thumbOffset + thumbLength, area.bottom});
            ui::Fill(hdc, bar, thumb);
        }
        if (targetPixels) {
            // GDI clears alpha. Keep transparent gaps hit-testable for scrolling.
            GdiFlush();
            const DWORD key = RGB(GetBValue(background), GetGValue(background), GetRValue(background));
            for (int y = 0; y < h; ++y) {
                DWORD* row = targetPixels + static_cast<size_t>(y) * targetStride;
                for (int x = 0; x < w; ++x)
                    row[x] = config.transparentBg && (row[x] & 0xffffff) == key ? 0x01000000 : row[x] | 0xff000000;
            }
        }
    }
    SelectObject(dc, oldFont);
    return {width, height, lines};
}

static bool PreferSingleRow(const MonitorConfig& config, int thickness, UINT dpi) {
    return !IsSideTaskbar(g_taskbarEdge) && (config.rowMode == ROW_ONE ||
        (config.rowMode == ROW_AUTO && thickness < MulDiv(34, dpi, 96)));
}

bool RenderOverlay(HWND hWnd, HDC hdc, DWORD* targetPixels, int targetStride) {
    RECT client = {};
    GetClientRect(hWnd, &client);
    const bool side = IsSideTaskbar(g_taskbarEdge);
    int thickness = side ? client.right : client.bottom;
    if (thickness <= 0) thickness = side ? g_curWidth : g_monitorHeight;
    UINT dpi = ui::WindowDpi(hWnd);
    auto size = DrawReadings(hdc, thickness, dpi, g_config, g_metrics, g_theme,
                             g_config.transparentBg ? g_transparentKey : g_theme.background,
                             client, false, PreferSingleRow(g_config, thickness, dpi), 0,
                             targetPixels, targetStride);
    if (!size.rows) {
        g_scrollable = g_scrollIndicatorActive = false;
        g_scrollPosition.Clamp(0, 0);
    }
    int& length = side ? g_monitorHeight : g_curWidth;
    if (length != (side ? size.height : size.width)) {
        length = side ? size.height : size.width;
        PostMessageW(hWnd, WM_TASKBAR_SYNC, 0, 0);
    }
    return size.rows != 0;
}

OverlaySize RenderPreview(HWND monitor, HDC dc, RECT bounds, const MonitorConfig& config, int onlyReading) {
    // Unselected sensors aren't sampled. Examples let users preview them without starting a sensor.
    SystemMetrics sample = {28, 54, 12, 49, 46, 7.4, 5, 186, 325000, 5840000, 76,
                                  false, true, !config.useLibreHardware, !config.useLibreHardware,
                                  3.4, 16.0, 10.2, 4 * 3600};
    sample.diskRead = 123000000; sample.diskWrite = 32000000; sample.latency = 4;
    sample.receivedMB = 2450; sample.sentMB = 780; sample.wifi = 85;
    sample.hardware = {5.2,8,1850,45,85,3200,46,18.5,92};
    COLORREF surface;
    auto theme = ResolveTheme(config, surface);
    UINT dpi = ui::WindowDpi(monitor);
    int thickness = IsSideTaskbar(g_taskbarEdge) ? g_curWidth : g_monitorHeight;
    if (onlyReading >= 0) {
        // Magnify the isolated sample before rasterizing so small taskbar fonts stay sharp.
        dpi = MulDiv(dpi,3,2);
        thickness = MulDiv(thickness,3,2);
    }
    return DrawReadings(dc, thickness, dpi, config, sample, theme, surface, bounds, true,
                        PreferSingleRow(config, thickness, dpi),0,nullptr,0,onlyReading);
}

int PreviewRows(HWND monitor, const MonitorConfig& config) {
    if (!PreferSingleRow(config, g_monitorHeight, ui::WindowDpi(monitor))) return 2;
    HDC dc = GetDC(monitor);
    auto size = RenderPreview(monitor, dc, {}, config);
    ReleaseDC(monitor, dc);
    return size.rows;
}
