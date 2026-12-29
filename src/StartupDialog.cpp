#include "StartupDialog.h"
#include "Resource.h"
#include "WindowsUI.h"

static INT_PTR CALLBACK TemperatureDialog(HWND dialog, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_INITDIALOG) {
        int choice = lp ? IDYES : IDNO;
        ui::StyleDialog(dialog, choice);
        SendMessageW(dialog, DM_SETDEFID, choice, 0);
        SetFocus(GetDlgItem(dialog, choice));
        return FALSE;
    }
    if (msg == WM_COMMAND && (LOWORD(wp) == IDYES || LOWORD(wp) == IDNO || LOWORD(wp) == IDCANCEL)) {
        EndDialog(dialog, LOWORD(wp));
        return TRUE;
    }
    return FALSE;
}

bool AskForTemperatureChoice(HWND owner) {
    if (g_config.temperatureChoiceMade) return false;
    INT_PTR answer = DialogBoxParamW(GetModuleHandleW(NULL), MAKEINTRESOURCEW(IDD_TEMPERATURES), owner,
                                    TemperatureDialog, g_config.useLibreHardware);
    if (answer == IDYES || answer == IDNO) SaveTemperatureChoice(answer == IDYES, owner);
    else g_config.useLibreHardware = false;
    return answer == IDYES;
}

const wchar_t* GetAutostartStatusText(const AutostartInfo& info) {
    switch (info.status) {
    case AUTOSTART_NOT_CONFIGURED: return L"Startup status: Not configured";
    case AUTOSTART_ENABLED: return L"Startup status: Enabled";
    case AUTOSTART_DISABLED_BY_SYSTEM: return L"Startup status: Disabled by Windows";
    case AUTOSTART_OTHER_PATH: return L"Startup status: Another copy is configured";
    default: return info.isPolicyManaged ? L"Startup status: Controlled by system policy" : L"Startup status: Unable to verify";
    }
}

static const wchar_t* StartupMessage(const AutostartInfo& info) {
    if (info.isPolicyManaged) return L"Your organization manages this setting. You can review it in Windows Settings under Apps > Startup.";
    switch (info.status) {
    case AUTOSTART_OTHER_PATH:
        return L"Enabling startup will replace the other copy of TaskbarMonitor that opens when you sign in.";
    case AUTOSTART_DISABLED_BY_SYSTEM:
        return L"Windows disabled TaskbarMonitor in Startup apps. Enable it again to see readings when you sign in.";
    case AUTOSTART_UNAVAILABLE:
        return L"TaskbarMonitor couldn\u2019t check your startup settings. Enable startup to try to repair the entry.";
    default:
        return L"Open TaskbarMonitor automatically when you sign in to see your readings on the taskbar.";
    }
}

static INT_PTR CALLBACK StartupDialog(HWND dialog, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_INITDIALOG) {
        const auto& info = *reinterpret_cast<const AutostartInfo*>(lp);
        ui::StyleDialog(dialog, info.isPolicyManaged ? IDCANCEL : IDOK);
        SetDlgItemTextW(dialog, IDC_DIALOG_BODY, StartupMessage(info));
        SetDlgItemTextW(dialog, IDC_DIALOG_NOTE, GetAutostartStatusText(info));
        if (info.isPolicyManaged) {
            EnableWindow(GetDlgItem(dialog, IDOK), FALSE);
            SetDlgItemTextW(dialog, IDCANCEL, L"Close");
            SetFocus(GetDlgItem(dialog, IDCANCEL));
            return FALSE;
        }
        return TRUE;
    }
    if (msg == WM_COMMAND && LOWORD(wp) == IDCANCEL) {
        EndDialog(dialog, IDCANCEL);
        return TRUE;
    }
    if (msg == WM_COMMAND && LOWORD(wp) == IDOK && IsWindowEnabled(GetDlgItem(dialog, IDOK))) {
        if (SetAutostart(true)) {
            EndDialog(dialog, IDOK);
        } else {
            AutostartInfo info = QueryAutostartStatus();
            SetDlgItemTextW(dialog, IDC_DIALOG_BODY, L"Windows couldn\u2019t enable startup. Check Apps > Startup in Windows Settings, then try again.");
            SetDlgItemTextW(dialog, IDC_DIALOG_NOTE, GetAutostartStatusText(info));
            EnableWindow(GetDlgItem(dialog, IDOK), !info.isPolicyManaged);
            SetFocus(GetDlgItem(dialog, info.isPolicyManaged ? IDCANCEL : IDOK));
        }
        return TRUE;
    }
    return FALSE;
}

bool ShowAutostartDialog(HINSTANCE instance, HWND owner, const AutostartInfo& info) {
    return DialogBoxParamW(instance, MAKEINTRESOURCEW(IDD_STARTUP), owner, StartupDialog,
                           reinterpret_cast<LPARAM>(&info)) == IDOK;
}
