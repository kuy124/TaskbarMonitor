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

static int previewMinutes;
void PreviewHistoryRange(int minutes) { previewMinutes = minutes; }
static int HistoryMinutes() { return previewMinutes ? previewMinutes : g_config.historyMinutes; }
static ULONGLONG HistoryDuration() { return ULONGLONG(HistoryMinutes()) * 60000; }

void ResetSessionStats() { history.ResetStats(); }

std::array<double,12> RecentValues(int id) {
    std::array<double,12> result;
    result.fill(-1);
    size_t pos = result.size();
    for (auto it = history.samples.rbegin(); pos && it != history.samples.rend(); ++it) result[--pos] = it->value[id];
    return result;
}

static std::wstring CurrentReading(int id) {
    std::wstring text = Series::titles[id];
    if (history.samples.empty()) return text + L"\r\nWaiting for the first reading";
    const auto& sample = history.samples.back();
    bool temp = id == Series::CpuTemp || id == Series::GpuTemp;
    bool estimated = temp && sample.estimated[id-Series::CpuTemp];
    text += L": " + ReadingText(id,sample.value[id],g_config,estimated);
    if (temp && sample.value[id] >= 0) {
        auto status = GetHardwareSensorStatus();
        auto source = id == Series::CpuTemp ? status.cpuSource : status.gpuSource;
        text += L"  (" + std::wstring(estimated ? L"estimated from load" : source.empty() ? L"hardware sensor" : source.c_str()) + L")";
    }
    if (id == Series::Vram && sample.vramTotal > 0) text += L" / " + ReadingText(id,sample.vramTotal,g_config);
    return text;
}

std::wstring ReadingDetails(int id) {
    if (id < 0 || id >= Series::Count) return {};
    auto text = CurrentReading(id);
    auto append = [&](std::wstring range, const ReadingStats& stats) {
        if (!stats.count) return;
        text += L"\r\n" + range + L"    Min " + ReadingText(id,stats.minimum,g_config) + L"    Max " +
            ReadingText(id,stats.maximum,g_config) + L"    Avg " + ReadingText(id,stats.Average(),g_config);
    };
    append(std::to_wstring(HistoryMinutes()) + L" min",history.Stats(id,HistoryDuration()));
    append(L"Session",history.session[id]);
    return text;
}

void SetDashboardPage(HWND page, RECT bounds) {
    dashboardPage = page;
    dashboardBounds = bounds;
    SetDashboardSampling(page || trayOpen);
}

unsigned GetActiveAlertMask() {
    return history.activeMask;
}

static std::deque<std::wstring> events;
static int muteOption;
static ULONGLONG muteUntil;

void MuteNotifications(int option) {
    muteOption = option;
    muteUntil = GetTickCount64() + (option == 1 ? 900000 : 3600000);
}

int NotificationMute() {
    if (muteOption != 3 && GetTickCount64() >= muteUntil) muteOption = 0;
    return muteOption;
}

std::wstring AlertLog() {
    std::wstring result;
    for (const auto& event : events) result += event + L"\r\n";
    return events.empty() ? L"No alerts this session." : result;
}

void ReceiveActivity(const NOTIFYICONDATAW& tray) {
    static ULONGLONG previous = 0;
    MonitorConfig sampled;
    ULONGLONG time;
    g_metrics = GetLatestMetrics(&sampled, &time);
    if (time == previous) return; // Sensor probes also post WM_METRICS_READY.
    previous = time;
    if (sampled.alerts != g_config.alerts || sampled.alertCooldownSec != g_config.alertCooldownSec ||
        sampled.useLibreHardware != g_config.useLibreHardware || sampled.rules.critical != g_config.rules.critical ||
        sampled.rules.sustain != g_config.rules.sustain || sampled.rules.sensorLoss != g_config.rules.sensorLoss) return;
    if (sampled.targetDrive[0] != g_config.targetDrive[0] || _wcsicmp(sampled.netAdapter, g_config.netAdapter) != 0) return;
    unsigned raised = history.Record(time, g_metrics, sampled);
    if (trayOpen) ui::RefreshTrayHeader();
    if (dashboardPage) InvalidateRect(dashboardPage, &dashboardBounds, FALSE);
    if (!(raised | history.recoveredMask | history.failedMask | history.restoredMask)) return;
    SYSTEMTIME now;
    GetLocalTime(&now);
    bool muted = NotificationMute() || g_config.rules.Quiet(now.wHour*60 + now.wMinute);
    NOTIFYICONDATAW note = tray;
    note.uFlags = NIF_INFO;
    note.szInfo[0] = 0;
    bool critical = (raised & history.criticalMask) != 0;
    note.dwInfoFlags = (critical ? NIIF_ERROR : raised || history.failedMask ? NIIF_WARNING : NIIF_INFO) | NIIF_RESPECT_QUIET_TIME;
    wcscpy_s(note.szInfoTitle,critical ? L"TaskbarMonitor critical alert" : raised || history.failedMask ? L"TaskbarMonitor alert" : L"TaskbarMonitor recovery");
    auto log = [&](const std::wstring& line,bool recovery) {
        wchar_t stamp[32];
        swprintf_s(stamp,L"%04u-%02u-%02u %02u:%02u:%02u   ",now.wYear,now.wMonth,now.wDay,now.wHour,now.wMinute,now.wSecond);
        events.push_front(stamp + line + (muted ? L" (muted)" : L""));
        if (events.size() > 100) events.pop_back();
        if (muted || (recovery && !g_config.rules.recovery)) return;
        if (wcslen(note.szInfo) + line.size() + 1 < _countof(note.szInfo)) {
            if (note.szInfo[0]) wcscat_s(note.szInfo,L"\n");
            wcscat_s(note.szInfo,line.c_str());
        }
    };
    for (int i = 0; i < Alert::Count; ++i) {
        unsigned bit = 1u << i;
        if (!((raised | history.recoveredMask) & bit)) continue;
        bool recovered = (history.recoveredMask & bit) != 0;
        bool severe = (history.criticalMask & bit) != 0;
        int limit = severe || !sampled.alerts[i] ? sampled.rules.critical[i] : sampled.alerts[i];
        wchar_t line[128];
        swprintf_s(line,L"%ls  %ls: %.0f%ls (limit %ls%d%ls)",recovered ? L"Recovered" : severe ? L"Critical" : L"Warning",
            Alert::titles[i],history.samples.back().value[Alert::series[i]],Alert::units[i],Alert::lowThreshold(i) ? L"\u2264" : L"",limit,Alert::units[i]);
        log(line,recovered);
    }
    for (int id : {Series::CpuTemp,Series::GpuTemp}) {
        if (history.failedMask & Series::bit(id)) log(std::wstring(Series::titles[id]) + L" sensor unavailable",false);
        if (history.restoredMask & Series::bit(id)) log(std::wstring(Series::titles[id]) + L" sensor restored",true);
    }
    if (*note.szInfo) Shell_NotifyIconW(NIM_MODIFY, &note);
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
        if (latest.time - s.time > HistoryDuration()) continue;
        double v = s.value[series];
        if (!std::isfinite(v) || v < 0) {
            if (last) finish();
            last = 0;
            continue;
        }
        float x = r.right - float(latest.time - s.time) * (r.right - r.left) / HistoryDuration();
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
        int topAlpha = style.dark ? 90 : 120;
        int bottomAlpha = style.dark ? 18 : 30;
        Gdiplus::LinearGradientBrush wash(Gdiplus::Point(0,r.top), Gdiplus::Point(0,r.bottom+1),
            Gdiplus::Color(topAlpha,color.GetR(),color.GetG(),color.GetB()),
            Gdiplus::Color(bottomAlpha,color.GetR(),color.GetG(),color.GetB()));
        graph.FillPath(&wash, &fill);
    }
    graph.DrawPath(&pen, &path);
    if (last) {
        float radius = float(style.px(3));
        Gdiplus::SolidBrush dot(color);
        graph.FillEllipse(&dot, previous.X-radius, previous.Y-radius, radius*2, radius*2);
    }
}

void DrawReadingChart(HDC dc, RECT area, const ui::Style& style, int id) {
    ui::Fill(dc,area,style.card);
    auto stats = history.Stats(id,HistoryDuration());
    if (!stats.count) {
        ui::Text(dc,area,style.body,style.secondary,history.samples.empty() ? L"Waiting for the first reading..." :
            L"No samples in this range. Check the reading in Metrics.",DT_CENTER);
        return;
    }
    InflateRect(&area,-style.px(8),-style.px(10));
    double maximum = *Series::units[id] == L'%' ? 100.0 : std::max(1.0,stats.maximum);
    Trend(dc,area,style,id,style.highContrast ? style.text : style.accent,maximum,false);
}

void DrawReadingSummary(HDC dc, RECT area, const ui::Style& style, int id) {
    ui::Fill(dc,area,style.card);
    const int height = (area.bottom-area.top)/4;
    RECT current{area.left,area.top,area.right,area.top+height};
    ui::Text(dc,current,style.strong,style.text,history.samples.empty() ? Series::titles[id] : CurrentReading(id).c_str());
    const wchar_t* headings[] = {L"Period",L"Minimum",L"Maximum",L"Average"};
    const auto range = std::to_wstring(HistoryMinutes()) + L" min";
    const ReadingStats stats[] = {history.Stats(id,HistoryDuration()),history.session[id]};
    for (int col=0; col<4; ++col) {
        int width = area.right-area.left;
        RECT cell{area.left+width*col/4,current.bottom,area.left+width*(col+1)/4,current.bottom+height};
        UINT align = col ? DT_RIGHT : DT_LEFT;
        ui::Text(dc,cell,style.caption,style.secondary,headings[col],align);
        for (int row=0; row<2; ++row) {
            OffsetRect(&cell,0,height);
            const auto& s = stats[row];
            const double value = col == 1 ? s.minimum : col == 2 ? s.maximum : s.Average();
            auto text = col ? ReadingText(id,value,g_config) : row ? std::wstring(L"Session") : range;
            ui::Text(dc,cell,style.body,style.text,text.c_str(),align);
        }
    }
}

static COLORREF ChartColor(const ui::Style& style, int id) {
    if (style.highContrast) return style.text;
    switch (id) {
    case Series::Cpu: return style.chartColors[0] ? style.chartColors[0] : (style.dark ? RGB(112,181,255) : RGB(15,76,170));
    case Series::Gpu: return style.chartColors[1] ? style.chartColors[1] : (style.dark ? RGB(196,160,255) : RGB(96,46,160));
    case Series::Ram: return style.chartColors[2] ? style.chartColors[2] : (style.dark ? RGB(82,210,194) : RGB(0,98,90));
    case Series::DiskActivity: return style.chartColors[3] ? style.chartColors[3] : (style.dark ? RGB(245,184,100) : RGB(138,72,0));
    case Series::Download: return style.chartColors[4] ? style.chartColors[4] : (style.dark ? RGB(96,205,255) : RGB(0,78,158));
    case Series::Upload: return style.chartColors[5] ? style.chartColors[5] : (style.dark ? RGB(108,203,144) : RGB(11,94,45));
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
        auto range = std::to_wstring(HistoryMinutes()) + L" min ago";
        ui::Text(dc, {start,area.top,end,top}, style.caption, style.secondary, range.c_str());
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
        if (i == 0) {
            wcscpy_s(detail,ReadingText(Series::CpuTemp,v[Series::CpuTemp],g_config,sample.estimated[0]).c_str());
            if (!compact && sample.cpuClockGHz > 0) {
                wchar_t freq[24];
                swprintf_s(freq, L"  \u00b7  %.2f GHz", sample.cpuClockGHz);
                wcscat_s(detail, freq);
            }
        }
        if (i == 1) wcscpy_s(detail,ReadingText(Series::GpuTemp,v[Series::GpuTemp],g_config,sample.estimated[1]).c_str());
        if (i == 2 && v[Series::Used] >= 0) {
            if (sample.memTotalGB > 0)
                swprintf_s(detail, L"%.1f / %.0f GB", v[Series::Used], sample.memTotalGB);
            else
                swprintf_s(detail, L"%.1f GB used", v[Series::Used]);
            if (!compact && sample.memCommitGB > 0) {
                wchar_t commit[24];
                swprintf_s(commit, L" (%.1f c)", sample.memCommitGB);
                wcscat_s(detail, commit);
            }
        }
        if (i == 3 && v[Series::FreeSpace] >= 0) swprintf_s(detail, L"%lc: %.0f GB free", history.drive, v[Series::FreeSpace]);
        if (i >= 4) {
            bool bits = g_config.netUnit == NET_UNIT_BITS;
            FormatNetworkSpeed(v[id], bits, value, _countof(value));
            maximum = history.Stats(id,HistoryDuration()).maximum;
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
                            style.highContrast || !style.dark ? style.edge : CLR_INVALID);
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
    wchar_t power[80] = L"AC power", uptime[64];
    if (v[Series::Battery] >= 0) {
        if (sample.batteryCharging)
            swprintf_s(power, L"Battery  %.0f%%  (charging)", v[Series::Battery]);
        else if (sample.batterySeconds > 0) {
            int mins = sample.batterySeconds / 60;
            swprintf_s(power, L"Battery  %.0f%%  (%dh %02dm left)", v[Series::Battery], mins / 60, mins % 60);
        } else {
            swprintf_s(power, L"Battery  %.0f%%", v[Series::Battery]);
        }
    }
    auto minutes = GetTickCount64()/60000;
    swprintf_s(uptime, L"Uptime  %lluh %02llum", minutes/60, minutes%60);
    if (!compact) {
        wchar_t battery[] = L"\xe7e8";
        if (v[Series::Battery] >= 0) {
            int level = std::clamp(int(v[Series::Battery]/10), 0, 10);
            battery[0] = sample.batteryCharging ? L'\xe945' : level == 10 ? L'\xe83f' : L'\xe850' + level;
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
    TrayOptions options{};
    for (int i = 0; i < 3; ++i) options.profileNames[i] = g_config.profileNames[i];
    options.activeProfile = g_config.activeProfile;
    if (g_config.themeSettingsUi && g_config.themeMode == THEME_CUSTOM) {
        int preset = FindThemePreset(g_config);
        options.customPalette = true;
        options.bg = g_config.colBackground;
        options.label = g_config.colLabel;
        options.value = g_config.colValue;
        options.upload = g_config.colNetUp;
        options.download = g_config.colNetDown;
        options.divider = g_config.colDivider;
        options.accent = preset >= 0 ? themePresets[preset].accent : g_config.colNetDown;
    }
    UINT command = TrackTrayMenu(owner, icon, edge, mode, clickThrough,
        [](HDC dc, RECT area, const Style& style) { PaintDashboard(dc, area, style, true); }, &options);
    trayOpen = false;
    SetDashboardSampling(dashboardPage != nullptr);
    return command;
}
