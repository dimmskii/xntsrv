/*
 * The install folder on the machine-wide PATH, for xntsrv-register and
 * xntsrv-unregister.  Edited here rather than in the installer: NSIS works
 * with strings of 1024 characters, and a longer PATH cut short there would
 * break the machine.  The value keeps its type (REG_EXPAND_SZ), and running
 * programs are told it changed.
 *
 * SPDX-License-Identifier: MIT
 */
#pragma once

#include "../common/xntsrv-common.h"

#include <vector>

namespace xnt {

const wchar_t kEnvironmentKey[] = L"SYSTEM\\CurrentControlSet\\Control\\Session Manager\\Environment";

/* PATH's entries, as stored (unexpanded); false if it cannot be read. */
inline bool ReadMachinePath(std::vector<std::wstring> *entries, DWORD *type)
{
    HKEY key;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, kEnvironmentKey, 0, KEY_QUERY_VALUE, &key) != ERROR_SUCCESS)
        return false;
    DWORD size = 0;
    *type = REG_EXPAND_SZ;
    LONG rc = RegQueryValueExW(key, L"Path", NULL, type, NULL, &size);
    std::vector<wchar_t> buf(size / sizeof(wchar_t) + 2, L'\0');
    if (rc == ERROR_SUCCESS)
        rc = RegQueryValueExW(key, L"Path", NULL, type, (BYTE *)buf.data(), &size);
    RegCloseKey(key);
    if (rc != ERROR_SUCCESS || (*type != REG_SZ && *type != REG_EXPAND_SZ))
        return false;
    entries->clear();
    std::wstring all = buf.data(), entry;
    for (wchar_t c : all + L";") {
        if (c != L';') {
            entry += c;
        } else {
            if (!entry.empty())
                entries->push_back(entry);
            entry.clear();
        }
    }
    return true;
}

inline bool SamePathEntry(std::wstring a, std::wstring b)
{
    while (!a.empty() && (a.back() == L'\\' || a.back() == L'/'))
        a.pop_back();
    while (!b.empty() && (b.back() == L'\\' || b.back() == L'/'))
        b.pop_back();
    return lstrcmpiW(a.c_str(), b.c_str()) == 0;
}

/* Add `dir` to the end of the machine PATH (add true) or remove every entry
 * naming it (add false).  Sets *changed when it changed anything. */
inline bool SetMachinePathEntry(const std::wstring &dir, bool add, bool *changed)
{
    std::vector<std::wstring> entries;
    DWORD type = REG_EXPAND_SZ;
    *changed = false;
    if (!ReadMachinePath(&entries, &type))
        return false;

    std::vector<std::wstring> kept;
    bool present = false;
    for (const std::wstring &e : entries) {
        if (SamePathEntry(e, dir))
            present = true;
        else
            kept.push_back(e);
    }
    if (add == present)
        return true; /* nothing to do */
    if (add) {
        kept = entries;
        kept.push_back(dir);
    }

    std::wstring value;
    for (const std::wstring &e : kept)
        value += (value.empty() ? L"" : L";") + e;
    HKEY key;
    LONG rc = RegOpenKeyExW(HKEY_LOCAL_MACHINE, kEnvironmentKey, 0, KEY_SET_VALUE, &key);
    if (rc == ERROR_SUCCESS) {
        rc = RegSetValueExW(key, L"Path", 0, type, (const BYTE *)value.c_str(), (DWORD)((value.size() + 1) * sizeof(wchar_t)));
        RegCloseKey(key);
    }
    if (rc != ERROR_SUCCESS)
        return false;
    *changed = true;
    /* Explorer and anything else listening picks the new PATH up for the
     * programs it starts from now on. */
    DWORD_PTR result = 0;
    SendMessageTimeoutW(HWND_BROADCAST, WM_SETTINGCHANGE, 0, (LPARAM)L"Environment", SMTO_ABORTIFHUNG, 5000, &result);
    return true;
}

} /* namespace xnt */
