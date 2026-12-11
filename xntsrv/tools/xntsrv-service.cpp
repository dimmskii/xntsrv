/*
 * xntsrv-service - carries connections to the XNTsrv X server.
 *
 * The X server itself only listens on 127.0.0.1.  Each way of reaching it from
 * outside is a separate Windows service running this program in a different
 * mode, so each can be started, stopped and configured on its own in
 * services.msc.  A service accepts connections on its own kind of socket and
 * relays the bytes to the server; it does not interpret them, so X
 * authentication still happens between the client and the server.
 *
 * Each route carries the channels in xnt::kChannels: X, and the audio server
 * started with it.
 *
 * The wsl and tcp routes take encrypted connections and unencrypted ones on
 * the same ports, told apart by their first byte (TLS starts with 0x16, X
 * with 'l' or 'B', PulseAudio with 0), as each route's Encryption value
 * allows (HKLM\SOFTWARE\XNTsrv\WSL or ...\TCP, a DWORD): 0 unencrypted
 * only, 1 either, 2 (the default, also when the value is missing) encrypted
 * only.  An encrypted connection is TLS 1.3
 * with a Windows user's key (user-key, see bridge/xntsrv-tls.h): the service
 * decrypts it and relays it to that user's display, whatever port it came in
 * on.  An unencrypted one goes where it always did.  Only 127.0.0.1 ever sees
 * the unencrypted bytes of an encrypted connection.  The TCP route carries audio only when HKLM\SOFTWARE\
 * XNTsrv\TCP\Audio is 1, since the microphone is behind it.
 *
 *   wsl      Listens on the Hyper-V socket of the running WSL virtual machine.
 *            Finding that VM needs administrator rights, which is why this is
 *            a service.  It follows WSL restarts by listening on the new VM.
 *   tcp      Listens on this computer's network addresses (never loopback) and
 *            follows them as adapters come and go.  Limited to the addresses
 *            or adapter names in HKLM\SOFTWARE\XNTsrv\TCP\Listen when set.
 *   vmware   Switched off, and not installed as a service, while it does not
 *            work (TODO item 10); VMware guests use the tcp mode meanwhile.
 *            Listens on the VMware (VMCI) socket, which Linux guests under
 *            VMware Workstation or Player reach as the same vsock address the
 *            WSL bridge uses.  Idle when VMware is not installed.
 *   session  Starts the X server (xntsrvw.exe) for each user when they log in,
 *            and for users already logged in when the service starts.  The
 *            server runs as that user, in their session, not elevated, and
 *            without a tray icon.  The service owns it: it starts it again if
 *            it ends, and ends it when the user logs off or the service stops.
 *
 * Installed and removed by xntsrv-register and xntsrv-unregister.
 *
 * For troubleshooting, "xntsrv-service MODE --console" runs a mode in the
 * foreground as the current user, saying what it does, until Ctrl+C.  The
 * route modes need an administrator (wsl, to find the VM) or nothing special;
 * session mode needs SYSTEM, since only SYSTEM may start programs in other
 * users' sessions (WTSQueryUserToken fails with error 1314 otherwise), so run
 * it from a SYSTEM prompt, e.g. psexec -s.
 *
 * SPDX-License-Identifier: MIT
 */
#define FD_SETSIZE 128
#include "../common/xntsrv-common.h"
#include "../common/installed-processes.h"
#include "../common/displays.h"

#include <winsock2.h>
#include <ws2tcpip.h>
#include <iphlpapi.h>
#include <objbase.h>
#include <userenv.h>
#include <wtsapi32.h>
#include <winternl.h>

#include "../bridge/xntsrv-tls.h"

#include <functional>
#include <map>
#include <set>
#include <vector>

#ifndef AF_HYPERV
#define AF_HYPERV 34
#endif
#define HV_PROTOCOL_RAW 1

struct SockaddrHv {
    ADDRESS_FAMILY Family;
    USHORT Reserved;
    GUID VmId;
    GUID ServiceId;
};

static const xnt::ServiceInfo *g_service;
static SERVICE_STATUS_HANDLE g_status;
static HANDLE g_stop;

static bool g_console; /* running in the foreground: say what happens */

static bool Stopping() { return WaitForSingleObject(g_stop, 0) == WAIT_OBJECT_0; }

static void Log(const std::wstring &text)
{
    if (g_console)
        xnt::ConsoleWrite(STD_OUTPUT_HANDLE, text + L"\n");
}

/* ---- relay ------------------------------------------------------------- */

static bool SendAll(SOCKET s, const char *buf, int len)
{
    while (len > 0) {
        int n = send(s, buf, len, 0);
        if (n <= 0)
            return false;
        buf += n;
        len -= n;
    }
    return true;
}

/* Copy both directions between a and b until both sides have closed. */
static void Relay(SOCKET a, SOCKET b)
{
    static const int kBuf = 65536;
    char *buf = (char *)HeapAlloc(GetProcessHeap(), 0, kBuf);
    bool open[2] = { true, true }; /* still reading from a, from b */

    while (buf && (open[0] || open[1])) {
        fd_set readable;
        FD_ZERO(&readable);
        if (open[0])
            FD_SET(a, &readable);
        if (open[1])
            FD_SET(b, &readable);
        if (select(0, &readable, NULL, NULL, NULL) <= 0)
            break;

        for (int i = 0; i < 2; i++) {
            SOCKET from = i ? b : a, to = i ? a : b;
            if (!open[i] || !FD_ISSET(from, &readable))
                continue;
            int n = recv(from, buf, kBuf, 0);
            if (n <= 0) {
                shutdown(to, SD_SEND); /* pass the end-of-stream on */
                open[i] = false;
            } else if (!SendAll(to, buf, n)) {
                open[0] = open[1] = false;
            }
        }
    }
    if (buf)
        HeapFree(GetProcessHeap(), 0, buf);
}

/* Send each write at once rather than holding small ones back (Nagle's
 * algorithm).  X sends many small messages: held back, an event such as an
 * Expose waits for the other side's delayed acknowledgement, 40 ms on Linux,
 * and every menu or popup feels it.  Only TCP has this; the Hyper-V and
 * VMware sockets do not. */
static void SendAtOnce(SOCKET s)
{
    sockaddr_storage addr = {};
    int len = sizeof addr;
    if (getsockname(s, (sockaddr *)&addr, &len) != 0 || (addr.ss_family != AF_INET && addr.ss_family != AF_INET6))
        return;
    int on = 1;
    setsockopt(s, IPPROTO_TCP, TCP_NODELAY, (const char *)&on, sizeof on);
}

/* A listening socket and the channel its connections belong to. */
struct Listener {
    SOCKET socket;
    const xnt::Channel *channel;
    std::wstring owner; /* WSL: the SID of the user whose VM it listens on */
    unsigned display;   /* without a router: the display its connections go to */
};

struct Accepted {
    SOCKET client;
    const xnt::Channel *channel;
    int display;       /* for an unencrypted connection; -1 refuses it */
    std::wstring from; /* for the log: whose guest, when the route knows */
};

/* Which display a connection accepted on `listener` goes to, or -1 to refuse
 * it.  The router logs why it refuses. */
typedef std::function<int(const Listener &listener)> Router;

/* ---- encrypted connections --------------------------------------------- */

/* The users' keys, by key id, read from their profiles; read again when a
 * guest presents a key id not seen, at most once a second. */
struct UserKey {
    std::wstring sid;
    unsigned char key[XNT_TLS_KEY_LEN];
};
static SRWLOCK g_keysLock = SRWLOCK_INIT;
static std::map<std::string, UserKey> g_keys;
static ULONGLONG g_keysRead;
static SSL_CTX *g_tls; /* NULL: encrypted connections are refused */

/* A user's profile folder, from the registry; empty if unknown. */
static std::wstring ProfileDir(const std::wstring &sid)
{
    wchar_t buf[MAX_PATH];
    DWORD size = sizeof buf;
    std::wstring key = L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\ProfileList\\" + sid;
    if (RegGetValueW(HKEY_LOCAL_MACHINE, key.c_str(), L"ProfileImagePath", RRF_RT_REG_SZ | RRF_RT_REG_EXPAND_SZ, NULL,
                     buf, &size) != ERROR_SUCCESS)
        return L"";
    return buf;
}

/* Exactly XNT_TLS_KEY_LEN bytes from `path`, or false. */
static bool ReadKeyFile(const std::wstring &path, unsigned char *key)
{
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    if (h == INVALID_HANDLE_VALUE)
        return false;
    unsigned char buf[XNT_TLS_KEY_LEN + 1];
    DWORD n = 0;
    bool ok = ReadFile(h, buf, sizeof buf, &n, NULL) && n == XNT_TLS_KEY_LEN;
    CloseHandle(h);
    if (ok)
        CopyMemory(key, buf, XNT_TLS_KEY_LEN);
    SecureZeroMemory(buf, sizeof buf);
    return ok;
}

/* Read the key of every user who has been given a display.  The key lives in
 * %LOCALAPPDATA%\XNTsrv, at its usual place under the profile. */
static void ReadUserKeys()
{
    for (auto &k : g_keys)
        SecureZeroMemory(k.second.key, sizeof k.second.key);
    g_keys.clear();
    HKEY displays = NULL;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, xnt::kDisplaysKey, 0, KEY_QUERY_VALUE | KEY_WOW64_64KEY, &displays) !=
        ERROR_SUCCESS)
        return;
    for (DWORD i = 0;; i++) {
        wchar_t name[256];
        DWORD nameLen = ARRAYSIZE(name);
        LONG rc = RegEnumValueW(displays, i, name, &nameLen, NULL, NULL, NULL, NULL);
        if (rc == ERROR_NO_MORE_ITEMS)
            break;
        if (rc != ERROR_SUCCESS)
            continue;
        std::wstring profile = ProfileDir(name);
        if (profile.empty())
            continue;
        UserKey entry;
        entry.sid = name;
        char id[XNT_TLS_ID_LEN + 1];
        std::wstring path = profile + L"\\AppData\\Local\\" + xnt::kUserDataDir + L"\\" + xnt::kUserKeyFile;
        if (ReadKeyFile(path, entry.key) && xnt_tls_key_id(entry.key, id))
            g_keys[id] = entry;
        SecureZeroMemory(entry.key, sizeof entry.key);
    }
    RegCloseKey(displays);
    g_keysRead = GetTickCount64();
}

static bool FindUserKey(const std::string &id, UserKey *out)
{
    AcquireSRWLockExclusive(&g_keysLock);
    auto it = g_keys.find(id);
    if (it == g_keys.end() && GetTickCount64() - g_keysRead >= 1000) {
        ReadUserKeys();
        it = g_keys.find(id);
    }
    bool found = it != g_keys.end();
    if (found)
        *out = it->second;
    ReleaseSRWLockExclusive(&g_keysLock);
    return found;
}

/* What the handshake found out about the guest. */
struct TlsPeer {
    std::wstring sid;
};

/* TLS asks which key the guest's identity names.  No session (an identity
 * that is not ours, or a key nobody here has) fails the handshake. */
static int FindKey(SSL *ssl, const unsigned char *identity, size_t len, SSL_SESSION **session)
{
    int cipher = 0;
    char id[XNT_TLS_ID_LEN + 1];
    UserKey key;

    *session = NULL;
    if (!xnt_tls_parse_identity(identity, len, &cipher, id) || !FindUserKey(id, &key))
        return 1;
    *session = xnt_tls_session(ssl, key.key, cipher);
    SecureZeroMemory(key.key, sizeof key.key);
    TlsPeer *peer = (TlsPeer *)SSL_get_app_data(ssl);
    if (peer && *session)
        peer->sid = key.sid;
    return 1;
}

/* Set up TLS for the route services, before any connection thread starts. */
static void InitTls()
{
    g_tls = SSL_CTX_new(TLS_server_method());
    if (!g_tls || !xnt_tls_configure(g_tls)) {
        Log(L"cannot set up TLS: encrypted connections will be refused");
        SSL_CTX_free(g_tls);
        g_tls = NULL;
        return;
    }
    SSL_CTX_set_psk_find_session_callback(g_tls, FindKey);
    AcquireSRWLockExclusive(&g_keysLock);
    ReadUserKeys();
    Log(L"encryption: TLS 1.3, " + std::to_wstring(g_keys.size()) + L" user key(s) found");
    ReleaseSRWLockExclusive(&g_keysLock);
}

/* What a route asks of its connections: the DWORD Encryption under the
 * route's settings key (HKLM\SOFTWARE\XNTsrv\WSL or ...\TCP).  Read for
 * every connection, so a change applies at once.  Missing: enforce. */
enum Encryption { kEncryptionDisabled = 0, kEncryptionOptional = 1, kEncryptionEnforced = 2 };

static Encryption RouteEncryption()
{
    const wchar_t *key = lstrcmpW(g_service->mode, L"wsl") == 0 ? xnt::kWslKey : xnt::kTcpKey;
    DWORD value = kEncryptionEnforced, size = sizeof value;
    if (RegGetValueW(HKEY_LOCAL_MACHINE, key, L"Encryption", RRF_RT_REG_DWORD, NULL, &value, &size) != ERROR_SUCCESS ||
        value > kEncryptionEnforced)
        value = kEncryptionEnforced;
    return (Encryption)value;
}

static const wchar_t *EncryptionName(Encryption e)
{
    return e == kEncryptionDisabled ? L"0 (disabled)" : e == kEncryptionOptional ? L"1 (optional)" : L"2 (enforced)";
}

/* The first byte the client sends, without taking it; -1 if none comes in
 * time.  Every client speaks first: X and PulseAudio, and TLS. */
static int FirstByte(SOCKET s)
{
    fd_set readable;
    FD_ZERO(&readable);
    FD_SET(s, &readable);
    timeval wait = { 30, 0 };
    unsigned char b = 0;
    if (select(0, &readable, NULL, NULL, &wait) <= 0 || recv(s, (char *)&b, 1, MSG_PEEK) != 1)
        return -1;
    return b;
}

static bool WaitSocket(SOCKET s, bool forWriting)
{
    fd_set set;
    FD_ZERO(&set);
    FD_SET(s, &set);
    return select(0, forWriting ? NULL : &set, forWriting ? &set : NULL, NULL, NULL) > 0;
}

/* After the handshake, TLS writes its records into memory, and they go to
 * the client in one send: one call for a whole read's worth of records rather
 * than one per 16 KB record.  Sends all of it on the non-blocking socket s. */
static bool FlushOut(BIO *out, SOCKET s)
{
    char *data = NULL;
    long len = BIO_get_mem_data(out, &data);
    while (len > 0) {
        int n = send(s, data, len > 0x40000000 ? 0x40000000 : (int)len, 0);
        if (n > 0) {
            data += n;
            len -= n;
        } else if (n < 0 && WSAGetLastError() == WSAEWOULDBLOCK) {
            if (!WaitSocket(s, true))
                return false;
        } else {
            return false;
        }
    }
    (void)BIO_reset(out);
    return true;
}

static bool TlsWriteAll(SSL *ssl, BIO *out, SOCKET s, const char *buf, int len)
{
    while (len > 0) {
        int n = SSL_write(ssl, buf, len);
        if (n <= 0)
            return false; /* writing to memory cannot be told to wait */
        buf += n;
        len -= n;
    }
    return FlushOut(out, s);
}

/* Relay() for an encrypted client: decrypt what it sends to `server`, and
 * encrypt what comes back.  Decrypted records are gathered up to a buffer's
 * worth and handed on in one send, as Relay() would. */
static void RelayTls(SSL *ssl, SOCKET client, SOCKET server)
{
    static const int kBuf = 65536;
    char *buf = (char *)HeapAlloc(GetProcessHeap(), 0, kBuf);
    bool open[2] = { true, true }; /* still reading from the client, from the server */
    u_long nonBlocking = 1;
    BIO *out = BIO_new(BIO_s_mem());

    if (!out) {
        HeapFree(GetProcessHeap(), 0, buf);
        return;
    }
    SSL_set0_wbio(ssl, out);
    ioctlsocket(client, FIONBIO, &nonBlocking);
    while (buf && (open[0] || open[1])) {
        /* Hand on everything TLS has decrypted or can read now. */
        while (open[0]) {
            int filled = 0, err = SSL_ERROR_NONE;
            while (filled < kBuf) {
                int n = SSL_read(ssl, buf + filled, kBuf - filled);
                if (n <= 0) {
                    err = SSL_get_error(ssl, n);
                    break;
                }
                filled += n;
            }
            if (filled > 0 && !SendAll(server, buf, filled)) {
                open[0] = open[1] = false;
                break;
            }
            if (err == SSL_ERROR_NONE)
                continue; /* the buffer filled: there may be more */
            if (err == SSL_ERROR_WANT_READ)
                break;
            shutdown(server, SD_SEND); /* the client ended: pass it on */
            open[0] = false;
        }
        /* Reading can make TLS answer (a key update, say). */
        if (!FlushOut(out, client))
            break;
        if (!open[0] && !open[1])
            break;

        fd_set readable;
        FD_ZERO(&readable);
        if (open[0])
            FD_SET(client, &readable);
        if (open[1])
            FD_SET(server, &readable);
        if (select(0, &readable, NULL, NULL, NULL) <= 0)
            break;
        if (open[1] && FD_ISSET(server, &readable)) {
            int n = recv(server, buf, kBuf, 0);
            if (n <= 0) {
                SSL_shutdown(ssl); /* TLS's end-of-stream; reading goes on */
                FlushOut(out, client);
                open[1] = false;
            } else if (!TlsWriteAll(ssl, out, client, buf, n)) {
                open[0] = open[1] = false;
            }
        }
        /* The client's data is read at the top of the loop. */
    }
    if (buf)
        HeapFree(GetProcessHeap(), 0, buf);
}

/* Thread: find out whether the client encrypts, connect it to its channel's
 * local port for the right display, and relay. */
static DWORD WINAPI Connection(LPVOID param)
{
    Accepted *accepted = (Accepted *)param;
    SOCKET client = accepted->client;
    const xnt::Channel &channel = *accepted->channel;
    int display = accepted->display;
    std::wstring from = accepted->from;
    delete accepted;
    SendAtOnce(client);

    int first = FirstByte(client);
    SSL *ssl = NULL;
    TlsPeer peer;
    if (first < 0) {
        closesocket(client);
        return 0;
    }
    /* The WSL route carries sound unless its Audio value is 0 (the TCP route
     * has no sound listeners unless its own Audio value is 1). */
    if (&channel == &xnt::kAudioChannel && lstrcmpW(g_service->mode, L"wsl") == 0) {
        DWORD audio = 1, size = sizeof audio;
        if (RegGetValueW(HKEY_LOCAL_MACHINE, xnt::kWslKey, L"Audio", RRF_RT_REG_DWORD, NULL, &audio, &size) ==
                ERROR_SUCCESS &&
            audio == 0) {
            Log(L"sound connection refused: WSL\\Audio is 0");
            closesocket(client);
            return 0;
        }
    }
    Encryption encryption = RouteEncryption();
    std::wstring setting = std::wstring(lstrcmpW(g_service->mode, L"wsl") == 0 ? L"WSL" : L"TCP") +
                           L"\\Encryption is " + EncryptionName(encryption);
    if (first == 0x16 && encryption == kEncryptionDisabled) {
        Log(std::wstring(L"encrypted connection for ") + channel.name + L" refused: " + setting);
        closesocket(client);
        return 0;
    }
    if (first != 0x16 && encryption == kEncryptionEnforced) {
        Log(std::wstring(L"unencrypted connection for ") + channel.name + (from.empty() ? L"" : L" from " + from) +
            L" refused: " + setting + L"; the guest's bridge needs the Windows user's user-key");
        closesocket(client);
        return 0;
    }
    if (first == 0x16) {
        /* TLS: the key decides whose display this is. */
        DWORD timeout = 30000;
        setsockopt(client, SOL_SOCKET, SO_RCVTIMEO, (const char *)&timeout, sizeof timeout);
        ssl = g_tls ? SSL_new(g_tls) : NULL;
        if (ssl) {
            SSL_set_app_data(ssl, &peer);
            SSL_set_fd(ssl, (int)client);
        }
        if (!ssl || SSL_accept(ssl) != 1 || peer.sid.empty()) {
            Log(std::wstring(L"encrypted connection for ") + channel.name +
                L" refused: its key is no user's here, or the handshake failed");
            SSL_free(ssl);
            closesocket(client);
            return 0;
        }
        timeout = 0;
        setsockopt(client, SOL_SOCKET, SO_RCVTIMEO, (const char *)&timeout, sizeof timeout);
        display = xnt::DisplayForUser(peer.sid);
        std::wstring group;
        for (const char *c = xnt_tls_group(ssl); *c; c++)
            group += (wchar_t)*c;
        from = L"user " + peer.sid + L"'s guest, encrypted (" + group + L")";
        if (display < 0) {
            Log(L"connection from " + from + L" refused: that user has no display, and :0 is someone else's");
            SSL_free(ssl);
            closesocket(client);
            return 0;
        }
    } else if (display < 0) {
        Log(std::wstring(L"unencrypted connection for ") + channel.name + (from.empty() ? L"" : L" from " + from) +
            L" refused: no display for it");
        closesocket(client);
        return 0;
    } else if (from.empty()) {
        from = L"a guest, unencrypted";
    } else {
        from += L", unencrypted";
    }
    unsigned port = channel.localPort + (unsigned)display;

    sockaddr_in addr = {};
    addr.sin_family = AF_INET;
    addr.sin_port = htons((u_short)port);
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    std::wstring where = std::wstring(channel.name) + L" (127.0.0.1:" + std::to_wstring(port) + L")";

    SOCKET server = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (server != INVALID_SOCKET && connect(server, (sockaddr *)&addr, sizeof addr) == 0) {
        SendAtOnce(server);
        Log(L"connection from " + from + L", relaying to " + where);
        if (ssl)
            RelayTls(ssl, client, server);
        else
            Relay(client, server);
        Log(L"connection to " + where + L" closed");
    } else {
        Log(L"connection from " + from + L", but nothing answers for " + where);
    }
    /* If no server is running, the client simply sees the connection close. */
    if (server != INVALID_SOCKET)
        closesocket(server);
    SSL_free(ssl);
    closesocket(client);
    return 0;
}

/* Accept on the given listeners for a few seconds, handing each connection to
 * its own thread.  An unencrypted one is relayed to the display `route` picks
 * for it (without a router, the listener's own display), an encrypted one to
 * its key's user's.  Returns false if a listener failed and should be rebuilt. */
static bool AcceptFor(const std::vector<Listener> &listeners, DWORD milliseconds, const Router &route = nullptr)
{
    ULONGLONG until = GetTickCount64() + milliseconds;

    while (!Stopping() && GetTickCount64() < until) {
        fd_set readable;
        timeval wait = { 0, 500000 };
        FD_ZERO(&readable);
        for (const Listener &l : listeners)
            FD_SET(l.socket, &readable);
        if (select(0, &readable, NULL, NULL, &wait) <= 0)
            continue;
        for (const Listener &l : listeners) {
            if (!FD_ISSET(l.socket, &readable))
                continue;
            SOCKET client = accept(l.socket, NULL, NULL);
            if (client == INVALID_SOCKET)
                return false;
            int display = route ? route(l) : (int)l.display;
            std::wstring from = l.owner.empty() ? L"" : L"user " + l.owner + L"'s WSL";
            Accepted *accepted = new Accepted{ client, l.channel, display, from };
            HANDLE thread = CreateThread(NULL, 0, Connection, accepted, 0, NULL);
            if (thread) {
                CloseHandle(thread);
            } else {
                delete accepted;
                closesocket(client);
            }
        }
    }
    return true;
}

static void CloseAll(std::vector<Listener> *listeners)
{
    for (const Listener &l : *listeners)
        closesocket(l.socket);
    listeners->clear();
}

/* ---- wsl mode ---------------------------------------------------------- */

/* Each Windows user has a WSL VM of their own, and a VM's connections only
 * reach listeners bound to that VM.  WSL's wslhost.exe and wslrelay.exe run
 * as the VM's user and name it on their command lines (--vm-id {...}), so the
 * service watches for them, listens on each VM it finds, and sends that VM's
 * connections to its user's display.  A standard user can find neither
 * another user's VM ID nor its listeners, so cannot take their connections. */

/* A process's command line (Windows 8.1 and later), or empty. */
static std::wstring ProcessCommandLine(HANDLE process)
{
    typedef NTSTATUS(NTAPI * QueryFn)(HANDLE, ULONG, PVOID, ULONG, PULONG);
    static QueryFn query = (QueryFn)(void *)GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtQueryInformationProcess");
    const ULONG kProcessCommandLineInformation = 60;
    ULONG size = 0;

    if (!query)
        return L"";
    query(process, kProcessCommandLineInformation, NULL, 0, &size);
    if (!size)
        return L"";
    std::vector<BYTE> buf(size);
    if (query(process, kProcessCommandLineInformation, buf.data(), size, &size) < 0)
        return L"";
    const UNICODE_STRING *text = (const UNICODE_STRING *)buf.data();
    return std::wstring(text->Buffer, text->Length / sizeof(wchar_t));
}

static std::wstring Lower(std::wstring s)
{
    CharLowerBuffW(&s[0], (DWORD)s.size());
    return s;
}

/* True if `path` is WSL's own program: in WSL's folder under Program Files,
 * or in System32 for the WSL that comes with Windows.  Users cannot put
 * programs there, so a look-alike started from elsewhere is not believed. */
static bool IsWslProgram(const std::wstring &path)
{
    wchar_t buf[MAX_PATH];
    std::wstring p = Lower(path);
    for (const wchar_t *dir : { L"%ProgramFiles%\\WSL\\", L"%SystemRoot%\\System32\\" }) {
        DWORD n = ExpandEnvironmentStringsW(dir, buf, ARRAYSIZE(buf));
        if (n && n <= ARRAYSIZE(buf)) {
            std::wstring d = Lower(buf);
            if (p.compare(0, d.size(), d) == 0 && p.find(L'\\', d.size()) == std::wstring::npos)
                return true;
        }
    }
    return false;
}

/* The WSL VMs running now, each with the SIDs of the users whose WSL
 * programs name it (one, unless something is wrong). */
static std::map<std::wstring, std::set<std::wstring>> RunningWslVms()
{
    std::map<std::wstring, std::set<std::wstring>> vms;
    HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    PROCESSENTRY32W entry = {};
    entry.dwSize = sizeof entry;

    for (BOOL more = snapshot != INVALID_HANDLE_VALUE && Process32FirstW(snapshot, &entry); more;
         more = Process32NextW(snapshot, &entry)) {
        if (_wcsicmp(entry.szExeFile, L"wslhost.exe") != 0 && _wcsicmp(entry.szExeFile, L"wslrelay.exe") != 0)
            continue;
        HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, entry.th32ProcessID);
        if (!process)
            continue;
        wchar_t path[MAX_PATH * 2];
        DWORD len = ARRAYSIZE(path);
        HANDLE token = NULL;
        if (QueryFullProcessImageNameW(process, 0, path, &len) && IsWslProgram(std::wstring(path, len))) {
            std::wstring line = Lower(ProcessCommandLine(process));
            size_t at = line.find(L"--vm-id {");
            if (at != std::wstring::npos && at + 9 + 37 <= line.size() && line[at + 9 + 36] == L'}' &&
                OpenProcessToken(process, TOKEN_QUERY, &token)) {
                std::wstring vm = line.substr(at + 8, 38); /* {........-....-....-....-............} */
                std::wstring sid = xnt::TokenUserSid(token);
                if (xnt::IsGuid(vm) && !sid.empty())
                    vms[vm].insert(sid);
                CloseHandle(token);
            }
        }
        CloseHandle(process);
    }
    if (snapshot != INVALID_HANDLE_VALUE)
        CloseHandle(snapshot);
    return vms;
}

static SOCKET ListenOnVm(const std::wstring &vmId, unsigned vsockPort)
{
    SockaddrHv addr = {};
    addr.Family = AF_HYPERV;
    /* The Linux side addresses a Hyper-V socket by vsock port; Windows sees
     * that port as the first field of this well-known service ID template. */
    if (FAILED(CLSIDFromString(xnt::kHvSocketTemplate, &addr.ServiceId)) ||
        FAILED(CLSIDFromString(vmId.c_str(), &addr.VmId)))
        return INVALID_SOCKET;
    addr.ServiceId.Data1 = vsockPort;

    SOCKET s = socket(AF_HYPERV, SOCK_STREAM, HV_PROTOCOL_RAW);
    if (s == INVALID_SOCKET)
        return s;
    if (bind(s, (sockaddr *)&addr, sizeof addr) != 0 || listen(s, SOMAXCONN) != 0) {
        closesocket(s);
        return INVALID_SOCKET;
    }
    return s;
}

/* Router for the WSL service's unencrypted connections: the display of the
 * user whose VM it is (-1 if they have none, and :0 is someone else's). */
static int RouteWsl(const Listener &l)
{
    return xnt::DisplayForUser(l.owner);
}

static void ServeWsl()
{
    /* Per VM: its user and the listeners on it. */
    struct Vm {
        std::wstring owner;
        std::vector<Listener> listeners;
    };
    std::map<std::wstring, Vm> bound;

    while (!Stopping()) {
        std::map<std::wstring, std::set<std::wstring>> running = RunningWslVms();

        /* VMs that are gone (WSL shut down or restarted), or whose user
         * changed: stop listening on them. */
        for (auto it = bound.begin(); it != bound.end();) {
            auto now = running.find(it->first);
            if (now == running.end() || now->second.size() != 1 || *now->second.begin() != it->second.owner) {
                Log(L"WSL VM " + it->first + L" is gone; no longer listening on it");
                CloseAll(&it->second.listeners);
                it = bound.erase(it);
            } else {
                ++it;
            }
        }

        /* New VMs: listen on every channel's port of each.  A channel that
         * fails is logged and left out; X is the one that matters. */
        for (const auto &vm : running) {
            if (bound.count(vm.first))
                continue;
            if (vm.second.size() != 1) {
                Log(L"WSL VM " + vm.first + L" is named by more than one user's programs; not listening on it");
                continue;
            }
            Vm entry{ *vm.second.begin(), {} };
            for (const xnt::Channel &channel : xnt::kChannels) {
                SOCKET s = ListenOnVm(vm.first, channel.vsockPort);
                if (s != INVALID_SOCKET)
                    entry.listeners.push_back({ s, &channel, entry.owner, 0 });
                else
                    Log(std::wstring(L"cannot listen for ") + channel.name + L" on Hyper-V socket port " +
                        std::to_wstring(channel.vsockPort) + L" of " + vm.first + L" (error " +
                        std::to_wstring(WSAGetLastError()) + L")");
            }
            if (!entry.listeners.empty()) {
                Log(L"listening on WSL VM " + vm.first + L" of user " + entry.owner);
                bound[vm.first] = entry;
            }
        }

        std::vector<Listener> all;
        for (const auto &vm : bound)
            all.insert(all.end(), vm.second.listeners.begin(), vm.second.listeners.end());
        if (all.empty()) {
            WaitForSingleObject(g_stop, 3000);
        } else if (!AcceptFor(all, 3000, RouteWsl)) {
            /* A listener failed: start over on every VM. */
            for (auto &vm : bound)
                CloseAll(&vm.second.listeners);
            bound.clear();
        }
    }
    for (auto &vm : bound)
        CloseAll(&vm.second.listeners);
}

/* ---- vmware mode ------------------------------------------------------- */

/* Switched off: broken.  On the one machine tried (VMware Workstation, Ubuntu
 * 24.04 guest) the guest's connection fails with EINVAL and its kernel logs
 * "Could not attach to queue pair with -10".  Before switching it back on,
 * find out which VMware Workstation and Player versions, VMCI driver versions,
 * Windows builds and guest kernels it works with (TODO item 10), and put
 * XNTsrvVMware back in xnt::kServices.  VMware guests use the tcp mode
 * meanwhile. */
#if 0

/* VMware's socket family has no fixed number: its driver, installed with
 * Workstation or Player, hands it out through a device.  Returns -1 when the
 * driver is not there.  The device name, control code and address layout are
 * VMware's published interface (vmci_sockets.h). */
static int VmciAddressFamily()
{
    const DWORD kGetAfValue = 0x81032068;
    unsigned value = (unsigned)-1;
    HANDLE device = CreateFileW(L"\\\\.\\VMCI", GENERIC_READ, 0, NULL, OPEN_EXISTING, FILE_FLAG_OVERLAPPED, NULL);

    if (device == INVALID_HANDLE_VALUE)
        return -1;
    OVERLAPPED ov = {};
    DWORD n = 0;
    ov.hEvent = CreateEventW(NULL, TRUE, FALSE, NULL);
    if (!DeviceIoControl(device, kGetAfValue, &value, sizeof value, &value, sizeof value, &n, &ov) &&
        (GetLastError() != ERROR_IO_PENDING || !GetOverlappedResult(device, &ov, &n, TRUE)))
        value = (unsigned)-1;
    if (ov.hEvent)
        CloseHandle(ov.hEvent);
    CloseHandle(device);
    return (int)value;
}

struct SockaddrVm {
    unsigned short family;
    unsigned short reserved;
    unsigned int port;
    unsigned int cid;
    unsigned char zero[4];
};

static SOCKET ListenOnVmci(int family, unsigned port)
{
    SockaddrVm addr = {};
    addr.family = (unsigned short)family;
    addr.port = port;
    addr.cid = (unsigned int)-1; /* any: guests address the host as CID 2 */

    SOCKET s = socket(family, SOCK_STREAM, 0);
    if (s == INVALID_SOCKET) {
        Log(L"cannot create a VMware socket (family " + std::to_wstring(family) + L", error " +
            std::to_wstring(WSAGetLastError()) + L")");
        return s;
    }
    if (bind(s, (sockaddr *)&addr, sizeof addr) != 0 || listen(s, SOMAXCONN) != 0) {
        Log(L"cannot listen on VMware socket port " + std::to_wstring(port) + L" (error " +
            std::to_wstring(WSAGetLastError()) + L")");
        closesocket(s);
        return INVALID_SOCKET;
    }
    Log(L"listening on VMware socket port " + std::to_wstring(port) + L" (family " + std::to_wstring(family) + L")");
    return s;
}

static void ServeVmware()
{
    std::vector<Listener> listeners;

    while (!Stopping()) {
        if (listeners.empty()) {
            int family = VmciAddressFamily();
            if (family < 0)
                Log(L"VMware's socket driver is not available on this computer");
            else
                for (const xnt::Channel &channel : xnt::kChannels) {
                    SOCKET s = ListenOnVmci(family, channel.vsockPort);
                    if (s != INVALID_SOCKET)
                        listeners.push_back({ s, &channel, L"", 0 });
                }
        }
        if (listeners.empty()) {
            /* No VMware driver, or it is not ready yet: look again later. */
            WaitForSingleObject(g_stop, 5000);
        } else if (!AcceptFor(listeners, 3000)) {
            CloseAll(&listeners);
        }
    }
    CloseAll(&listeners);
}
#endif /* vmware mode */

/* ---- tcp mode ---------------------------------------------------------- */

struct TcpListener {
    std::wstring address; /* as text, the key for matching */
    Listener listener;
};

/* Audio goes over the network only when the administrator asked for it. */
static bool TcpCarriesAudio()
{
    DWORD value = 0, size = sizeof value;
    return RegGetValueW(HKEY_LOCAL_MACHINE, xnt::kTcpKey, L"Audio", RRF_RT_REG_DWORD, NULL, &value, &size) ==
               ERROR_SUCCESS &&
           value == 1;
}

/* The optional allow-list: addresses or adapter names, one per line of a
 * REG_MULTI_SZ.  Empty means every network address of this computer. */
static std::vector<std::wstring> ReadListenFilter()
{
    std::vector<std::wstring> entries;
    wchar_t buf[4096];
    DWORD size = sizeof buf - 2 * sizeof(wchar_t);

    ZeroMemory(buf, sizeof buf);
    if (RegGetValueW(HKEY_LOCAL_MACHINE, xnt::kTcpKey, L"Listen", RRF_RT_REG_MULTI_SZ, NULL, buf, &size) == ERROR_SUCCESS)
        for (const wchar_t *p = buf; *p; p += lstrlenW(p) + 1)
            entries.push_back(p);
    return entries;
}

static bool Listed(const std::vector<std::wstring> &filter, const std::wstring &value)
{
    for (const std::wstring &entry : filter)
        if (lstrcmpiW(entry.c_str(), value.c_str()) == 0)
            return true;
    return false;
}

/* The displays the TCP service serves: :0, and every display given to a
 * user.  A guest picks its user's with DISPLAY=host:N. */
static std::vector<unsigned> TcpDisplays()
{
    std::vector<bool> given(xnt::kMaxDisplay + 1, false);
    given[0] = true;
    HKEY key = NULL;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, xnt::kDisplaysKey, 0, KEY_QUERY_VALUE | KEY_WOW64_64KEY, &key) ==
        ERROR_SUCCESS) {
        for (DWORD i = 0;; i++) {
            wchar_t name[256];
            DWORD nameLen = ARRAYSIZE(name), type = 0, value = 0, size = sizeof value;
            LONG rc = RegEnumValueW(key, i, name, &nameLen, NULL, &type, (BYTE *)&value, &size);
            if (rc == ERROR_NO_MORE_ITEMS)
                break;
            if (rc == ERROR_SUCCESS && type == REG_DWORD && value <= xnt::kMaxDisplay)
                given[value] = true;
        }
        RegCloseKey(key);
    }
    std::vector<unsigned> displays;
    for (unsigned n = 0; n <= xnt::kMaxDisplay; n++)
        if (given[n])
            displays.push_back(n);
    return displays;
}

/* Bring `listeners` in line with the addresses this computer has right now,
 * and the displays users have been given. */
static void SyncTcpListeners(std::vector<TcpListener> *listeners)
{
    std::vector<std::wstring> filter = ReadListenFilter();
    std::vector<unsigned> displays = TcpDisplays();
    std::vector<const xnt::Channel *> channels = { &xnt::kXChannel };
    if (TcpCarriesAudio())
        channels.push_back(&xnt::kAudioChannel);
    /* What each address gets: every channel, for every display. */
    struct TcpTarget {
        const xnt::Channel *channel;
        unsigned display;
    };
    std::vector<TcpTarget> targets;
    for (const xnt::Channel *channel : channels)
        for (unsigned display : displays)
            targets.push_back({ channel, display });
    std::vector<std::wstring> present;
    ULONG size = 64 * 1024;
    std::vector<BYTE> buf(size);
    IP_ADAPTER_ADDRESSES *adapters = (IP_ADAPTER_ADDRESSES *)buf.data();
    const ULONG flags = GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER;

    if (GetAdaptersAddresses(AF_UNSPEC, flags, NULL, adapters, &size) == ERROR_BUFFER_OVERFLOW) {
        buf.resize(size);
        adapters = (IP_ADAPTER_ADDRESSES *)buf.data();
        if (GetAdaptersAddresses(AF_UNSPEC, flags, NULL, adapters, &size) != NO_ERROR)
            adapters = NULL;
    }

    for (IP_ADAPTER_ADDRESSES *a = adapters; a; a = a->Next) {
        /* Loopback belongs to the X server itself. */
        if (a->OperStatus != IfOperStatusUp || a->IfType == IF_TYPE_SOFTWARE_LOOPBACK)
            continue;
        for (IP_ADAPTER_UNICAST_ADDRESS *u = a->FirstUnicastAddress; u; u = u->Next) {
            sockaddr_storage addr = {};
            int len = u->Address.iSockaddrLength;
            wchar_t text[INET6_ADDRSTRLEN] = L"";

            if (len > (int)sizeof addr)
                continue;
            CopyMemory(&addr, u->Address.lpSockaddr, (size_t)len);
            if (addr.ss_family == AF_INET) {
                InetNtopW(AF_INET, &((sockaddr_in *)&addr)->sin_addr, text, ARRAYSIZE(text));
            } else if (addr.ss_family == AF_INET6) {
                sockaddr_in6 *in6 = (sockaddr_in6 *)&addr;
                if (IN6_IS_ADDR_LINKLOCAL(&in6->sin6_addr))
                    continue;
                InetNtopW(AF_INET6, &in6->sin6_addr, text, ARRAYSIZE(text));
            } else {
                continue;
            }
            if (!filter.empty() && !Listed(filter, text) && !Listed(filter, a->FriendlyName))
                continue;

            for (const TcpTarget &target : targets) {
                const xnt::Channel *channel = target.channel;
                unsigned display = target.display;
                /* One listener per address, channel and display, keyed by all three. */
                std::wstring key = std::wstring(text) + L" " + channel->name + L" :" + std::to_wstring(display);
                present.push_back(key);
                if (listeners->size() >= FD_SETSIZE - 1)
                    continue;

                bool have = false;
                for (const TcpListener &l : *listeners)
                    have = have || l.address == key;
                if (have)
                    continue;

                u_short port = htons((u_short)(channel->localPort + display));
                if (addr.ss_family == AF_INET)
                    ((sockaddr_in *)&addr)->sin_port = port;
                else
                    ((sockaddr_in6 *)&addr)->sin6_port = port;

                /* The stock X server holds its port on every address with
                 * SO_REUSEADDR set; binding one specific address the same way
                 * coexists with it and takes that address's connections. */
                SOCKET s = socket(addr.ss_family, SOCK_STREAM, IPPROTO_TCP);
                int on = 1;
                if (s == INVALID_SOCKET)
                    continue;
                setsockopt(s, SOL_SOCKET, SO_REUSEADDR, (const char *)&on, sizeof on);
                if (addr.ss_family == AF_INET6)
                    setsockopt(s, IPPROTO_IPV6, IPV6_V6ONLY, (const char *)&on, sizeof on);
                if (bind(s, (sockaddr *)&addr, len) == 0 && listen(s, SOMAXCONN) == 0)
                    listeners->push_back({ key, { s, channel, L"", display } });
                else
                    closesocket(s);
            }
        }
    }

    /* Drop listeners whose address has gone or is no longer allowed. */
    for (size_t i = listeners->size(); i-- > 0;) {
        bool keep = false;
        for (const std::wstring &p : present)
            keep = keep || p == (*listeners)[i].address;
        if (!keep) {
            closesocket((*listeners)[i].listener.socket);
            listeners->erase(listeners->begin() + (ptrdiff_t)i);
        }
    }
}

static void ServeTcp()
{
    std::vector<TcpListener> listeners;

    while (!Stopping()) {
        SyncTcpListeners(&listeners);

        std::vector<Listener> sockets;
        for (const TcpListener &l : listeners)
            sockets.push_back(l.listener);

        if (sockets.empty()) {
            WaitForSingleObject(g_stop, 3000);
        } else if (!AcceptFor(sockets, 3000)) {
            for (const TcpListener &l : listeners)
                closesocket(l.listener.socket);
            listeners.clear();
        }
    }
    for (const TcpListener &l : listeners)
        closesocket(l.listener.socket);
}

/* ---- session mode ------------------------------------------------------ */

/* The service owns the servers it starts.  Each login session gets a
 * supervisor thread, which starts the launcher (xntsrvw.exe --wait) as that
 * session's user inside a job object, waits for it, and starts it again if
 * it ends.  Everything the launcher starts (the X server, the appearance
 * helper, the audio server) is in the same job, so ending the job ends all of
 * it: when the service stops, and when the user logs off.  The servers run
 * without a tray icon, since the service decides when they end. */

struct SessionServer {
    DWORD session;
    HANDLE ended; /* set at logoff */
};

static CRITICAL_SECTION g_sessionsLock;
static CRITICAL_SECTION g_displaysLock; /* around giving users their displays */
static std::map<DWORD, SessionServer *> g_sessions;
static LONG g_supervisors;   /* supervisor threads still running */
static HANDLE g_noSupervisors; /* set when that count is zero */

/* True if an XNTsrv server from this installation already runs in `session`,
 * started by someone else (the Start menu shortcut, say).  It is left alone. */
static bool ServerRunningInSession(DWORD session)
{
    bool found = false;
    xnt::ForEachInstalledProcess({ L"xntsrv-server.exe" }, 0, [&](const PROCESSENTRY32W &entry, HANDLE) {
        DWORD in = 0;
        found = ProcessIdToSessionId(entry.th32ProcessID, &in) && in == session;
        return !found;
    });
    return found;
}

/* Start the launcher in one session, as that session's user, suspended until
 * it is in a new job.  Returns the job, with the launcher's process handle in
 * *launcher, or NULL. */
static HANDLE StartLauncher(DWORD session, HANDLE *launcher)
{
    HANDLE token = NULL;
    /* Fails for sessions nobody is logged in to, such as the services' own. */
    if (!WTSQueryUserToken(session, &token)) {
        Log(L"session " + std::to_wstring(session) + L": no logged-in user (error " +
            std::to_wstring(GetLastError()) + L")");
        return NULL;
    }

    std::wstring dir = xnt::ProgramDir();
    std::wstring exe = dir + L"\\xntsrvw.exe";
    std::wstring command = L"\"" + exe + L"\" --no-tray --wait";

    /* Each user has a display of their own, so that several users' servers
     * can run at once.  Without one (the registry refused, or all are taken)
     * the launcher falls back to its default, display 0. */
    std::wstring sid = xnt::TokenUserSid(token);
    EnterCriticalSection(&g_displaysLock);
    int display = xnt::AssignUserDisplay(sid);
    LeaveCriticalSection(&g_displaysLock);
    if (display >= 0)
        command += L" --display=" + std::to_wstring(display);
    else
        Log(L"session " + std::to_wstring(session) + L": no display could be given to " +
            (sid.empty() ? std::wstring(L"its user") : sid) + L"; using the default");
    wchar_t desktop[] = L"winsta0\\default";
    STARTUPINFOW si = {};
    PROCESS_INFORMATION pi = {};
    void *environment = NULL;
    HANDLE job = CreateJobObjectW(NULL, NULL);
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits = {};

    /* If the service itself dies, its servers go with it. */
    limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    if (job && !SetInformationJobObject(job, JobObjectExtendedLimitInformation, &limits, sizeof limits)) {
        CloseHandle(job);
        job = NULL;
    }

    si.cb = sizeof si;
    si.lpDesktop = desktop;
    /* The user's own environment, so the server finds their profile folders. */
    CreateEnvironmentBlock(&environment, token, FALSE);

    /* For an administrator this is the ordinary, unelevated token. */
    if (job && CreateProcessAsUserW(token, exe.c_str(), &command[0], NULL, NULL, FALSE,
                                    CREATE_UNICODE_ENVIRONMENT | CREATE_SUSPENDED, environment, dir.c_str(), &si,
                                    &pi)) {
        if (AssignProcessToJobObject(job, pi.hProcess)) {
            ResumeThread(pi.hThread);
            *launcher = pi.hProcess;
            Log(L"session " + std::to_wstring(session) + L": started " + exe +
                (display >= 0 ? L" for display :" + std::to_wstring(display) : std::wstring()));
        } else {
            Log(L"session " + std::to_wstring(session) + L": cannot put the server in a job (error " +
                std::to_wstring(GetLastError()) + L")");
            TerminateProcess(pi.hProcess, 1);
            CloseHandle(pi.hProcess);
            CloseHandle(job);
            job = NULL;
        }
        CloseHandle(pi.hThread);
    } else {
        Log(L"session " + std::to_wstring(session) + L": cannot start " + exe + L" (error " +
            std::to_wstring(GetLastError()) + L")");
        if (job)
            CloseHandle(job);
        job = NULL;
    }
    if (environment)
        DestroyEnvironmentBlock(environment);
    CloseHandle(token);
    return job;
}

/* Thread: keep one session's server running until the service stops or the
 * user logs off. */
static DWORD WINAPI Supervise(LPVOID param)
{
    SessionServer *s = (SessionServer *)param;
    std::wstring name = L"session " + std::to_wstring(s->session);
    DWORD delay = 2000; /* before starting again; grows while the server keeps failing at once */

    while (!Stopping() && WaitForSingleObject(s->ended, 0) != WAIT_OBJECT_0) {
        HANDLE launcher = NULL;
        HANDLE job = StartLauncher(s->session, &launcher);
        if (!job)
            break;

        ULONGLONG started = GetTickCount64();
        HANDLE waits[] = { launcher, g_stop, s->ended };
        DWORD which = WaitForMultipleObjects(3, waits, FALSE, INFINITE);
        if (which == WAIT_OBJECT_0) {
            DWORD code = 0;
            GetExitCodeProcess(launcher, &code);
            Log(name + L": the server ended (exit code " + xnt::Hex(code) + L")");
        }
        /* The server, the helpers and anything else left in the job. */
        TerminateJobObject(job, 1);
        CloseHandle(launcher);
        CloseHandle(job);
        if (which != WAIT_OBJECT_0)
            break;

        /* A server that failed at once (its display taken, say) is not
         * started again in a tight loop. */
        delay = GetTickCount64() - started < 10000 ? (delay * 2 > 60000 ? 60000 : delay * 2) : 2000;
        HANDLE pauses[] = { g_stop, s->ended };
        if (WaitForMultipleObjects(2, pauses, FALSE, delay) != WAIT_TIMEOUT)
            break;
        Log(name + L": starting the server again");
    }

    EnterCriticalSection(&g_sessionsLock);
    g_sessions.erase(s->session);
    LeaveCriticalSection(&g_sessionsLock);
    CloseHandle(s->ended);
    delete s;
    if (InterlockedDecrement(&g_supervisors) == 0)
        SetEvent(g_noSupervisors);
    return 0;
}

/* Take charge of one session's server, unless the service already has, or
 * one is already running there that it did not start. */
static DWORD WINAPI StartServerInSession(LPVOID param)
{
    DWORD session = (DWORD)(UINT_PTR)param;

    EnterCriticalSection(&g_sessionsLock);
    bool have = g_sessions.count(session) != 0 || Stopping();
    if (!have && ServerRunningInSession(session)) {
        Log(L"session " + std::to_wstring(session) + L": an XNTsrv server is already running there; left alone");
        have = true;
    }
    if (!have) {
        SessionServer *s = new SessionServer{ session, CreateEventW(NULL, TRUE, FALSE, NULL) };
        g_sessions[session] = s;
        if (InterlockedIncrement(&g_supervisors) == 1)
            ResetEvent(g_noSupervisors);
        HANDLE thread = CreateThread(NULL, 0, Supervise, s, 0, NULL);
        if (thread) {
            CloseHandle(thread);
        } else {
            g_sessions.erase(session);
            CloseHandle(s->ended);
            delete s;
            if (InterlockedDecrement(&g_supervisors) == 0)
                SetEvent(g_noSupervisors);
        }
    }
    LeaveCriticalSection(&g_sessionsLock);
    return 0;
}

/* The user of `session` logged off: end their server. */
static DWORD WINAPI EndServerInSession(LPVOID param)
{
    DWORD session = (DWORD)(UINT_PTR)param;

    EnterCriticalSection(&g_sessionsLock);
    auto it = g_sessions.find(session);
    if (it != g_sessions.end())
        SetEvent(it->second->ended);
    LeaveCriticalSection(&g_sessionsLock);
    return 0;
}

static void ServeSession()
{
    InitializeCriticalSection(&g_sessionsLock);
    InitializeCriticalSection(&g_displaysLock);
    g_noSupervisors = CreateEventW(NULL, TRUE, TRUE, NULL);

    /* Users who are already logged in.  Later logins and logoffs arrive
     * through the service control handler. */
    WTS_SESSION_INFOW *sessions = NULL;
    DWORD count = 0;

    if (WTSEnumerateSessionsW(WTS_CURRENT_SERVER_HANDLE, 0, 1, &sessions, &count)) {
        for (DWORD i = 0; i < count; i++)
            StartServerInSession((LPVOID)(UINT_PTR)sessions[i].SessionId);
        WTSFreeMemory(sessions);
    }
    WaitForSingleObject(g_stop, INFINITE);
    /* Each supervisor ends its server's job on the way out. */
    WaitForSingleObject(g_noSupervisors, 10000);
}

/* ---- service plumbing -------------------------------------------------- */

static void Report(DWORD state)
{
    SERVICE_STATUS s = {};
    s.dwServiceType = SERVICE_WIN32_OWN_PROCESS;
    s.dwCurrentState = state;
    s.dwControlsAccepted = state == SERVICE_RUNNING ? SERVICE_ACCEPT_STOP | SERVICE_ACCEPT_SHUTDOWN : 0;
    if (state == SERVICE_STOP_PENDING)
        s.dwWaitHint = 15000; /* the session service ends its servers first */
    if (state == SERVICE_RUNNING && lstrcmpW(g_service->mode, L"session") == 0)
        s.dwControlsAccepted |= SERVICE_ACCEPT_SESSIONCHANGE;
    SetServiceStatus(g_status, &s);
}

static DWORD WINAPI Handler(DWORD control, DWORD eventType, LPVOID eventData, LPVOID)
{
    switch (control) {
    case SERVICE_CONTROL_SESSIONCHANGE:
        /* Only the session service asks for these.  The work is handed to
         * another thread so that this handler returns at once. */
        if ((eventType == WTS_SESSION_LOGON || eventType == WTS_SESSION_LOGOFF) && eventData) {
            DWORD session = ((WTSSESSION_NOTIFICATION *)eventData)->dwSessionId;
            QueueUserWorkItem(eventType == WTS_SESSION_LOGON ? StartServerInSession : EndServerInSession,
                              (LPVOID)(UINT_PTR)session, WT_EXECUTEDEFAULT);
        }
        return NO_ERROR;
    case SERVICE_CONTROL_STOP:
    case SERVICE_CONTROL_SHUTDOWN:
        Report(SERVICE_STOP_PENDING);
        SetEvent(g_stop);
        return NO_ERROR;
    case SERVICE_CONTROL_INTERROGATE:
        return NO_ERROR;
    default:
        return ERROR_CALL_NOT_IMPLEMENTED;
    }
}

/* Run the selected mode until asked to stop. */
static void Serve()
{
    WSADATA wsa;
    if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0)
        return;
    if (lstrcmpW(g_service->mode, L"wsl") == 0 || lstrcmpW(g_service->mode, L"tcp") == 0)
        InitTls();
    if (lstrcmpW(g_service->mode, L"wsl") == 0)
        ServeWsl();
    else if (lstrcmpW(g_service->mode, L"tcp") == 0)
        ServeTcp();
#if 0 /* vmware mode: switched off, see above */
    else if (lstrcmpW(g_service->mode, L"vmware") == 0)
        ServeVmware();
#endif
    else
        ServeSession();
    WSACleanup();
}

static void WINAPI ServiceMain(DWORD, LPWSTR *)
{
    g_status = RegisterServiceCtrlHandlerExW(g_service->name, Handler, NULL);
    if (!g_status)
        return;
    g_stop = CreateEventW(NULL, TRUE, FALSE, NULL);

    Report(SERVICE_RUNNING);
    Serve();
    /* Connections still being relayed end with the process. */
    Report(SERVICE_STOPPED);
}

static BOOL WINAPI ConsoleStop(DWORD)
{
    SetEvent(g_stop);
    return TRUE;
}

int wmain(int argc, wchar_t **argv)
{
    g_console = argc == 3 && lstrcmpW(argv[2], L"--console") == 0;
    for (const xnt::ServiceInfo &info : xnt::kServices)
        if ((argc == 2 || g_console) && lstrcmpW(argv[1], info.mode) == 0)
            g_service = &info;

    if (g_service && g_console) {
        g_stop = CreateEventW(NULL, TRUE, FALSE, NULL);
        SetConsoleCtrlHandler(ConsoleStop, TRUE);
        Log(std::wstring(L"xntsrv-service: running ") + g_service->displayName +
            L" in the foreground; press Ctrl+C to stop");
        Serve();
        return 0;
    }
    if (g_service) {
        wchar_t name[64];
        lstrcpynW(name, g_service->name, ARRAYSIZE(name));
        SERVICE_TABLE_ENTRYW table[] = { { name, ServiceMain }, { NULL, NULL } };
        if (StartServiceCtrlDispatcherW(table))
            return 0;
        if (GetLastError() != ERROR_FAILED_SERVICE_CONTROLLER_CONNECT)
            return 1;
    }
    xnt::ConsoleWrite(STD_ERROR_HANDLE,
                      L"xntsrv-service: this runs as a Windows service and cannot be started directly.\n"
                      L"Install it with xntsrv-register, then manage it in services.msc.\n");
    return 1;
}
