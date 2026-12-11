/*
 * xntsrvbwiz - the Bridge Service Setup Wizard.
 *
 * A Windows wizard (Back, Next, Finish) that sets up the XNTsrv bridge
 * services: the Session service, the WSL and TCP routes, and each route's
 * sound and encryption.  It starts from the current settings, and applies
 * the new ones at Finish by running xntsrv-register elevated, with
 * --enable, --disable and --set.
 *
 * It runs as the logged-in user, not elevated: the user's own things (their
 * key folder; later, their WSL distributions) are theirs, not those of the
 * administrator whose permission UAC asks for.  Only xntsrv-register runs
 * elevated.  Programs it starts are named by their full path in the folder
 * it is in, never looked up on PATH.
 *
 *   xntsrvbwiz              the wizard
 *   xntsrvbwiz --self-test  build every page and close again (for CI)
 *
 * SPDX-License-Identifier: MIT
 */
#include "../common/xntsrv-common.h"
#include "resource.h"

#include <commctrl.h>
/* The Aero wizard style (Vista and later); MinGW's headers lack it. */
#ifndef PSH_AEROWIZARD
#define PSH_AEROWIZARD 0x00004000
#endif
#include <shellapi.h>
#include <shlobj.h>

#include <string>
#include <vector>

using std::wstring;

/* The settings the wizard edits. */
struct Config {
    bool session = true;
    bool wsl = true;
    bool tcp = false;
    bool wslAudio = true;
    bool tcpAudio = false;
    int wslEncryption = 2;
    int tcpEncryption = 2;
};

static Config g_config;
static HINSTANCE g_instance;

static wstring Text(UINT id)
{
    const wchar_t *p = NULL;
    int n = LoadStringW(g_instance, id, (LPWSTR)&p, 0);
    return n > 0 ? wstring(p, (size_t)n) : wstring();
}

static wstring Format(UINT id, const wstring &a, const wstring &b = wstring())
{
    wstring pattern = Text(id), out;
    bool first = true;
    for (size_t i = 0; i < pattern.size(); i++) {
        if (pattern[i] == L'%' && i + 1 < pattern.size() && (pattern[i + 1] == L's' || pattern[i + 1] == L'u')) {
            out += first ? a : b;
            first = false;
            i++;
        } else {
            out += pattern[i];
        }
    }
    return out;
}

/* ---- the current settings ---------------------------------------------- */

static DWORD ReadDword(const wchar_t *key, const wchar_t *name, DWORD fallback)
{
    DWORD value = 0, size = sizeof value;
    if (RegGetValueW(HKEY_LOCAL_MACHINE, key, name, RRF_RT_REG_DWORD | RRF_SUBKEY_WOW6464KEY, NULL, &value, &size) !=
        ERROR_SUCCESS)
        return fallback;
    return value;
}

/* True if the service starts with Windows; `fallback` if it is not installed. */
static bool ServiceEnabled(SC_HANDLE scm, const wchar_t *name, bool fallback)
{
    SC_HANDLE svc = scm ? OpenServiceW(scm, name, SERVICE_QUERY_CONFIG) : NULL;
    if (!svc)
        return fallback;
    BYTE buf[8192];
    DWORD needed = 0;
    QUERY_SERVICE_CONFIGW *config = (QUERY_SERVICE_CONFIGW *)buf;
    bool enabled = QueryServiceConfigW(svc, config, sizeof buf, &needed) && config->dwStartType == SERVICE_AUTO_START;
    CloseServiceHandle(svc);
    return enabled;
}

static Config CurrentConfig()
{
    Config c;
    /* Services nobody has chosen for yet (a new interactive install leaves
     * them disabled for this wizard): offer the recommended ones. */
    if (ReadDword(xnt::kInstallKey, L"ServicesConfigured", 0) == 0)
        return c;
    SC_HANDLE scm = OpenSCManagerW(NULL, NULL, SC_MANAGER_CONNECT);
    c.session = ServiceEnabled(scm, L"XNTsrvSession", true);
    c.wsl = ServiceEnabled(scm, L"XNTsrvWSL", true);
    c.tcp = ServiceEnabled(scm, L"XNTsrvTCP", false);
    if (scm)
        CloseServiceHandle(scm);
    c.wslAudio = ReadDword(xnt::kWslKey, L"Audio", 1) != 0;
    c.tcpAudio = ReadDword(xnt::kTcpKey, L"Audio", 0) != 0;
    c.wslEncryption = (int)ReadDword(xnt::kWslKey, L"Encryption", 2);
    c.tcpEncryption = (int)ReadDword(xnt::kTcpKey, L"Encryption", 2);
    if (c.wslEncryption > 2)
        c.wslEncryption = 2;
    if (c.tcpEncryption > 2)
        c.tcpEncryption = 2;
    return c;
}

/* ---- applying them ------------------------------------------------------ */

static wstring RegisterArguments(const Config &c)
{
    wstring enable, disable;
    auto add = [](wstring *list, const wchar_t *name) { *list += (list->empty() ? L"" : L",") + wstring(name); };
    add(c.session ? &enable : &disable, L"session");
    add(c.wsl ? &enable : &disable, L"wsl");
    add(c.tcp ? &enable : &disable, L"tcp");
    wstring args;
    if (!enable.empty())
        args += L" --enable=" + enable;
    if (!disable.empty())
        args += L" --disable=" + disable;
    /* A route's settings only when it is on; a route turned off keeps its own. */
    if (c.wsl)
        args += L" --set=wsl.audio=" + std::to_wstring(c.wslAudio ? 1 : 0) + L" --set=wsl.encryption=" +
                std::to_wstring(c.wslEncryption);
    if (c.tcp)
        args += L" --set=tcp.audio=" + std::to_wstring(c.tcpAudio ? 1 : 0) + L" --set=tcp.encryption=" +
                std::to_wstring(c.tcpEncryption);
    return args.empty() ? args : args.substr(1);
}

/* Run xntsrv-register elevated; true if it applied everything.  Says why
 * not, and returns false, otherwise. */
static bool Apply(HWND owner, const Config &c)
{
    wstring exe = xnt::ProgramDir() + L"\\xntsrv-register.exe";
    wstring title = Text(IDS_TITLE);
    if (GetFileAttributesW(exe.c_str()) == INVALID_FILE_ATTRIBUTES) {
        MessageBoxW(owner, Format(IDS_NO_REGISTER, xnt::ProgramDir()).c_str(), title.c_str(), MB_OK | MB_ICONERROR);
        return false;
    }
    wstring args = RegisterArguments(c);
    SHELLEXECUTEINFOW info = {};
    info.cbSize = sizeof info;
    info.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_NOASYNC;
    info.hwnd = owner;
    info.lpVerb = L"runas";
    info.lpFile = exe.c_str();
    info.lpParameters = args.c_str();
    info.nShow = SW_HIDE;
    if (!ShellExecuteExW(&info) || !info.hProcess) {
        if (GetLastError() == ERROR_CANCELLED)
            MessageBoxW(owner, Text(IDS_CANCELLED).c_str(), title.c_str(), MB_OK | MB_ICONWARNING);
        else
            MessageBoxW(owner, Format(IDS_FAILED, std::to_wstring(GetLastError()), L"\"" + exe + L"\" " + args).c_str(),
                        title.c_str(), MB_OK | MB_ICONERROR);
        return false;
    }
    /* Keep the window painted while it runs (a few seconds: services start). */
    DWORD code = 1;
    while (MsgWaitForMultipleObjects(1, &info.hProcess, FALSE, INFINITE, QS_ALLINPUT) == WAIT_OBJECT_0 + 1) {
        MSG msg;
        while (PeekMessageW(&msg, NULL, 0, 0, PM_REMOVE)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }
    GetExitCodeProcess(info.hProcess, &code);
    CloseHandle(info.hProcess);
    if (code != 0) {
        MessageBoxW(owner, Format(IDS_FAILED, std::to_wstring(code), L"\"" + exe + L"\" " + args).c_str(),
                    title.c_str(), MB_OK | MB_ICONERROR);
        return false;
    }
    wstring done = Text(IDS_DONE);
    if (c.tcp)
        done += Text(IDS_DONE_TCP);
    MessageBoxW(owner, done.c_str(), title.c_str(), MB_OK | MB_ICONINFORMATION);
    return true;
}

/* ---- pages -------------------------------------------------------------- */

static void SetCheck(HWND page, int id, bool on) { CheckDlgButton(page, id, on ? BST_CHECKED : BST_UNCHECKED); }
static bool GetCheck(HWND page, int id) { return IsDlgButtonChecked(page, id) == BST_CHECKED; }

/* The three encryption buttons: `first` is "encrypted only" (2). */
static void SetEncryption(HWND page, int first, int value) { CheckRadioButton(page, first, first + 2, first + (2 - value)); }
static int GetEncryption(HWND page, int first)
{
    for (int i = 0; i < 3; i++)
        if (GetCheck(page, first + i))
            return 2 - i;
    return 2;
}

/* Tell the wizard which page comes next (or before). */
static INT_PTR GoTo(HWND page, int id)
{
    SetWindowLongPtrW(page, DWLP_MSGRESULT, id);
    return TRUE;
}

static int NextAfterRoutes(const Config &c) { return c.wsl ? IDD_WSL : c.tcp ? IDD_TCP : IDD_SUMMARY; }

/* The summary page's text. */
static wstring Summary(const Config &c)
{
    auto route = [](bool on, bool audio, int encryption) {
        if (!on)
            return Text(IDS_OFF);
        return Text(IDS_ON) + L", " + Text(audio ? IDS_SUM_SOUND : IDS_SUM_NOSOUND) + L", " +
               Text(encryption == 2 ? IDS_ENC2 : encryption == 1 ? IDS_ENC1 : IDS_ENC0);
    };
    wstring s = Format(IDS_SUM_SESSION, Text(c.session ? IDS_ON : IDS_OFF)) + L"\r\n";
    s += Format(IDS_SUM_WSL, route(c.wsl, c.wslAudio, c.wslEncryption)) + L"\r\n";
    s += Format(IDS_SUM_TCP, route(c.tcp, c.tcpAudio, c.tcpEncryption)) + L"\r\n";
    if (!c.wsl && !c.tcp)
        s += L"\r\n" + Text(IDS_NOTHING) + L"\r\n";
    s += L"\r\n" + Text(IDS_SUM_APPLY);
    return s;
}

static void OpenUrl(HWND owner, const wstring &url) { ShellExecuteW(owner, L"open", url.c_str(), NULL, NULL, SW_SHOWNORMAL); }

static INT_PTR CALLBACK PageProc(HWND page, UINT msg, WPARAM wParam, LPARAM lParam)
{
    if (msg == WM_INITDIALOG) {
        /* Which page this is: the dialog template's ID, kept by the page. */
        int id = (int)((PROPSHEETPAGEW *)lParam)->lParam;
        SetWindowLongPtrW(page, GWLP_USERDATA, id);
        return TRUE;
    }
    int id = (int)GetWindowLongPtrW(page, GWLP_USERDATA);
    Config &c = g_config;

    if (msg == WM_COMMAND && LOWORD(wParam) == IDC_TCP_FOLDER) {
        PWSTR base = NULL;
        if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, NULL, &base))) {
            wstring folder = wstring(base) + L"\\" + xnt::kUserDataDir;
            ShellExecuteW(page, L"open", folder.c_str(), NULL, NULL, SW_SHOWNORMAL);
        }
        CoTaskMemFree(base);
        return TRUE;
    }
    if (msg != WM_NOTIFY)
        return FALSE;

    NMHDR *hdr = (NMHDR *)lParam;
    if ((hdr->code == NM_CLICK || hdr->code == NM_RETURN) && hdr->idFrom == IDC_TCP_LINK) {
        OpenUrl(page, L"https://github.com/dimmskii/xntsrv/blob/master/docs/" + Text(IDS_DOCS_LANGUAGE) +
                          L"/setup/02-setup-tcp.md");
        return TRUE;
    }

    HWND sheet = GetParent(page);
    switch (hdr->code) {
    case PSN_SETACTIVE:
        switch (id) {
        case IDD_SESSION:
            SetCheck(page, IDC_SESSION, c.session);
            break;
        case IDD_ROUTES:
            SetCheck(page, IDC_ROUTE_WSL, c.wsl);
            SetCheck(page, IDC_ROUTE_TCP, c.tcp);
            break;
        case IDD_WSL:
            SetCheck(page, IDC_WSL_AUDIO, c.wslAudio);
            SetEncryption(page, IDC_WSL_ENC2, c.wslEncryption);
            break;
        case IDD_TCP:
            SetCheck(page, IDC_TCP_AUDIO, c.tcpAudio);
            SetEncryption(page, IDC_TCP_ENC2, c.tcpEncryption);
            break;
        case IDD_SUMMARY:
            SetDlgItemTextW(page, IDC_SUMMARY_TEXT, Summary(c).c_str());
            break;
        }
        PropSheet_SetWizButtons(sheet, id == IDD_INTRO ? PSWIZB_NEXT
                                       : id == IDD_SUMMARY ? (PSWIZB_BACK | PSWIZB_FINISH)
                                                           : (PSWIZB_BACK | PSWIZB_NEXT));
        return TRUE;

    case PSN_KILLACTIVE:
        /* Keep what the page says, whichever way the user leaves it. */
        switch (id) {
        case IDD_SESSION:
            c.session = GetCheck(page, IDC_SESSION);
            break;
        case IDD_ROUTES:
            c.wsl = GetCheck(page, IDC_ROUTE_WSL);
            c.tcp = GetCheck(page, IDC_ROUTE_TCP);
            break;
        case IDD_WSL:
            c.wslAudio = GetCheck(page, IDC_WSL_AUDIO);
            c.wslEncryption = GetEncryption(page, IDC_WSL_ENC2);
            break;
        case IDD_TCP:
            c.tcpAudio = GetCheck(page, IDC_TCP_AUDIO);
            c.tcpEncryption = GetEncryption(page, IDC_TCP_ENC2);
            break;
        }
        SetWindowLongPtrW(page, DWLP_MSGRESULT, FALSE);
        return TRUE;

    case PSN_WIZNEXT:
        /* PSN_KILLACTIVE comes first, so the settings are current. */
        if (id == IDD_ROUTES)
            return GoTo(page, NextAfterRoutes(c));
        if (id == IDD_WSL)
            return GoTo(page, c.tcp ? IDD_TCP : IDD_SUMMARY);
        return FALSE;

    case PSN_WIZBACK:
        if (id == IDD_SUMMARY)
            return GoTo(page, c.tcp ? IDD_TCP : c.wsl ? IDD_WSL : IDD_ROUTES);
        if (id == IDD_TCP)
            return GoTo(page, c.wsl ? IDD_WSL : IDD_ROUTES);
        return FALSE;

    case PSN_WIZFINISH:
        /* Stay on the page if it did not work, so the user can try again. */
        SetWindowLongPtrW(page, DWLP_MSGRESULT, Apply(sheet, c) ? FALSE : TRUE);
        return TRUE;
    }
    return FALSE;
}

/* --self-test: once the wizard is up, show every page, then cancel. */
static bool g_selfTest;
static int g_selfTestPages;
static bool g_selfTestOk;
static HWND g_sheet;

static void CALLBACK SelfTestTimer(HWND, UINT, UINT_PTR timer, DWORD)
{
    KillTimer(NULL, timer);
    g_selfTestOk = true;
    for (int i = 0; g_selfTestOk && i < g_selfTestPages; i++)
        g_selfTestOk = PropSheet_SetCurSel(g_sheet, NULL, i) != FALSE && PropSheet_GetCurrentPageHwnd(g_sheet) != NULL;
    PropSheet_PressButton(g_sheet, PSBTN_CANCEL);
}

static int CALLBACK SheetCallback(HWND sheet, UINT msg, LPARAM)
{
    if (msg == PSCB_INITIALIZED) {
        g_sheet = sheet;
        if (g_selfTest)
            SetTimer(NULL, 0, 200, SelfTestTimer);
    }
    return 0;
}

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int)
{
    g_instance = instance;
    int argc = 0;
    wchar_t **argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    g_selfTest = argc > 1 && lstrcmpW(argv[1], L"--self-test") == 0;
    LocalFree(argv);

    INITCOMMONCONTROLSEX icc = { sizeof icc, ICC_LINK_CLASS | ICC_STANDARD_CLASSES };
    InitCommonControlsEx(&icc);
    CoInitializeEx(NULL, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);

    g_config = CurrentConfig();

    static const int pages[] = { IDD_INTRO, IDD_SESSION, IDD_ROUTES, IDD_WSL, IDD_TCP, IDD_SUMMARY };
    static const int heads[] = { IDS_HEAD_INTRO, IDS_HEAD_SESSION, IDS_HEAD_ROUTES,
                                 IDS_HEAD_WSL,   IDS_HEAD_TCP,     IDS_HEAD_SUMMARY };
    std::vector<HPROPSHEETPAGE> handles;
    for (size_t i = 0; i < ARRAYSIZE(pages); i++) {
        PROPSHEETPAGEW p = {};
        p.dwSize = sizeof p;
        p.dwFlags = PSP_DEFAULT | PSP_USEHEADERTITLE;
        p.hInstance = instance;
        p.pszTemplate = MAKEINTRESOURCEW(pages[i]);
        p.pfnDlgProc = PageProc;
        p.pszHeaderTitle = MAKEINTRESOURCEW(heads[i]);
        p.lParam = pages[i];
        HPROPSHEETPAGE h = CreatePropertySheetPageW(&p);
        if (!h)
            return 1;
        handles.push_back(h);
    }

    /* XNTsrv's icon, from the server beside this program. */
    wstring server = xnt::ProgramDir() + L"\\xntsrv-server.exe";
    HICON icon = ExtractIconW(instance, server.c_str(), 0);
    wstring title = Text(IDS_TITLE);

    PROPSHEETHEADERW h = {};
    h.dwSize = sizeof h;
    h.dwFlags = PSH_WIZARD | PSH_AEROWIZARD | PSH_USECALLBACK | (icon && icon != (HICON)1 ? PSH_USEHICON : 0);
    h.pfnCallback = SheetCallback;
    h.hInstance = instance;
    h.hIcon = icon;
    h.pszCaption = title.c_str();
    h.nPages = (UINT)handles.size();
    h.phpage = handles.data();

    g_selfTestPages = (int)ARRAYSIZE(pages);
    PropertySheetW(&h);
    if (icon && icon != (HICON)1)
        DestroyIcon(icon);
    return g_selfTest && !g_selfTestOk ? 1 : 0;
}
