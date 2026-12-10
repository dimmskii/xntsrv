/*
 * Shared by the XNTsrv Windows programs: names, registry locations, and the
 * WSL virtual machine lookup.
 *
 * SPDX-License-Identifier: MIT
 */
#pragma once

#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <string>

#define XNTSRV_VERSION L"0.1.0"

namespace xnt {

/* One program, xntsrv-service.exe, runs as several Windows services, one per
 * way of reaching the X server.  Each is started with its mode as argument. */
struct ServiceInfo {
    const wchar_t *name;        /* service name, as used by sc.exe */
    const wchar_t *mode;        /* argument passed to xntsrv-service.exe */
    const wchar_t *displayName; /* shown in services.msc */
    bool autoStart;             /* start with Windows; otherwise only when someone starts it */
    const wchar_t *description;
};
const ServiceInfo kServices[] = {
    { L"XNTsrvWSL", L"wsl", L"XNTsrv WSL", true,
      L"Carries connections from WSL to the XNTsrv X server over the Hyper-V socket. "
      L"Stop it to cut WSL off from the X server." },
    { L"XNTsrvTCP", L"tcp", L"XNTsrv TCP", false,
      L"Carries connections from the network to the XNTsrv X server. Not started unless you start it. "
      L"Listens on every network address of this computer, or only on the addresses and adapter names "
      L"listed in HKLM\\SOFTWARE\\XNTsrv\\TCP, value Listen." },
    /* Taken out while the VMware (VMCI) route is broken: the guest's
     * connection is refused (EINVAL, "Could not attach to queue pair with
     * -10") and it is unknown which VMware, driver or Windows versions are at
     * fault (TODO item 10).  VMware guests use XNTsrv TCP meanwhile.  The
     * code is kept, switched off, in xntsrv-service.cpp.
    { L"XNTsrvVMware", L"vmware", L"XNTsrv VMware", false,
      L"Carries connections from VMware virtual machines on this computer to the XNTsrv X server over the "
      L"VMware (VMCI) socket. Not started unless you start it. Needs VMware Workstation or Player installed." },
     */
    { L"XNTsrvSession", L"session", L"XNTsrv Session", true,
      L"Runs the XNTsrv X server for each user while they are logged in, and starts it again if it ends. "
      L"Stopping this service closes the servers it started, and the Linux programs shown on them." },
};
/* Services earlier versions installed; removed on register and unregister.
 * XNTsrvVMware returns to kServices when the VMware route works. */
const wchar_t *const kRetiredServices[] = { L"XNTsrv", L"XNTsrvVMware" };

/* The X server's TCP port is this plus the display number. */
const unsigned kXBasePort = 6000;
/* The audio (PulseAudio) server started with the X server listens here, on
 * 127.0.0.1 only. */
const unsigned kAudioPort = 4713;

/* What the XNTsrv services carry.  Each channel is a vsock port a guest
 * connects to and the port on 127.0.0.1 its connections are relayed to.  The
 * vsock ports are the local ones plus 100000, out of the way of anything a
 * guest might run itself. */
struct Channel {
    const wchar_t *name; /* as used in log lines */
    unsigned vsockPort;
    unsigned localPort;
};
const Channel kChannels[] = {
    { L"X", 106000, kXBasePort }, /* display :0 for now; a display per user comes with item 11 */
    { L"audio", 104713, kAudioPort },
};
inline const Channel &kXChannel = kChannels[0];
inline const Channel &kAudioChannel = kChannels[1];

/* Machine-wide registry entries, all under HKEY_LOCAL_MACHINE. */
const wchar_t kInstallKey[] = L"SOFTWARE\\XNTsrv";
/* Settings of the XNTsrv TCP and WSL services (each has Encryption: 0, 1 or
 * 2; the TCP one also Audio and Listen). */
const wchar_t kTcpKey[] = L"SOFTWARE\\XNTsrv\\TCP";
const wchar_t kWslKey[] = L"SOFTWARE\\XNTsrv\\WSL";
const wchar_t kAppPathsKey[] = L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\App Paths\\xntsrv.exe";
/* Windows only delivers guest connections over the Hyper-V socket to
 * registered service IDs.  A vsock port's ID is this template with the port
 * as its first field, so 106000 (0x19E10) is {00019e10-facb-...}. */
const wchar_t kHvSocketParent[] =
    L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\Virtualization\\GuestCommunicationServices";
const wchar_t kHvSocketTemplate[] = L"{00000000-facb-11e6-bd58-64006a7986d3}";

inline std::wstring HvSocketKey(unsigned vsockPort)
{
    wchar_t buf[48];
    wsprintfW(buf, L"\\{%08x-facb-11e6-bd58-64006a7986d3}", vsockPort);
    return std::wstring(kHvSocketParent) + buf;
}

/* Per-user data lives in files, not in the registry, so that it can be found
 * and removed for users who are not logged in. */
const wchar_t kUserDataDir[] = L"XNTsrv";

/* Each user's key for the encrypted routes, in the folder above: random bytes
 * that the bridge and the XNTsrv services both hold, mixed into every
 * connection's own keys, and naming the user whose display a guest reaches.
 * Made by the launcher; guests other than WSL get a copy (TODO item 16). */
const wchar_t kUserKeyFile[] = L"user-key";
const size_t kUserKeyLen = 32;

inline std::wstring Hex(DWORD value)
{
    wchar_t buf[16];
    wsprintfW(buf, L"0x%08X", value);
    return buf;
}

/* True for a GUID in registry format: {xxxxxxxx-xxxx-xxxx-xxxx-xxxxxxxxxxxx}. */
inline bool IsGuid(const std::wstring &s)
{
    if (s.size() != 38 || s[0] != L'{' || s[37] != L'}')
        return false;
    for (size_t i = 1; i < 37; i++) {
        wchar_t c = s[i];
        if (i == 9 || i == 14 || i == 19 || i == 24) {
            if (c != L'-')
                return false;
        } else if (!((c >= L'0' && c <= L'9') || (c >= L'a' && c <= L'f') || (c >= L'A' && c <= L'F'))) {
            return false;
        }
    }
    return true;
}

/* Write text to a standard handle: UTF-16 to a console, UTF-8 to a file or pipe. */
inline void ConsoleWrite(DWORD which, const std::wstring &text)
{
    HANDLE h = GetStdHandle(which);
    DWORD n, mode;

    if (!h || h == INVALID_HANDLE_VALUE)
        return;
    if (GetConsoleMode(h, &mode)) {
        WriteConsoleW(h, text.c_str(), (DWORD)text.size(), &n, NULL);
        return;
    }
    int len = WideCharToMultiByte(CP_UTF8, 0, text.c_str(), (int)text.size(), NULL, 0, NULL, NULL);
    std::string utf8((size_t)len, '\0');
    WideCharToMultiByte(CP_UTF8, 0, text.c_str(), (int)text.size(), &utf8[0], len, NULL, NULL);
    WriteFile(h, utf8.data(), (DWORD)utf8.size(), &n, NULL);
}

inline bool IsElevated()
{
    HANDLE token;
    TOKEN_ELEVATION elevation = {};
    DWORD size = sizeof elevation;

    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token))
        return false;
    bool ok = GetTokenInformation(token, TokenElevation, &elevation, size, &size) != 0;
    CloseHandle(token);
    return ok && elevation.TokenIsElevated;
}

/* Folder that holds the running program. */
inline std::wstring ProgramDir()
{
    wchar_t self[MAX_PATH * 4];
    DWORD len = GetModuleFileNameW(NULL, self, ARRAYSIZE(self));
    std::wstring path(self, len);
    size_t slash = path.find_last_of(L"\\/");
    return slash == std::wstring::npos ? L"." : path.substr(0, slash);
}

} /* namespace xnt */
