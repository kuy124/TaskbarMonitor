#include "License.h"
#include "Resource.h"
#include "Config.h"
#include "WindowsUI.h"
#include <string>

bool IsLicenseAccepted() {
    HKEY hKey;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, CONFIG_REGISTRY_KEY, 0, KEY_READ, &hKey) == ERROR_SUCCESS) {
        DWORD val = 0, size = sizeof(DWORD);
        LONG res = RegQueryValueExW(hKey, LICENSE_REGISTRY_KEY, NULL, NULL, (LPBYTE)&val, &size);
        RegCloseKey(hKey);
        return (res == ERROR_SUCCESS && val != 0);
    }
    return false;
}

void SetLicenseAccepted(bool accepted) {
    HKEY hKey;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, CONFIG_REGISTRY_KEY, 0, NULL, 0, KEY_WRITE, NULL, &hKey, NULL) == ERROR_SUCCESS) {
        DWORD val = accepted ? 1 : 0;
        RegSetValueExW(hKey, LICENSE_REGISTRY_KEY, 0, REG_DWORD, (const BYTE*)&val, sizeof(DWORD));
        RegCloseKey(hKey);
    }
}

static const wchar_t* kLicenseText =
    L"TaskbarMonitor \x2014 Release Edition " APP_VERSION_TEXT L"\r\n\r\n"
    L"By running, installing, or using TaskbarMonitor you agree to the terms of "
    L"this license.\r\n\r\n"
    L"MIT LICENSE\r\n\r\n"
    L"Copyright (c) 2026 TaskbarMonitor Project\r\n\r\n"
    L"Permission is hereby granted, free of charge, to any person obtaining a copy "
    L"of this software and associated documentation files (the \"Software\"), to "
    L"deal in the Software without restriction, including without limitation the "
    L"rights to use, copy, modify, merge, publish, distribute, sublicense, and/or "
    L"sell copies of the Software, and to permit persons to whom the Software is "
    L"furnished to do so, subject to the following conditions:\r\n\r\n"
    L"The above copyright notice and this permission notice shall be included in "
    L"all copies or substantial portions of the Software.\r\n\r\n"
    L"THE SOFTWARE IS PROVIDED \"AS IS\", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR "
    L"IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, "
    L"FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE "
    L"AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER "
    L"LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, "
    L"OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN "
    L"THE SOFTWARE.\r\n\r\n"
    L"NOTICE\r\n\r\n"
    L"TaskbarMonitor is provided free of charge. It collects no personal data. "
    L"If enabled, local sensors are read from 127.0.0.1. Configuration is in the "
    L"Windows registry under HKCU\\Software\\TaskbarMonitor.\r\n\r\n"
    L"Windows may prompt you with an \"Unknown Publisher\" warning when you first "
    L"launch this unsigned build. That is a SmartScreen notice for executables that "
    L"have not been code-signed by a commercial certificate authority. TaskbarMonitor "
    L"is safe to run; choose \"More info\" and then \"Run anyway\" once.";

static std::wstring LicenseText() {
    std::wstring license(kLicenseText);
    HMODULE module = GetModuleHandleW(NULL);
    HRSRC notices = FindResourceW(module, MAKEINTRESOURCEW(2510), RT_RCDATA);
    if (notices) {
        const char* bytes = static_cast<const char*>(LockResource(LoadResource(module, notices)));
        int length = static_cast<int>(SizeofResource(module, notices));
        int count = bytes ? MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, bytes, length, NULL, 0) : 0;
        if (count > 0) {
            std::wstring text(count, L'\0');
            MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, bytes, length, text.data(), count);
            license += L"\r\n\r\nBUNDLED COMPONENTS AND SOURCE AVAILABILITY\r\n";
            // The Win32 multiline edit needs CRLF, including for LF-only notices.
            for (wchar_t ch : text) {
                if (ch == L'\n' && license.back() != L'\r') license += L'\r';
                license += ch;
            }
        }
    }
    return license;
}

static INT_PTR CALLBACK LicenseDialog(HWND dialog, UINT msg, WPARAM wp, LPARAM) {
    if (msg == WM_INITDIALOG) {
        ui::StyleDialog(dialog, IDOK);
        // The bundled notices exceed the window name length allowed at creation.
        HWND text = GetDlgItem(dialog, IDC_LIC_TEXT);
        SendMessageW(text, EM_SETLIMITTEXT, 0, 0);
        if (!SetWindowTextW(text, LicenseText().c_str())) {
            MessageBoxW(dialog, L"The license agreement could not be displayed.", L"TaskbarMonitor", MB_ICONERROR);
            EndDialog(dialog, IDCANCEL);
            return TRUE;
        }
        SetFocus(GetDlgItem(dialog, IDOK));
        return FALSE;
    }
    if (msg == WM_COMMAND && (LOWORD(wp) == IDOK || LOWORD(wp) == IDCANCEL)) {
        EndDialog(dialog, LOWORD(wp));
        return TRUE;
    }
    return FALSE;
}

bool ShowLicenseDialog(HINSTANCE instance) {
    if (IsLicenseAccepted()) return true;
    if (DialogBoxW(instance, MAKEINTRESOURCEW(IDD_LICENSE), NULL, LicenseDialog) != IDOK) return false;
    SetLicenseAccepted(true);
    return true;
}
