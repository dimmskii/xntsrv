/*
 * xntsrvbwiz - the Bridge Service Setup Wizard.
 *
 * A Windows wizard (Back, Next, Finish) that sets up the XNTsrv bridge
 * services: the Session service, the WSL and TCP routes, each route's sound
 * and encryption, and the bridge in the user's WSL distributions.  It starts
 * from the current settings.  After the summary, its last page applies them:
 * xntsrv-register, elevated, with --enable, --disable and --set; the user's
 * default distribution, in HKCU; then, if chosen, the bridge installed or
 * updated in each ticked distribution, with the install script that comes
 * with the Windows install, run as root through wsl.exe (no sudo prompt).
 *
 * It runs as the logged-in user, not elevated: the user's own things (their
 * key folder, their WSL distributions) are theirs, not those of the
 * administrator whose permission UAC asks for.  Only xntsrv-register runs
 * elevated.  Programs it starts are named by their full path, never looked
 * up on PATH.
 *
 *   xntsrvbwiz              the wizard
 *   xntsrvbwiz --self-test  build every page and close again (for CI)
 *
 * SPDX-License-Identifier: MIT
 */
#include "../common/xntsrv-common.h"
#include "resource.h"
#include "wsl-list.h"

#include <commctrl.h>
/* The Aero wizard style (Vista and later); MinGW's headers lack it. */
#ifndef PSH_AEROWIZARD
#define PSH_AEROWIZARD 0x00004000
#endif
#include <shellapi.h>
#include <shlobj.h>

/* "Apply" on the summary page's Next button: a Vista message the Windows SDK
 * declares and MinGW's headers do not; without it the button says Next. */
#ifdef PropSheet_SetButtonText
#define XNT_SET_NEXT_TEXT(sheet, text) PropSheet_SetButtonText(sheet, PSWIZB_NEXT, text)
#else
#define XNT_SET_NEXT_TEXT(sheet, text) ((void)(sheet), (void)(text))
#endif

#include <string>
#include <vector>

using std::wstring;

/* The user's default distribution for XNTsrv, under HKCU: empty means WSL's
 * own default.  The wizard ticks it for the bridge; more may use it later. */
const wchar_t kUserWslKey[] = L"SOFTWARE\\XNTsrv\\WSL";
const wchar_t kUserWslDistribution[] = L"Distribution";

/* Messages from the worker that applies the settings to the last page. */
const UINT WM_APP_LOG = WM_APP + 1;  /* lParam: a wstring *, to show and delete */
const UINT WM_APP_DONE = WM_APP + 2; /* wParam: 1 if everything worked */

struct Distribution {
    xnt::WslDistribution wsl;
    bool ticked = false;
};

/* The settings the wizard edits. */
struct Config {
    bool session = true;
    bool wsl = true;
    bool tcp = false;
    bool wslAudio = true;
    bool tcpAudio = false;
    int wslEncryption = 2;
    int tcpEncryption = 2;
    std::vector<Distribution> distributions;
    bool wslListed = false;      /* wsl.exe answered */
    wstring defaultDistribution; /* empty: WSL's default */
    bool installBridge = true;
};

static Config g_config;
static HINSTANCE g_instance;
static HWND g_applyPage;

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

static wstring SystemProgram(const wchar_t *name)
{
    wchar_t dir[MAX_PATH];
    UINT n = GetSystemDirectoryW(dir, MAX_PATH);
    return (n > 0 && n < MAX_PATH ? wstring(dir) : wstring(L"C:\\Windows\\System32")) + L"\\" + name;
}

/* ---- running programs and reading what they say ------------------------ */

/* Run `command` hidden, as this user, and collect what it writes; *exitCode
 * gets its exit code.  `onLine` (if given) is called with each line as it
 * arrives, decoded as UTF-8.  False if it could not be started. */
template <typename OnLine>
static bool RunCaptured(const wstring &exe, wstring command, std::string *output, DWORD *exitCode, OnLine onLine)
{
    SECURITY_ATTRIBUTES sa = { sizeof sa, NULL, TRUE };
    HANDLE readEnd = NULL, writeEnd = NULL;
    if (!CreatePipe(&readEnd, &writeEnd, &sa, 0))
        return false;
    SetHandleInformation(readEnd, HANDLE_FLAG_INHERIT, 0);
    STARTUPINFOW si = {};
    si.cb = sizeof si;
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdOutput = writeEnd;
    si.hStdError = writeEnd;
    si.hStdInput = NULL;
    PROCESS_INFORMATION pi = {};
    BOOL started = CreateProcessW(exe.c_str(), &command[0], NULL, NULL, TRUE, CREATE_NO_WINDOW, NULL, NULL, &si, &pi);
    CloseHandle(writeEnd);
    if (!started) {
        CloseHandle(readEnd);
        return false;
    }
    char buf[4096];
    DWORD n = 0;
    std::string pending;
    while (ReadFile(readEnd, buf, sizeof buf, &n, NULL) && n > 0) {
        output->append(buf, n);
        pending.append(buf, n);
        size_t eol;
        while ((eol = pending.find('\n')) != std::string::npos) {
            std::string line = pending.substr(0, eol);
            pending.erase(0, eol + 1);
            if (!line.empty() && line.back() == '\r')
                line.pop_back();
            onLine(line);
        }
    }
    if (!pending.empty())
        onLine(pending);
    CloseHandle(readEnd);
    WaitForSingleObject(pi.hProcess, INFINITE);
    GetExitCodeProcess(pi.hProcess, exitCode);
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    return true;
}

static wstring FromUtf8(const std::string &s)
{
    if (s.empty())
        return wstring();
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), NULL, 0);
    wstring w((size_t)(n > 0 ? n : 0), L'\0');
    if (n > 0)
        MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), &w[0], n);
    return w;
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

static wstring ReadUserString(const wchar_t *key, const wchar_t *name)
{
    wchar_t buf[256];
    DWORD size = sizeof buf;
    if (RegGetValueW(HKEY_CURRENT_USER, key, name, RRF_RT_REG_SZ, NULL, buf, &size) != ERROR_SUCCESS)
        return wstring();
    return buf;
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

/* The user's WSL distributions, from wsl.exe; the chosen default (or WSL's,
 * for "automatic") is ticked when it is WSL 2. */
static void ListDistributions(Config *c)
{
    std::string out;
    DWORD code = 1;
    c->wslListed = RunCaptured(SystemProgram(L"wsl.exe"), L"wsl.exe --list --verbose", &out, &code,
                               [](const std::string &) {}) &&
                   code == 0;
    c->distributions.clear();
    if (!c->wslListed)
        return;
    for (const xnt::WslDistribution &d : xnt::ParseWslListVerbose(xnt::DecodeWslOutput(out))) {
        Distribution item;
        item.wsl = d;
        bool chosen = c->defaultDistribution.empty() ? d.isDefault
                                                      : lstrcmpiW(d.name.c_str(), c->defaultDistribution.c_str()) == 0;
        item.ticked = chosen && d.version == 2;
        c->distributions.push_back(item);
    }
}

static Config CurrentConfig()
{
    Config c;
    c.defaultDistribution = ReadUserString(kUserWslKey, kUserWslDistribution);
    ListDistributions(&c);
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

static void Log(const wstring &line) { PostMessageW(g_applyPage, WM_APP_LOG, 0, (LPARAM) new wstring(line)); }

/* Run xntsrv-register elevated; true if it applied everything. */
static bool ApplyServices(const Config &c)
{
    wstring exe = xnt::ProgramDir() + L"\\xntsrv-register.exe";
    if (GetFileAttributesW(exe.c_str()) == INVALID_FILE_ATTRIBUTES) {
        Log(Format(IDS_NO_REGISTER, xnt::ProgramDir()));
        return false;
    }
    Log(Text(IDS_APPLY_SERVICES));
    wstring args = RegisterArguments(c);
    SHELLEXECUTEINFOW info = {};
    info.cbSize = sizeof info;
    info.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_NOASYNC;
    info.hwnd = GetParent(g_applyPage);
    info.lpVerb = L"runas";
    info.lpFile = exe.c_str();
    info.lpParameters = args.c_str();
    info.nShow = SW_HIDE;
    if (!ShellExecuteExW(&info) || !info.hProcess) {
        Log(GetLastError() == ERROR_CANCELLED ? Text(IDS_CANCELLED)
                                              : Format(IDS_FAILED, std::to_wstring(GetLastError()), L"\"" + exe + L"\" " + args));
        return false;
    }
    WaitForSingleObject(info.hProcess, INFINITE);
    DWORD code = 1;
    GetExitCodeProcess(info.hProcess, &code);
    CloseHandle(info.hProcess);
    if (code != 0) {
        Log(Format(IDS_FAILED, std::to_wstring(code), L"\"" + exe + L"\" " + args));
        return false;
    }
    Log(L"    " + Text(IDS_APPLY_OK));
    return true;
}

/* Why a bridge install failed, from what the script and wsl.exe said. */
static wstring InstallProblem(const std::string &output)
{
    auto has = [&](const char *s) { return output.find(s) != std::string::npos; };
    if (has("Could not resolve") || has("Temporary failure resolving") || has("Failed to fetch") ||
        has("Network is unreachable") || has("Could not connect") || has("Connection timed out"))
        return Text(IDS_PROBLEM_NETWORK);
    if (has("WSL 1 is not supported"))
        return Text(IDS_PROBLEM_WSL1);
    if (has("WSLg is active"))
        return Text(IDS_PROBLEM_WSLG);
    /* Otherwise its last line, which says why. */
    std::string last, line;
    for (char ch : output + "\n") {
        if (ch == '\n') {
            if (line.find_first_not_of(" \r\t") != std::string::npos)
                last = line;
            line.clear();
        } else {
            line += ch;
        }
    }
    while (!last.empty() && last.back() == '\r')
        last.pop_back();
    return FromUtf8(last);
}

/* Install or update the bridge in one distribution, with the install
 * script beside the Windows install's own bridge, run as root. */
static bool InstallBridge(const wstring &name)
{
    Log(Format(IDS_APPLY_BRIDGE, name));
    wstring guest = xnt::ProgramDir() + L"\\guest";
    if (GetFileAttributesW((guest + L"\\xntsrv-install.sh").c_str()) == INVALID_FILE_ATTRIBUTES) {
        Log(L"    " + Text(IDS_PROBLEM_NOSCRIPT));
        return false;
    }
    /* bash -c 'exec bash "$(wslpath -u "$1")/xntsrv-install.sh"' xntsrv <guest folder> */
    wstring command = L"wsl.exe -d " + name +
                      L" -u root --exec bash -c \"exec bash \\\"$(wslpath -u \\\"$1\\\")/xntsrv-install.sh\\\" </dev/null\" xntsrv \"" +
                      guest + L"\"";
    std::string out;
    DWORD code = 1;
    bool ran = RunCaptured(SystemProgram(L"wsl.exe"), command, &out, &code, [](const std::string &line) {
        /* The script's own lines say what it does; package managers' are noise. */
        if (line.rfind("xntsrv-install:", 0) == 0)
            Log(L"    " + FromUtf8(line.substr(16)));
    });
    if (!ran) {
        Log(L"    " + Text(IDS_PROBLEM_NOWSL));
        return false;
    }
    if (code != 0) {
        Log(L"    " + Format(IDS_APPLY_BRIDGE_FAILED, InstallProblem(out)));
        return false;
    }
    Log(L"    " + Text(IDS_APPLY_OK));
    return true;
}

static DWORD WINAPI ApplyThread(LPVOID)
{
    CoInitializeEx(NULL, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    const Config &c = g_config;
    bool ok = ApplyServices(c);
    if (ok) {
        HKEY key;
        if (RegCreateKeyExW(HKEY_CURRENT_USER, kUserWslKey, 0, NULL, 0, KEY_SET_VALUE, NULL, &key, NULL) ==
            ERROR_SUCCESS) {
            RegSetValueExW(key, kUserWslDistribution, 0, REG_SZ, (const BYTE *)c.defaultDistribution.c_str(),
                           (DWORD)((c.defaultDistribution.size() + 1) * sizeof(wchar_t)));
            RegCloseKey(key);
        }
        if (c.wsl && c.installBridge)
            for (const Distribution &d : c.distributions)
                if (d.ticked)
                    ok = InstallBridge(d.wsl.name) && ok;
    }
    if (ok && c.tcp)
        Log(L"\r\n" + Text(IDS_DONE_TCP));
    Log(L"\r\n" + Text(ok ? IDS_DONE : IDS_DONE_PROBLEMS));
    PostMessageW(g_applyPage, WM_APP_DONE, ok ? 1 : 0, 0);
    CoUninitialize();
    return 0;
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

/* ---- the summary ------------------------------------------------------- */

/* The summary page lists the settings the way Windows' own wizards sum up:
 * a bold heading per part, bulleted lines under it, and a warning (the stock
 * warning icon) where one is due.  Drawn by the page (an owner-drawn list). */
enum SummaryKind { kHeading, kBullet, kWarning };
struct SummaryLine {
    SummaryKind kind;
    wstring text;
};
static std::vector<SummaryLine> g_summary;
static HFONT g_boldFont;

static std::vector<SummaryLine> Summary(const Config &c)
{
    std::vector<SummaryLine> l;
    auto encryption = [](int e) { return Format(IDS_SB_ENCRYPTION, Text(e == 2 ? IDS_ENC2 : e == 1 ? IDS_ENC1 : IDS_ENC0)); };
    l.push_back({ kHeading, Text(IDS_SH_SESSION) });
    l.push_back({ kBullet, Text(c.session ? IDS_SB_SESSION_ON : IDS_SB_SESSION_OFF) });

    l.push_back({ kHeading, Text(IDS_SH_WSL) });
    if (!c.wsl) {
        l.push_back({ kBullet, Text(IDS_SB_OFF) });
    } else {
        l.push_back({ kBullet, Text(IDS_SB_ON_WSL) });
        l.push_back({ kBullet, Text(c.wslAudio ? IDS_SB_SOUND_ON : IDS_SB_SOUND_OFF) });
        l.push_back({ kBullet, encryption(c.wslEncryption) });
        wstring names;
        for (const Distribution &d : c.distributions)
            if (d.ticked)
                names += (names.empty() ? L"" : L", ") + d.wsl.name;
        l.push_back({ kBullet, !c.installBridge ? Text(IDS_SB_BRIDGE_LATER)
                               : names.empty()  ? Text(IDS_SB_BRIDGE_NONE)
                                                : Format(IDS_SB_BRIDGE, names) });
        l.push_back({ kBullet, Format(IDS_SB_DEFAULT, c.defaultDistribution.empty() ? Text(IDS_DISTRO_AUTOMATIC)
                                                                                   : c.defaultDistribution) });
        if (c.wslEncryption < 2)
            l.push_back({ kWarning, Text(IDS_SW_UNENCRYPTED) });
    }

    l.push_back({ kHeading, Text(IDS_SH_TCP) });
    if (!c.tcp) {
        l.push_back({ kBullet, Text(IDS_SB_OFF) });
    } else {
        l.push_back({ kBullet, Text(IDS_SB_ON_TCP) });
        l.push_back({ kBullet, Text(c.tcpAudio ? IDS_SB_SOUND_ON : IDS_SB_SOUND_OFF) });
        l.push_back({ kBullet, encryption(c.tcpEncryption) });
        if (c.tcpEncryption < 2)
            l.push_back({ kWarning, Text(IDS_SW_UNENCRYPTED) });
    }
    if (!c.wsl && !c.tcp)
        l.push_back({ kWarning, Text(IDS_NOTHING) });
    return l;
}

static void FillSummary(HWND page)
{
    HWND list = GetDlgItem(page, IDC_SUMMARY_LIST);
    g_summary = Summary(g_config);
    SendMessageW(list, LB_RESETCONTENT, 0, 0);
    for (size_t i = 0; i < g_summary.size(); i++)
        SendMessageW(list, LB_ADDSTRING, 0, (LPARAM)i);
}

static void MeasureSummary(HWND page, MEASUREITEMSTRUCT *m)
{
    HWND list = GetDlgItem(page, IDC_SUMMARY_LIST);
    HDC dc = GetDC(list);
    HGDIOBJ old = SelectObject(dc, (HFONT)SendMessageW(list, WM_GETFONT, 0, 0));
    TEXTMETRICW tm = {};
    GetTextMetricsW(dc, &tm);
    SelectObject(dc, old);
    ReleaseDC(list, dc);
    int line = tm.tmHeight + tm.tmExternalLeading;
    const SummaryLine &l = g_summary[m->itemData < g_summary.size() ? m->itemData : 0];
    /* Space above each heading but the first. */
    m->itemHeight = (UINT)(l.kind == kHeading ? line + (m->itemData ? line / 2 : 0) : line + line / 6);
}

static void DrawSummary(const DRAWITEMSTRUCT *d)
{
    if (d->itemID == (UINT)-1 || d->itemData >= g_summary.size())
        return;
    const SummaryLine &l = g_summary[d->itemData];
    HDC dc = d->hDC;
    RECT r = d->rcItem;
    FillRect(dc, &r, GetSysColorBrush(COLOR_WINDOW));
    SetBkMode(dc, TRANSPARENT);
    HFONT font = (HFONT)SendMessageW(d->hwndItem, WM_GETFONT, 0, 0);
    if (!g_boldFont) {
        LOGFONTW lf = {};
        GetObjectW(font, sizeof lf, &lf);
        lf.lfWeight = FW_BOLD;
        g_boldFont = CreateFontIndirectW(&lf);
    }
    HGDIOBJ old = SelectObject(dc, l.kind == kHeading ? g_boldFont : font);
    TEXTMETRICW tm = {};
    GetTextMetricsW(dc, &tm);
    int indent = tm.tmAveCharWidth * 2;
    RECT text = r;
    text.top = r.bottom - tm.tmHeight - (l.kind == kHeading ? 0 : tm.tmHeight / 12);
    if (l.kind == kHeading) {
        SetTextColor(dc, GetSysColor(COLOR_WINDOWTEXT));
    } else if (l.kind == kBullet) {
        /* A green round bullet, in the dialog font: smooth at any scale. */
        RECT bullet = text;
        bullet.left += indent;
        SetTextColor(dc, RGB(0x10, 0x8a, 0x2e));
        DrawTextW(dc, L"\x25CF", 1, &bullet, DT_LEFT | DT_SINGLELINE | DT_NOPREFIX);
        SIZE size = {};
        GetTextExtentPoint32W(dc, L"\x25CF", 1, &size);
        text.left = bullet.left + size.cx + tm.tmAveCharWidth;
        SetTextColor(dc, GetSysColor(COLOR_WINDOWTEXT));
    } else {
        int side = GetSystemMetrics(SM_CXSMICON);
        SHSTOCKICONINFO info = {};
        info.cbSize = sizeof info;
        if (SUCCEEDED(SHGetStockIconInfo(SIID_WARNING, SHGSI_ICON | SHGSI_SMALLICON, &info))) {
            DrawIconEx(dc, r.left + indent, text.top + (tm.tmHeight - side) / 2, info.hIcon, side, side, 0, NULL, DI_NORMAL);
            DestroyIcon(info.hIcon);
        }
        text.left = r.left + indent + side + tm.tmAveCharWidth;
        SetTextColor(dc, GetSysColor(COLOR_WINDOWTEXT));
    }
    DrawTextW(dc, l.text.c_str(), (int)l.text.size(), &text, DT_LEFT | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
    SelectObject(dc, old);
}

static void ReadDistributions(HWND page);

/* ---- the encryption warning -------------------------------------------- */

/* On the WSL and TCP pages, the stock warning icon and a line at the foot of
 * the page, centred, while a choice that accepts unencrypted connections is
 * selected.  (The Aero wizard's bottom strip, with Next and Cancel, is one
 * DirectUI surface of its own; nothing can be placed in it.) */
static void PlaceWarning(HWND page, int iconId, int textId)
{
    HWND icon = GetDlgItem(page, iconId), text = GetDlgItem(page, textId);
    SHSTOCKICONINFO info = {};
    info.cbSize = sizeof info;
    if (SUCCEEDED(SHGetStockIconInfo(SIID_WARNING, SHGSI_ICON | SHGSI_SMALLICON, &info)))
        SendMessageW(icon, STM_SETICON, (WPARAM)info.hIcon, 0);
    wchar_t line[256];
    GetWindowTextW(text, line, ARRAYSIZE(line));
    HDC dc = GetDC(text);
    HGDIOBJ old = SelectObject(dc, (HFONT)SendMessageW(text, WM_GETFONT, 0, 0));
    SIZE size = {};
    GetTextExtentPoint32W(dc, line, lstrlenW(line), &size);
    SelectObject(dc, old);
    ReleaseDC(text, dc);
    RECT pageRect, iconRect;
    GetClientRect(page, &pageRect);
    GetWindowRect(icon, &iconRect);
    MapWindowPoints(NULL, page, (POINT *)&iconRect, 2);
    int side = GetSystemMetrics(SM_CXSMICON), gap = side / 2, width = side + gap + size.cx;
    int left = (pageRect.right - width) / 2, middle = (iconRect.top + iconRect.bottom) / 2;
    SetWindowPos(icon, NULL, left, middle - side / 2, side, side, SWP_NOZORDER | SWP_NOACTIVATE);
    SetWindowPos(text, NULL, left + side + gap, middle - size.cy / 2, size.cx + 2, size.cy, SWP_NOZORDER | SWP_NOACTIVATE);
}

static void UpdateWarning(HWND page, int id)
{
    int first = id == IDD_WSL ? IDC_WSL_ENC2 : id == IDD_TCP ? IDC_TCP_ENC2 : 0;
    if (!first)
        return;
    int show = GetEncryption(page, first) < 2 ? SW_SHOWNA : SW_HIDE;
    ShowWindow(GetDlgItem(page, id == IDD_WSL ? IDC_WSL_WARNICON : IDC_TCP_WARNICON), show);
    ShowWindow(GetDlgItem(page, id == IDD_WSL ? IDC_WSL_WARNTEXT : IDC_TCP_WARNTEXT), show);
}

/* Keep what a page says in g_config.  Called when Next or Back is pressed,
 * which the wizard reports before the page loses activation, and again then. */
static void SavePage(HWND page, int id)
{
    Config &c = g_config;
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
    case IDD_DISTROS:
        ReadDistributions(page);
        break;
    case IDD_TCP:
        c.tcpAudio = GetCheck(page, IDC_TCP_AUDIO);
        c.tcpEncryption = GetEncryption(page, IDC_TCP_ENC2);
        break;
    }
}

static void OpenUrl(HWND owner, const wstring &url) { ShellExecuteW(owner, L"open", url.c_str(), NULL, NULL, SW_SHOWNORMAL); }

/* The distributions page's list: name, WSL version, and whether it is the
 * default; checkboxes for the bridge. */
static void FillDistributions(HWND page)
{
    HWND list = GetDlgItem(page, IDC_DISTRO_LIST);
    HWND combo = GetDlgItem(page, IDC_DISTRO_DEFAULT);
    ListView_DeleteAllItems(list);
    SendMessageW(combo, CB_RESETCONTENT, 0, 0);
    wstring automatic = Text(IDS_DISTRO_AUTOMATIC);
    SendMessageW(combo, CB_ADDSTRING, 0, (LPARAM)automatic.c_str());
    int selected = 0;
    for (size_t i = 0; i < g_config.distributions.size(); i++) {
        const Distribution &d = g_config.distributions[i];
        LVITEMW item = {};
        item.mask = LVIF_TEXT;
        item.iItem = (int)i;
        item.pszText = (LPWSTR)d.wsl.name.c_str();
        ListView_InsertItem(list, &item);
        wstring version = d.wsl.version == 1 ? Text(IDS_DISTRO_WSL1) : d.wsl.version == 2 ? L"WSL 2" : L"?";
        ListView_SetItemText(list, (int)i, 1, (LPWSTR)version.c_str());
        wstring note = d.wsl.isDefault ? Text(IDS_DISTRO_WSLDEFAULT) : wstring();
        ListView_SetItemText(list, (int)i, 2, (LPWSTR)note.c_str());
        ListView_SetCheckState(list, (int)i, d.ticked ? TRUE : FALSE);
        SendMessageW(combo, CB_ADDSTRING, 0, (LPARAM)d.wsl.name.c_str());
        if (lstrcmpiW(d.wsl.name.c_str(), g_config.defaultDistribution.c_str()) == 0)
            selected = (int)i + 1;
    }
    SendMessageW(combo, CB_SETCURSEL, (WPARAM)selected, 0);
    SetDlgItemTextW(page, IDC_DISTRO_NOTE,
                    !g_config.wslListed ? Text(IDS_DISTRO_NOWSL).c_str()
                    : g_config.distributions.empty() ? Text(IDS_DISTRO_NONE).c_str()
                                                      : L"");
    CheckRadioButton(page, IDC_DISTRO_INSTALL, IDC_DISTRO_LATER,
                     g_config.installBridge ? IDC_DISTRO_INSTALL : IDC_DISTRO_LATER);
}

static void ReadDistributions(HWND page)
{
    HWND list = GetDlgItem(page, IDC_DISTRO_LIST);
    for (size_t i = 0; i < g_config.distributions.size(); i++)
        g_config.distributions[i].ticked = ListView_GetCheckState(list, (int)i) != FALSE;
    LRESULT sel = SendMessageW(GetDlgItem(page, IDC_DISTRO_DEFAULT), CB_GETCURSEL, 0, 0);
    g_config.defaultDistribution =
        sel > 0 && (size_t)sel <= g_config.distributions.size() ? g_config.distributions[(size_t)sel - 1].wsl.name : wstring();
    g_config.installBridge = GetCheck(page, IDC_DISTRO_INSTALL);
}

/* A stock shell icon (themed, as Windows draws it) into a static control. */
static void SetStockIcon(HWND page, int control, SHSTOCKICONID id)
{
    SHSTOCKICONINFO info = {};
    info.cbSize = sizeof info;
    if (SUCCEEDED(SHGetStockIconInfo(id, SHGSI_ICON | SHGSI_SMALLICON, &info)))
        SendDlgItemMessageW(page, control, STM_SETICON, (WPARAM)info.hIcon, 0);
}

static INT_PTR CALLBACK PageProc(HWND page, UINT msg, WPARAM wParam, LPARAM lParam)
{
    if (msg == WM_INITDIALOG) {
        /* Which page this is: the dialog template's ID, kept by the page. */
        int id = (int)((PROPSHEETPAGEW *)lParam)->lParam;
        SetWindowLongPtrW(page, GWLP_USERDATA, id);
        if (id == IDD_DISTROS) {
            HWND list = GetDlgItem(page, IDC_DISTRO_LIST);
            ListView_SetExtendedListViewStyle(list, LVS_EX_CHECKBOXES | LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER);
            RECT r;
            GetClientRect(list, &r);
            const UINT heads[] = { IDS_DISTRO_COL_NAME, IDS_DISTRO_COL_VERSION, IDS_DISTRO_COL_NOTE };
            const int widths[] = { 45, 20, 35 }; /* percent */
            for (int i = 0; i < 3; i++) {
                wstring head = Text(heads[i]);
                LVCOLUMNW col = {};
                col.mask = LVCF_TEXT | LVCF_WIDTH;
                col.pszText = &head[0];
                col.cx = (r.right - r.left - 4) * widths[i] / 100;
                ListView_InsertColumn(list, i, &col);
            }
            SetStockIcon(page, IDC_DISTRO_NETICON, SIID_INTERNET);
        }
        if (id == IDD_WSL)
            PlaceWarning(page, IDC_WSL_WARNICON, IDC_WSL_WARNTEXT);
        if (id == IDD_TCP)
            PlaceWarning(page, IDC_TCP_WARNICON, IDC_TCP_WARNTEXT);
        return TRUE;
    }
    int id = (int)GetWindowLongPtrW(page, GWLP_USERDATA);
    Config &c = g_config;

    if (msg == WM_COMMAND && HIWORD(wParam) == BN_CLICKED &&
        ((LOWORD(wParam) >= IDC_WSL_ENC2 && LOWORD(wParam) <= IDC_WSL_ENC0) ||
         (LOWORD(wParam) >= IDC_TCP_ENC2 && LOWORD(wParam) <= IDC_TCP_ENC0))) {
        UpdateWarning(page, id);
        return TRUE;
    }
    if (msg == WM_COMMAND && LOWORD(wParam) == IDC_TCP_FOLDER) {
        PWSTR base = NULL;
        if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, NULL, &base))) {
            wstring folder = wstring(base) + L"\\" + xnt::kUserDataDir;
            ShellExecuteW(page, L"open", folder.c_str(), NULL, NULL, SW_SHOWNORMAL);
        }
        CoTaskMemFree(base);
        return TRUE;
    }
    if (msg == WM_APP_LOG) {
        wstring *line = (wstring *)lParam;
        HWND log = GetDlgItem(page, IDC_APPLY_LOG);
        int end = GetWindowTextLengthW(log);
        SendMessageW(log, EM_SETSEL, (WPARAM)end, (LPARAM)end);
        wstring text = (end ? L"\r\n" : L"") + *line;
        SendMessageW(log, EM_REPLACESEL, FALSE, (LPARAM)text.c_str());
        delete line;
        return TRUE;
    }
    if (msg == WM_APP_DONE) {
        HWND sheet = GetParent(page);
        SendDlgItemMessageW(page, IDC_APPLY_PROGRESS, PBM_SETMARQUEE, FALSE, 0);
        ShowWindow(GetDlgItem(page, IDC_APPLY_PROGRESS), SW_HIDE);
        PropSheet_SetWizButtons(sheet, PSWIZB_FINISH);
        return TRUE;
    }
    if (msg == WM_MEASUREITEM && wParam == IDC_SUMMARY_LIST) {
        MeasureSummary(page, (MEASUREITEMSTRUCT *)lParam);
        return TRUE;
    }
    if (msg == WM_DRAWITEM && wParam == IDC_SUMMARY_LIST) {
        DrawSummary((const DRAWITEMSTRUCT *)lParam);
        return TRUE;
    }
    if (msg == WM_CTLCOLORLISTBOX) /* the page's own white, not a list's */
        return (INT_PTR)GetSysColorBrush(COLOR_WINDOW);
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
        case IDD_DISTROS:
            FillDistributions(page);
            break;
        case IDD_TCP:
            SetCheck(page, IDC_TCP_AUDIO, c.tcpAudio);
            SetEncryption(page, IDC_TCP_ENC2, c.tcpEncryption);
            break;
        case IDD_SUMMARY:
            FillSummary(page);
            break;
        case IDD_APPLY:
            /* No way back from here, and no closing until it is done. */
            g_applyPage = page;
            PropSheet_SetWizButtons(sheet, 0);
            SendDlgItemMessageW(page, IDC_APPLY_PROGRESS, PBM_SETMARQUEE, TRUE, 30);
            if (HANDLE thread = CreateThread(NULL, 0, ApplyThread, NULL, 0, NULL))
                CloseHandle(thread);
            return TRUE;
        }
        PropSheet_SetWizButtons(sheet, id == IDD_INTRO ? PSWIZB_NEXT : (PSWIZB_BACK | PSWIZB_NEXT));
        UpdateWarning(page, id);
        if (id == IDD_SUMMARY) {
            wstring apply = Text(IDS_APPLY_BUTTON);
            XNT_SET_NEXT_TEXT(sheet, apply.c_str());
        }
        return TRUE;

    case PSN_KILLACTIVE:
        /* Keep what the page says, whichever way the user leaves it. */
        SavePage(page, id);
        if (id == IDD_SUMMARY) {
            wstring next = Text(IDS_NEXT_BUTTON);
            XNT_SET_NEXT_TEXT(sheet, next.c_str());
        }
        SetWindowLongPtrW(page, DWLP_MSGRESULT, FALSE);
        return TRUE;

    case PSN_WIZNEXT:
        /* The wizard asks where Next goes before the page loses activation,
         * so save the page first: deciding on what it said before the click
         * went one run behind. */
        SavePage(page, id);
        if (id == IDD_ROUTES)
            return GoTo(page, NextAfterRoutes(c));
        if (id == IDD_DISTROS)
            return GoTo(page, c.tcp ? IDD_TCP : IDD_SUMMARY);
        return FALSE;

    case PSN_WIZBACK:
        SavePage(page, id);
        if (id == IDD_SUMMARY)
            return GoTo(page, c.tcp ? IDD_TCP : c.wsl ? IDD_DISTROS : IDD_ROUTES);
        if (id == IDD_TCP)
            return GoTo(page, c.wsl ? IDD_DISTROS : IDD_ROUTES);
        return FALSE;

    case PSN_QUERYCANCEL:
        /* Not while it applies: the worker is in the middle of it. */
        if (id == IDD_APPLY && IsWindowEnabled(GetDlgItem(page, IDC_APPLY_PROGRESS)) &&
            IsWindowVisible(GetDlgItem(page, IDC_APPLY_PROGRESS))) {
            SetWindowLongPtrW(page, DWLP_MSGRESULT, TRUE);
            return TRUE;
        }
        return FALSE;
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
    /* Every page but the last, which would start applying. */
    for (int i = 0; g_selfTestOk && i < g_selfTestPages - 1; i++)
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

    INITCOMMONCONTROLSEX icc = { sizeof icc, ICC_LINK_CLASS | ICC_STANDARD_CLASSES | ICC_LISTVIEW_CLASSES |
                                                 ICC_PROGRESS_CLASS };
    InitCommonControlsEx(&icc);
    CoInitializeEx(NULL, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    /* wsl.exe's own messages in UTF-8, like the Linux side's. */
    SetEnvironmentVariableW(L"WSL_UTF8", L"1");

    g_config = CurrentConfig();

    static const int pages[] = { IDD_INTRO, IDD_SESSION, IDD_ROUTES, IDD_WSL, IDD_DISTROS, IDD_TCP, IDD_SUMMARY, IDD_APPLY };
    static const int heads[] = { IDS_HEAD_INTRO,   IDS_HEAD_SESSION, IDS_HEAD_ROUTES,  IDS_HEAD_WSL,
                                 IDS_HEAD_DISTROS, IDS_HEAD_TCP,     IDS_HEAD_SUMMARY, IDS_HEAD_APPLY };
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

    /* XNTsrv's icon, this program's own (common/version.rc). */
    wstring title = Text(IDS_TITLE);

    PROPSHEETHEADERW h = {};
    h.dwSize = sizeof h;
    h.dwFlags = PSH_WIZARD | PSH_AEROWIZARD | PSH_USECALLBACK | PSH_USEICONID;
    h.pfnCallback = SheetCallback;
    h.hInstance = instance;
    h.pszIcon = MAKEINTRESOURCEW(1);
    h.pszCaption = title.c_str();
    h.nPages = (UINT)handles.size();
    h.phpage = handles.data();

    g_selfTestPages = (int)ARRAYSIZE(pages);
    PropertySheetW(&h);
    return g_selfTest && !g_selfTestOk ? 1 : 0;
}
