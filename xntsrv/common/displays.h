/*
 * Display numbers per user.  The Session service gives each user who logs on
 * a display of their own, the lowest one nobody else has, and keeps it under
 * HKLM\SOFTWARE\XNTsrv\Displays (one DWORD value per user, named by SID), so
 * the same user always gets the same display.  The launcher reads it there
 * when it is not told which display to use.  The X server listens on
 * 6000+N and the audio server on 4713+N.
 *
 * SPDX-License-Identifier: MIT
 */
#pragma once

#include "xntsrv-common.h"

#include <sddl.h>

#include <vector>

namespace xnt {

const wchar_t kDisplaysKey[] = L"SOFTWARE\\XNTsrv\\Displays";
/* Enough for any number of users logged on at once, and it keeps 4713+N out
 * of the way of the X ports. */
const unsigned kMaxDisplay = 63;

inline unsigned XPort(unsigned display) { return kXBasePort + display; }
inline unsigned AudioPort(unsigned display) { return kAudioPort + display; }

/* The SID of the token's user, as a string ("S-1-5-21-..."), or empty. */
inline std::wstring TokenUserSid(HANDLE token)
{
    DWORD size = 0;
    GetTokenInformation(token, TokenUser, NULL, 0, &size);
    if (!size)
        return L"";
    std::vector<BYTE> buf(size);
    if (!GetTokenInformation(token, TokenUser, buf.data(), size, &size))
        return L"";
    wchar_t *text = NULL;
    if (!ConvertSidToStringSidW(((TOKEN_USER *)buf.data())->User.Sid, &text))
        return L"";
    std::wstring sid = text;
    LocalFree(text);
    return sid;
}

/* The SID of the user this program runs as. */
inline std::wstring CurrentUserSid()
{
    HANDLE token = NULL;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token))
        return L"";
    std::wstring sid = TokenUserSid(token);
    CloseHandle(token);
    return sid;
}

/* The display the user was given, or -1 if none. */
inline int UserDisplay(const std::wstring &sid)
{
    DWORD value = 0, size = sizeof value;
    if (sid.empty() || RegGetValueW(HKEY_LOCAL_MACHINE, kDisplaysKey, sid.c_str(),
                                    RRF_RT_REG_DWORD | RRF_SUBKEY_WOW6464KEY, NULL, &value, &size) != ERROR_SUCCESS)
        return -1;
    return value <= kMaxDisplay ? (int)value : -1;
}

/* True if some user other than `sid` was given `display`. */
inline bool DisplayHeldByOther(unsigned display, const std::wstring &sid)
{
    HKEY key = NULL;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, kDisplaysKey, 0, KEY_QUERY_VALUE | KEY_WOW64_64KEY, &key) != ERROR_SUCCESS)
        return false;
    bool held = false;
    for (DWORD i = 0; !held; i++) {
        wchar_t name[256];
        DWORD nameLen = ARRAYSIZE(name), type = 0, value = 0, size = sizeof value;
        LONG rc = RegEnumValueW(key, i, name, &nameLen, NULL, &type, (BYTE *)&value, &size);
        if (rc == ERROR_NO_MORE_ITEMS)
            break;
        held = rc == ERROR_SUCCESS && type == REG_DWORD && value == display && _wcsicmp(name, sid.c_str()) != 0;
    }
    RegCloseKey(key);
    return held;
}

/* The display to send a user's guests to: the one they were given, else :0,
 * the launcher's default, unless :0 belongs to someone else.  -1 if none. */
inline int DisplayForUser(const std::wstring &sid)
{
    int display = UserDisplay(sid);
    if (display >= 0)
        return display;
    return DisplayHeldByOther(0, sid) ? -1 : 0;
}

/* The user's display: the one they have, or else the lowest one nobody has,
 * which is then theirs.  Needs write access to the key (the Session service
 * has it); callers that may run at once must hold a lock around it.  Returns
 * -1 on failure or when every display is taken. */
inline int AssignUserDisplay(const std::wstring &sid)
{
    if (sid.empty())
        return -1;
    int have = UserDisplay(sid);
    if (have >= 0)
        return have;

    HKEY key = NULL;
    if (RegCreateKeyExW(HKEY_LOCAL_MACHINE, kDisplaysKey, 0, NULL, 0,
                        KEY_QUERY_VALUE | KEY_SET_VALUE | KEY_WOW64_64KEY, NULL, &key, NULL) != ERROR_SUCCESS)
        return -1;

    std::vector<bool> taken(kMaxDisplay + 1, false);
    for (DWORD i = 0;; i++) {
        wchar_t name[256];
        DWORD nameLen = ARRAYSIZE(name), type = 0, value = 0, size = sizeof value;
        LONG rc = RegEnumValueW(key, i, name, &nameLen, NULL, &type, (BYTE *)&value, &size);
        if (rc == ERROR_NO_MORE_ITEMS)
            break;
        if (rc == ERROR_SUCCESS && type == REG_DWORD && value <= kMaxDisplay)
            taken[value] = true;
    }

    int display = -1;
    for (unsigned n = 0; n <= kMaxDisplay; n++) {
        if (!taken[n]) {
            DWORD value = n;
            if (RegSetValueExW(key, sid.c_str(), 0, REG_DWORD, (const BYTE *)&value, sizeof value) == ERROR_SUCCESS)
                display = (int)n;
            break;
        }
    }
    RegCloseKey(key);
    return display;
}

} /* namespace xnt */
