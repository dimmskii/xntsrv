/*
 * xntsrv-register - machine-wide setup for XNTsrv.
 *
 * Run from an administrator prompt in the folder that holds the XNTsrv
 * programs.  It records the install location, registers the Hyper-V socket
 * service IDs (one per channel: X and audio) and the App Paths entry, blocks
 * inbound network connections to the server, and installs the XNTsrv
 * services.  A service it installs is disabled until --enable names it (the
 * installer does that for a silent install, the Bridge Service Setup Wizard
 * otherwise); one already installed keeps its start type, unless --enable or
 * --disable names it.  Running it again repairs an existing setup, and keeps
 * the settings.  xntsrv-unregister undoes it.
 *
 * SPDX-License-Identifier: MIT
 */
#include "../common/xntsrv-common.h"

using std::wstring;

static void Out(const wstring &text) { xnt::ConsoleWrite(STD_OUTPUT_HANDLE, text + L"\n"); }
static void Err(const wstring &text) { xnt::ConsoleWrite(STD_ERROR_HANDLE, L"xntsrv-register: " + text + L"\n"); }

#include "teardown.h"
#include "path.h"

#include <set>
#include <vector>

static const wchar_t kHelp[] =
    L"Usage: xntsrv-register [OPTION]...\n"
    L"Set XNTsrv up for all users of this computer.  Needs an administrator prompt.\n"
    L"\n"
    L"  --enable=LIST          start these services now and with Windows\n"
    L"  --disable=LIST         stop these services and keep them from starting\n"
    L"                         (LIST: session, wsl, tcp, comma-separated)\n"
    L"  --no-services          install no services, and remove any installed\n"
    L"  --set=ROUTE.NAME=N     set a route's setting (DWORD under HKLM\\SOFTWARE\\XNTsrv\\ROUTE):\n"
    L"                         wsl.encryption, tcp.encryption: 0 unencrypted only, 1 either,\n"
    L"                         2 encrypted only (the default); wsl.audio, tcp.audio: 0 or 1\n"
    L"  --path, --no-path      add the install folder to the machine PATH, or remove it\n"
    L"  -h, --help             show this help\n"
    L"  -V, --version          show the version\n"
    L"\n"
    L"A service this installs stays disabled until --enable names it; one already\n"
    L"installed keeps its start type.  Registers the folder this program is in, so\n"
    L"run it from the installed location.  Use xntsrv-unregister to undo.\n";

/* What a service's start type should become. */
enum StartChoice { kKeep, kEnable, kDisable };

/* A route setting given with --set. */
struct Setting {
    const wchar_t *key;
    wstring name;
    DWORD value;
};

static bool SetString(const wchar_t *key, const wchar_t *name, const wstring &value)
{
    HKEY h;
    LONG rc = RegCreateKeyExW(HKEY_LOCAL_MACHINE, key, 0, NULL, 0, KEY_SET_VALUE, NULL, &h, NULL);

    if (rc == ERROR_SUCCESS) {
        rc = RegSetValueExW(h, name, 0, REG_SZ, (const BYTE *)value.c_str(),
                            (DWORD)((value.size() + 1) * sizeof(wchar_t)));
        RegCloseKey(h);
    }
    if (rc != ERROR_SUCCESS)
        Err(wstring(L"cannot write HKLM\\") + key + L" (error " + std::to_wstring(rc) + L")");
    return rc == ERROR_SUCCESS;
}

static bool SetDword(const wchar_t *key, const wstring &name, DWORD value)
{
    HKEY h;
    LONG rc = RegCreateKeyExW(HKEY_LOCAL_MACHINE, key, 0, NULL, 0, KEY_SET_VALUE | KEY_WOW64_64KEY, NULL, &h, NULL);

    if (rc == ERROR_SUCCESS) {
        rc = RegSetValueExW(h, name.c_str(), 0, REG_DWORD, (const BYTE *)&value, sizeof value);
        RegCloseKey(h);
    }
    if (rc != ERROR_SUCCESS)
        Err(wstring(L"cannot write HKLM\\") + key + L", " + name + L" (error " + std::to_wstring(rc) + L")");
    return rc == ERROR_SUCCESS;
}

/* Install (or update) one service, and apply the start type chosen for it.
 * A service that is set to start with Windows is started now; a disabled
 * one is stopped. */
static bool InstallService(SC_HANDLE scm, const xnt::ServiceInfo &info, const wstring &binary, StartChoice choice)
{
    wstring command = L"\"" + binary + L"\" " + info.mode;
    const DWORD access = SERVICE_CHANGE_CONFIG | SERVICE_START | SERVICE_STOP | SERVICE_QUERY_STATUS |
                         SERVICE_QUERY_CONFIG;
    DWORD startType = choice == kEnable ? SERVICE_AUTO_START : SERVICE_DISABLED;
    SC_HANDLE svc = CreateServiceW(scm, info.name, info.displayName, access, SERVICE_WIN32_OWN_PROCESS, startType,
                                   SERVICE_ERROR_NORMAL, command.c_str(), NULL, NULL, NULL, NULL, NULL);
    bool ok = svc != NULL;
    if (!svc && GetLastError() == ERROR_SERVICE_EXISTS) {
        /* Already installed: point it at this copy.  Its start type is kept
         * unless one was chosen, so the administrator's choice stays. */
        svc = OpenServiceW(scm, info.name, access);
        DWORD change = choice == kEnable ? SERVICE_AUTO_START : choice == kDisable ? SERVICE_DISABLED : SERVICE_NO_CHANGE;
        ok = svc && ChangeServiceConfigW(svc, SERVICE_WIN32_OWN_PROCESS, change, SERVICE_ERROR_NORMAL,
                                         command.c_str(), NULL, NULL, NULL, NULL, NULL, info.displayName);
    }
    if (!ok) {
        Err(wstring(L"cannot install the ") + info.displayName + L" service (error " +
            std::to_wstring(GetLastError()) + L")");
    } else {
        wstring text = info.description;
        SERVICE_DESCRIPTIONW description = { &text[0] };
        ChangeServiceConfig2W(svc, SERVICE_CONFIG_DESCRIPTION, &description);

        /* What it is set to now. */
        BYTE buf[8192];
        DWORD needed = 0;
        QUERY_SERVICE_CONFIGW *config = (QUERY_SERVICE_CONFIGW *)buf;
        startType = QueryServiceConfigW(svc, config, sizeof buf, &needed) ? config->dwStartType : startType;

        SERVICE_STATUS status = {};
        if (startType == SERVICE_DISABLED) {
            if (QueryServiceStatus(svc, &status) && status.dwCurrentState != SERVICE_STOPPED) {
                ControlService(svc, SERVICE_CONTROL_STOP, &status);
                for (int i = 0; i < 100 && QueryServiceStatus(svc, &status) && status.dwCurrentState != SERVICE_STOPPED; i++)
                    Sleep(100);
            }
            Out(wstring(L"Service ") + info.displayName + L":    installed, disabled");
            CloseServiceHandle(svc);
            return true;
        }
        if (startType != SERVICE_AUTO_START) {
            Out(wstring(L"Service ") + info.displayName + L":    installed, started by hand");
            CloseServiceHandle(svc);
            return true;
        }

        if (StartServiceW(svc, 0, NULL) || GetLastError() == ERROR_SERVICE_ALREADY_RUNNING) {
            for (int i = 0; i < 100 && QueryServiceStatus(svc, &status) && status.dwCurrentState != SERVICE_RUNNING; i++)
                Sleep(100);
            if (status.dwCurrentState != SERVICE_RUNNING) {
                Err(wstring(L"the ") + info.displayName + L" service is installed but is not running");
                ok = false;
            }
        } else {
            Err(wstring(L"the ") + info.displayName + L" service is installed but did not start (error " +
                std::to_wstring(GetLastError()) + L")");
            ok = false;
        }
    }
    if (svc)
        CloseServiceHandle(svc);
    if (ok)
        Out(wstring(L"Service ") + info.displayName + L":    installed and running");
    return ok;
}

/* Split "a,b" into the service modes it names; false if one is not a service. */
static bool ServiceList(const wstring &list, std::set<wstring> *modes)
{
    wstring item;
    for (wchar_t c : list + L",") {
        if (c != L',') {
            item += c;
            continue;
        }
        bool known = false;
        for (const xnt::ServiceInfo &info : xnt::kServices)
            known = known || item == info.mode;
        if (!known) {
            Err(L"no service called '" + item + L"' (session, wsl, tcp)");
            return false;
        }
        modes->insert(item);
        item.clear();
    }
    return true;
}

/* "wsl.encryption=2" into a Setting; false if it is not one. */
static bool ParseSetting(const wstring &text, Setting *out)
{
    size_t dot = text.find(L'.'), eq = text.find(L'=');
    if (dot == wstring::npos || eq == wstring::npos || eq < dot)
        return false;
    wstring route = text.substr(0, dot), name = text.substr(dot + 1, eq - dot - 1), number = text.substr(eq + 1);
    if (route == L"wsl")
        out->key = xnt::kWslKey;
    else if (route == L"tcp")
        out->key = xnt::kTcpKey;
    else
        return false;
    DWORD max = name == L"encryption" ? 2 : name == L"audio" ? 1 : 0;
    if (max == 0 || number.size() != 1 || number[0] < L'0' || (DWORD)(number[0] - L'0') > max)
        return false;
    out->name = name == L"encryption" ? L"Encryption" : L"Audio";
    out->value = (DWORD)(number[0] - L'0');
    return true;
}

int wmain(int argc, wchar_t **argv)
{
    std::set<wstring> enable, disable;
    std::vector<Setting> settings;
    bool services = true;
    int path = -1; /* -1 leave, 0 remove, 1 add */

    for (int i = 1; i < argc; i++) {
        wstring arg = argv[i];
        if (arg == L"-h" || arg == L"--help") {
            xnt::ConsoleWrite(STD_OUTPUT_HANDLE, kHelp);
            return 0;
        }
        if (arg == L"-V" || arg == L"--version") {
            Out(L"xntsrv-register " XNTSRV_FULL_VERSION);
            return 0;
        }
        if (arg.rfind(L"--enable=", 0) == 0) {
            if (!ServiceList(arg.substr(9), &enable))
                return 2;
            continue;
        }
        if (arg.rfind(L"--disable=", 0) == 0) {
            if (!ServiceList(arg.substr(10), &disable))
                return 2;
            continue;
        }
        if (arg.rfind(L"--set=", 0) == 0) {
            Setting setting;
            if (!ParseSetting(arg.substr(6), &setting)) {
                Err(L"not a setting: '" + arg.substr(6) + L"' (for example wsl.encryption=2, tcp.audio=1)");
                return 2;
            }
            settings.push_back(setting);
            continue;
        }
        if (arg == L"--no-services") {
            services = false;
            continue;
        }
        if (arg == L"--path" || arg == L"--no-path") {
            path = arg == L"--path" ? 1 : 0;
            continue;
        }
        Err(L"unrecognized argument '" + arg + L"'");
        xnt::ConsoleWrite(STD_ERROR_HANDLE, L"Try 'xntsrv-register --help' for more information.\n");
        return 2;
    }
    for (const wstring &mode : enable) {
        if (disable.count(mode)) {
            Err(L"'" + mode + L"' is both enabled and disabled");
            return 2;
        }
    }

    if (!xnt::IsElevated()) {
        Err(L"this needs an administrator prompt");
        return 1;
    }

    wstring dir = xnt::ProgramDir();
    wstring service = dir + L"\\xntsrv-service.exe";
    if (GetFileAttributesW(service.c_str()) == INVALID_FILE_ATTRIBUTES) {
        Err(L"xntsrv-service.exe is not in " + dir);
        return 1;
    }

    bool ok = true;

    if (SetString(xnt::kInstallKey, L"InstallDir", dir))
        Out(L"Install location:      " + dir);
    else
        ok = false;

    for (const xnt::Channel &channel : xnt::kChannels) {
        if (SetString(xnt::HvSocketKey(channel.vsockPort).c_str(), L"ElementName", wstring(L"XNTsrv ") + channel.name))
            Out(L"Hyper-V socket ID:     registered (port " + std::to_wstring(channel.vsockPort) + L", " +
                channel.name + L")");
        else
            ok = false;
    }

    if (SetString(xnt::kAppPathsKey, NULL, dir + L"\\xntsrv.exe"))
        Out(L"App Paths entry:       xntsrv.exe");
    else
        ok = false;

    HRESULT hr = SetFirewallRules(dir);
    if (SUCCEEDED(hr)) {
        Out(L"Firewall:              server closed to the network; TCP service limited to the local subnet");
    } else {
        Err(L"cannot add the firewall rules (" + xnt::Hex((DWORD)hr) + L")");
        ok = false;
    }

    /* Settings first, so that services started below already see them. */
    for (const Setting &setting : settings) {
        if (SetDword(setting.key, setting.name, setting.value))
            Out(wstring(L"Setting:               HKLM\\") + setting.key + L", " + setting.name + L" = " +
                std::to_wstring(setting.value));
        else
            ok = false;
    }

    /* Someone chose which services run: the wizard then shows their choice,
     * not the recommended one it offers a new install. */
    if (!enable.empty() || !disable.empty())
        ok = SetDword(xnt::kInstallKey, L"ServicesConfigured", 1) && ok;

    if (path >= 0) {
        bool changed = false;
        if (xnt::SetMachinePathEntry(dir, path == 1, &changed)) {
            Out(wstring(L"PATH:                  ") + (path == 1 ? L"includes " : L"does not include ") + dir +
                (changed ? L"" : L" (already)"));
        } else {
            Err(L"cannot change the machine PATH");
            ok = false;
        }
    }

    SC_HANDLE scm = OpenSCManagerW(NULL, NULL, SC_MANAGER_CONNECT | SC_MANAGER_CREATE_SERVICE);
    if (!scm) {
        Err(L"cannot open the service manager (error " + std::to_wstring(GetLastError()) + L")");
        ok = false;
    } else {
        for (const wchar_t *retired : xnt::kRetiredServices)
            RemoveService(scm, retired, NULL);
        for (const xnt::ServiceInfo &info : xnt::kServices) {
            if (!services) {
                ok = RemoveService(scm, info.name, info.displayName) && ok;
                continue;
            }
            StartChoice choice = enable.count(info.mode) ? kEnable : disable.count(info.mode) ? kDisable : kKeep;
            ok = InstallService(scm, info, service, choice) && ok;
        }
        CloseServiceHandle(scm);
    }

    if (ok)
        Out(services ? L"Done. Restart WSL (wsl --shutdown) once so it picks up the socket registration." : L"Done.");
    return ok ? 0 : 1;
}
