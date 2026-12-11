/*
 * Removal of the machine-wide setup made by xntsrv-register.  Shared by
 * xntsrv-unregister and xntsrv-reset, which each define Out() and Err()
 * before including this file.
 *
 * SPDX-License-Identifier: MIT
 */
#pragma once

#include "../common/installed-processes.h"
#include "firewall.h"
#include "path.h"

/* Close every XNTsrv server, helper, audio server and launcher running from this installation, in
 * any user's session.  A running server keeps its files locked, which would
 * make an upgrade or uninstall fail half way.  Returns how many were closed. */
static inline int StopRunningServers()
{
    int closed = 0;
    xnt::ForEachInstalledProcess(
        { L"xntsrv-server.exe", L"xntsrv-appearance.exe", L"xntsrvw.exe", L"xntsrv.exe", L"pulseaudio.exe" },
        PROCESS_TERMINATE | SYNCHRONIZE, [&](const PROCESSENTRY32W &, HANDLE process) {
            if (TerminateProcess(process, 1)) {
                WaitForSingleObject(process, 5000);
                closed++;
            }
            return true;
        });
    return closed;
}

/* Stop and delete one service.  `label` is what to call it in the output, or
 * NULL to stay quiet (used for services from earlier versions).  Returns true
 * when the service is gone afterwards. */
static inline bool RemoveService(SC_HANDLE scm, const wchar_t *name, const wchar_t *label)
{
    SC_HANDLE svc = OpenServiceW(scm, name, SERVICE_STOP | SERVICE_QUERY_STATUS | DELETE);
    if (!svc) {
        if (GetLastError() == ERROR_SERVICE_DOES_NOT_EXIST) {
            if (label)
                Out(std::wstring(L"Service ") + label + L":    not installed");
            return true;
        }
        Err(std::wstring(L"cannot open the ") + name + L" service (error " + std::to_wstring(GetLastError()) + L")");
        return false;
    }

    SERVICE_STATUS status = {};
    ControlService(svc, SERVICE_CONTROL_STOP, &status);
    for (int i = 0; i < 100 && QueryServiceStatus(svc, &status) && status.dwCurrentState != SERVICE_STOPPED; i++)
        Sleep(100);

    bool ok = DeleteService(svc) || GetLastError() == ERROR_SERVICE_MARKED_FOR_DELETE;
    if (!ok)
        Err(std::wstring(L"cannot remove the ") + name + L" service (error " + std::to_wstring(GetLastError()) + L")");
    else if (label)
        Out(std::wstring(L"Service ") + label + L":    removed");
    CloseServiceHandle(svc);
    return ok;
}

static inline bool RemoveKey(const wchar_t *key, const wchar_t *label)
{
    LONG rc = RegDeleteTreeW(HKEY_LOCAL_MACHINE, key);

    if (rc == ERROR_SUCCESS) {
        Out(wstring(label) + L"removed");
    } else if (rc == ERROR_FILE_NOT_FOUND) {
        Out(wstring(label) + L"not present");
    } else {
        Err(wstring(L"cannot delete HKLM\\") + key + L" (error " + std::to_wstring(rc) + L")");
        return false;
    }
    return true;
}

/* Remove the services, close running servers, and remove the firewall rules
 * and every registry entry xntsrv-register made. */
/* For an upgrade: stop the services and the servers, so that their files can
 * be replaced, and keep everything else (the services and their start
 * types, the settings and display table, the firewall rules, PATH);
 * xntsrv-register then brings them back up. */
static inline bool StopForUpgrade()
{
    bool ok = true;
    SC_HANDLE scm = OpenSCManagerW(NULL, NULL, SC_MANAGER_CONNECT);
    if (!scm) {
        Err(L"cannot open the service manager (error " + std::to_wstring(GetLastError()) + L")");
        return false;
    }
    for (const xnt::ServiceInfo &info : xnt::kServices) {
        SC_HANDLE svc = OpenServiceW(scm, info.name, SERVICE_STOP | SERVICE_QUERY_STATUS);
        if (!svc)
            continue; /* not installed */
        SERVICE_STATUS status = {};
        if (QueryServiceStatus(svc, &status) && status.dwCurrentState != SERVICE_STOPPED) {
            ControlService(svc, SERVICE_CONTROL_STOP, &status);
            for (int i = 0; i < 100 && QueryServiceStatus(svc, &status) && status.dwCurrentState != SERVICE_STOPPED; i++)
                Sleep(100);
            ok = status.dwCurrentState == SERVICE_STOPPED && ok;
            Out(wstring(L"Service ") + info.displayName + L":    stopped");
        }
        CloseServiceHandle(svc);
    }
    for (const wchar_t *retired : xnt::kRetiredServices)
        ok = RemoveService(scm, retired, NULL) && ok;
    CloseServiceHandle(scm);
    Out(L"Running servers:       " + std::to_wstring(StopRunningServers()) + L" closed");
    return ok;
}

static inline bool RemoveMachineSetup()
{
    bool ok = true;
    SC_HANDLE scm = OpenSCManagerW(NULL, NULL, SC_MANAGER_CONNECT);

    if (!scm) {
        Err(L"cannot open the service manager (error " + std::to_wstring(GetLastError()) + L")");
        ok = false;
    } else {
        for (const xnt::ServiceInfo &info : xnt::kServices)
            ok = RemoveService(scm, info.name, info.displayName) && ok;
        for (const wchar_t *retired : xnt::kRetiredServices)
            ok = RemoveService(scm, retired, NULL) && ok;
        CloseServiceHandle(scm);
    }

    /* After the services, so that the Session service cannot start another. */
    Out(L"Running servers:       " + std::to_wstring(StopRunningServers()) + L" closed");

    HRESULT hr = SetFirewallRules(L"");
    if (SUCCEEDED(hr)) {
        Out(L"Firewall:              rules removed");
    } else {
        Err(L"cannot remove the firewall rules (" + xnt::Hex((DWORD)hr) + L")");
        ok = false;
    }

    bool changed = false;
    if (xnt::SetMachinePathEntry(xnt::ProgramDir(), false, &changed)) {
        if (changed)
            Out(L"PATH:                  install folder removed");
    } else {
        Err(L"cannot change the machine PATH");
        ok = false;
    }

    for (const xnt::Channel &channel : xnt::kChannels)
        ok = RemoveKey(xnt::HvSocketKey(channel.vsockPort).c_str(), L"Hyper-V socket ID:     ") && ok;
    ok = RemoveKey(xnt::kAppPathsKey, L"App Paths entry:       ") && ok;
    ok = RemoveKey(xnt::kInstallKey, L"Install location:      ") && ok;
    return ok;
}
