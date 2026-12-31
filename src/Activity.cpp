#include "Activity.h"
#include "NetworkRate.h"
#include "TemperatureEstimate.h"
#include "WindowsUI.h"
#include <algorithm>
#include <objidl.h>
#include <gdiplus.h>

static ActivityHistory history;
static HWND dashboardPage;
static RECT dashboardBounds;
static bool trayOpen;

void SetDashboardPage(HWND page, RECT bounds) {
    dashboardPage = page;
    dashboardBounds = bounds;
    SetDashboardSampling(page || trayOpen);
}

void ReceiveActivity(const NOTIFYICONDATAW& tray) {
    static ULONGLONG previous = 0;
    MonitorConfig sampled;
    ULONGLONG time;
    g_metrics = GetLatestMetrics(&sampled, &time);
    if (time == previous) return; // Sensor probes also post WM_METRICS_READY.
    previous = time;
    if (sampled.alerts != g_config.alerts || sampled.useLibreHardware != g_config.useLibreHardware) return;
    unsigned raised = history.Record(time, g_metrics, sampled);
    if (trayOpen) ui::RefreshTrayHeader();
    if (dashboardPage) InvalidateRect(dashboardPage, &dashboardBounds, FALSE);
    if (!raised) return;
    NOTIFYICONDATAW note = tray;
    note.uFlags = NIF_INFO;
    note.dwInfoFlags = NIIF_WARNING | NIIF_RESPECT_QUIET_TIME;
    wcscpy_s(note.szInfoTitle, L"TaskbarMonitor alert");
    const double values[] = {g_metrics.cpuUsage, g_metrics.gpuUsage, g_metrics.cpuTemp, g_metrics.gpuTemp};
    for (int i = 0; i < 4; ++i) if (raised & (1u << i)) {
        wchar_t line[64];
        swprintf_s(line, L"%ls%ls: %.0f%ls (limit %d%ls)", *note.szInfo ? L"\n" : L"",
                   Series::titles[i], values[i], i < 2 ? L"%" : L"\u00b0C", sampled.alerts[i], i < 2 ? L"%" : L"\u00b0C");
        wcscat_s(note.szInfo, line);
    }
    Shell_NotifyIconW(NIM_MODIFY, &note);
}

static void Trend(HDC dc, RECT r, const ui::Style& style, int series, COLORREF ink, double maximum, bool compact) {
    const auto& latest = history.samples.back();
    for (int i = 0; compact && i <= 4; ++i) {
        int x = r.left + (r.right-r.left)*i/4;
        ui::Fill(dc, {x,r.top,x+1,r.bottom}, style.edge);
    }
    ui::Fill(dc, {r.left,r.bottom,r.right,r.bottom+1}, style.edge);
    if (r.bottom <= r.top || r.right <= r.left || !ui::GraphicsReady()) return;
    Gdiplus::Graphics graph(dc);
    graph.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    Gdiplus::Color color(GetRValue(ink), GetGValue(ink), GetBValue(ink));
    Gdiplus::Pen pen(color, 1.8f * style.dpi / 96);
    pen.SetLineJoin(Gdiplus::LineJoinRound);
    Gdiplus::GraphicsPath path, fill;
    const bool shade = !compact && !style.highContrast;
    Gdiplus::PointF previous;
    // Close each continuous run at the baseline. Missing samples stay blank.
    auto finish = [&] {
        if (shade && fill.GetPointCount()) {
            fill.AddLine(previous.X, previous.Y, previous.X, float(r.bottom));
            fill.CloseFigure();
        }
    };
    ULONGLONG last = 0;
    for (const auto& s : history.samples) {
        double v = s.value[series];
        if (!std::isfinite(v) || v < 0) {
            if (last) finish();
            last = 0;
            continue;
        }
        float x = r.right - (latest.time - s.time) * (r.right - r.left) / 60000.0f;
        float y = r.bottom - float((r.bottom - r.top) * std::min(v / maximum, 1.0));
        Gdiplus::PointF point(x, y);
        if (last && s.time - last <= ULONGLONG(g_config.refreshRateMs * 2 + 1000)) {
            path.AddLine(previous, point);
            if (shade) fill.AddLine(previous, point);
        } else {
            if (last) finish();
            path.StartFigure();
            if (shade) fill.AddLine(x, float(r.bottom), x, y);
        }
        previous = point;
        last = s.time;
    }
    if (last) finish();
    if (fill.GetPointCount()) {
        Gdiplus::LinearGradientBrush wash(Gdiplus::Point(0,r.top), Gdiplus::Point(0,r.bottom+1),
            Gdiplus::Color(90,color.GetR(),color.GetG(),color.GetB()),
            Gdiplus::Color(18,color.GetR(),color.GetG(),color.GetB()));
        graph.FillPath(&wash, &fill);
    }
    graph.DrawPath(&pen, &path);
    if (last) {
        float radius = float(style.px(3));
        Gdiplus::SolidBrush dot(color);
        graph.FillEllipse(&dot, previous.X-radius, previous.Y-radius, radius*2, radius*2);
    }
}

static COLORREF ChartColor(const ui::Style& style, int id) {
    if (style.highContrast) return style.text;
    switch (id) {
    case Series::Cpu: return style.dark ? RGB(112,181,255) : RGB(24,95,194);
    case Series::Gpu: return style.dark ? RGB(196,160,255) : RGB(118,66,181);
    case Series::Ram: return style.dark ? RGB(82,210,194) : RGB(0,117,109);
    case Series::DiskActivity: return style.dark ? RGB(245,184,100) : RGB(159,89,8);
    case Series::Download: return style.dark ? RGB(96,205,255) : RGB(0,95,184);
    case Series::Upload: return style.dark ? RGB(108,203,144) : RGB(15,108,53);
    default: return style.accent;
    }
}

static int TextWidth(HDC dc, HFONT font, const wchar_t* text) {
    SIZE width{};
    auto old = SelectObject(dc, font);
    GetTextExtentPoint32W(dc, text, int(wcslen(text)), &width);
    SelectObject(dc, old);
    return width.cx;
}

static void DrawReadout(HDC dc, RECT area, const ui::Style& style, bool compact) {
    auto px = [&](int n) { return style.px(n); };
    ui::Fill(dc, area, compact ? style.card : style.window);
    if (history.samples.empty()) {
        ui::Text(dc, area, style.body, style.text, L"Waiting for the first reading...", DT_CENTER);
        return;
    }
    const auto& sample = history.samples.back();
    const auto& v = sample.value;
    int left = area.left + px(16), right = area.right - px(16);
    int start = left + px(92), end = right - px(94);
    int top = area.top + px(31), bottom = area.bottom - px(compact ? 32 : 38);
    if (compact) {
        ui::Text(dc, {left,area.top,start,top}, style.caption, style.secondary, L"Dashboard");
        ui::Text(dc, {start,area.top,end,top}, style.caption, style.secondary, L"60 s ago");
        ui::Text(dc, {start,area.top,end,top}, style.caption, style.secondary, L"Now", DT_RIGHT);
        ui::Text(dc, {end,area.top,right,top}, style.caption, style.secondary, L"Current", DT_RIGHT);
    }
    const int ids[] = {Series::Cpu, Series::Gpu, Series::Ram, Series::DiskActivity, Series::Download, Series::Upload};
    const wchar_t* labels[] = {L"CPU", L"GPU", L"Memory", L"Disk", L"Download", L"Upload"};
    const wchar_t* icons[] = {L"\xe950", L"\xe7f4", L"\xe964", L"\xeda2", L"\xe74b", L"\xe74a"};
    const int gap = px(10), middle = (area.left + area.right)/2;
    const int height = bottom - area.top - gap*2;
    const int rows[] = {0, height*38/100, height*70/100, height};
    for (int i = 0; i < 6; ++i) {
        int id = ids[i];
        wchar_t detail[48]{}, value[48]{};
        double maximum = 100;
        if (i < 2) FormatTemperature(v[Series::CpuTemp+i], sample.estimated[i], detail, _countof(detail));
        if (i == 2 && v[Series::Used] >= 0) swprintf_s(detail, L"%.1f GB used", v[Series::Used]);
        if (i == 3 && v[Series::FreeSpace] >= 0) swprintf_s(detail, L"%lc: %.0f GB free", history.drive, v[Series::FreeSpace]);
        if (i >= 4) {
            bool bits = g_config.netUnit == NET_UNIT_BITS;
            FormatNetworkSpeed(v[id], bits, value, _countof(value));
            maximum = -1;
            for (const auto& s : history.samples) if (std::isfinite(s.value[id])) maximum = std::max(maximum, s.value[id]);
            if (!compact && maximum >= 0) {
                wchar_t peak[32];
                FormatNetworkSpeed(maximum, bits, peak, _countof(peak));
                swprintf_s(detail, L"Peak %ls", peak);
            }
            maximum = std::max(1.0, maximum);
        } else if (v[id] < 0 || !std::isfinite(v[id])) wcscpy_s(value, L"N/A");
        else swprintf_s(value, L"%.0f%%", v[id]);
        if (compact) {
            int y = top + (bottom-top)*i/6, next = top + (bottom-top)*(i+1)/6;
            ui::Fill(dc, {left,y,right,y+1}, style.edge);
            ui::Text(dc, {left,y,start-px(4),next}, style.body, style.text, labels[i]);
            if (i < 2) ui::Text(dc, {left+px(34),y,start-px(4),next}, style.caption, style.secondary, detail);
            Trend(dc, {start,y+px(6),end,next-px(6)}, style, id, style.highContrast ? style.text : style.accent, maximum, true);
            ui::Text(dc, {end+px(5),y,right,next}, style.strong, style.text, value, DT_RIGHT);
            continue;
        }
        int row = i/2, y = area.top + rows[row] + row*gap, next = area.top + rows[row+1] + row*gap;
        int x = i%2 ? middle + gap/2 : area.left, edge = i%2 ? area.right : middle - gap/2;
        if (i != 5) ui::Box(dc, {x,y,i == 4 ? area.right : edge,next}, px(7), style.card,
                            style.highContrast ? style.edge : CLR_INVALID);
        if (i == 4) ui::Fill(dc, {middle,y+px(12),middle+1,next-px(12)}, style.edge);
        COLORREF ink = ChartColor(style, id);
        x += px(14);
        edge -= px(14);
        int head = std::min(px(50), (next-y)*3/5);
        int mid = y + head/2;
        ui::Text(dc, {x,y,x+px(20),y+head}, style.icons, ink, icons[i], DT_CENTER);
        RECT number{x+px(120),y,edge,y+head};
        ui::Text(dc, {x+px(27),y+px(2),number.left,mid+px(3)}, style.strong, style.text, labels[i]);
        ui::Text(dc, {x+px(27),mid+px(1),number.left,y+head}, style.caption, style.secondary, detail);
        if (auto unit = wcschr(value, L' ')) {
            *unit++ = 0;
            ui::Text(dc, {number.left,mid-px(6),edge,mid+px(15)}, style.body, style.secondary, unit, DT_RIGHT);
            number.right -= TextWidth(dc, style.body, unit) + px(5);
        }
        HFONT font = TextWidth(dc, style.title, value) <= number.right-number.left ? style.title : style.strong;
        ui::Text(dc, number, font, style.text, value, DT_RIGHT);
        Trend(dc, {x,y+head+px(3),edge,next-px(11)}, style, id, ink, maximum, false);
    }
    if (compact) ui::Fill(dc, {left,bottom,right,bottom+1}, style.edge);
    wchar_t power[64] = L"AC power", uptime[64];
    if (v[Series::Battery] >= 0) swprintf_s(power, L"Battery  %.0f%%%ls", v[Series::Battery], g_metrics.batteryCharging ? L"  (charging)" : L"");
    auto minutes = GetTickCount64()/60000;
    swprintf_s(uptime, L"Uptime  %lluh %02llum", minutes/60, minutes%60);
    if (!compact) {
        wchar_t battery[] = L"\xe7e8";
        if (v[Series::Battery] >= 0) {
            int level = std::clamp(int(v[Series::Battery]/10), 0, 10);
            battery[0] = g_metrics.batteryCharging ? L'\xe945' : level == 10 ? L'\xe83f' : L'\xe850' + level;
        }
        bottom += px(6);
        ui::Text(dc, {area.left,bottom,left+px(6),area.bottom}, style.icons, style.secondary, battery, DT_CENTER);
        left += px(12);
        right = area.right;
        int x = right - TextWidth(dc, style.body, uptime);
        ui::Text(dc, {x-px(28),bottom,x-px(6),area.bottom}, style.icons, style.secondary, L"\xe916", DT_CENTER);
    }
    ui::Text(dc, {left,bottom,right,area.bottom}, style.body, style.text, power);
    ui::Text(dc, {left,bottom,right,area.bottom}, style.body, style.text, uptime, DT_RIGHT);
    if (compact) ui::Fill(dc, {area.left,area.bottom-1,area.right,area.bottom}, style.edge);
}

static void PaintDashboard(HDC target, RECT r, const ui::Style& style, bool compact) {
    int w = r.right - r.left, h = r.bottom - r.top;
    if (w <= 0 || h <= 0) return;
    HDC dc = CreateCompatibleDC(target);
    HBITMAP bitmap = CreateCompatibleBitmap(target, w, h);
    auto old = dc && bitmap ? SelectObject(dc, bitmap) : nullptr;
    if (old) {
        DrawReadout(dc, {0,0,w,h}, style, compact);
        BitBlt(target, r.left, r.top, w, h, dc, 0, 0, SRCCOPY);
        SelectObject(dc, old);
    } else DrawReadout(target, r, style, compact);
    if (bitmap) DeleteObject(bitmap);
    if (dc) DeleteDC(dc);
}

void DrawDashboard(HDC dc, RECT area, const ui::Style& style) {
    PaintDashboard(dc, area, style, false);
}

UINT ui::ShowTrayMenu(HWND owner, RECT icon, TaskbarEdge edge, int mode, bool clickThrough) {
    if (trayOpen) return 0;
    trayOpen = true;
    SetDashboardSampling(true);
    UINT command = TrackTrayMenu(owner, icon, edge, mode, clickThrough,
        [](HDC dc, RECT area, const Style& style) { PaintDashboard(dc, area, style, true); });
    trayOpen = false;
    SetDashboardSampling(dashboardPage != nullptr);
    return command;
}
