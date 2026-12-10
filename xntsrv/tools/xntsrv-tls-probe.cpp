/*
 * xntsrv-tls-probe - for the system test only; not installed.  Plays the
 * bridge's part: opens an encrypted connection to an XNTsrv route with this
 * user's key, sends an X connection setup with this user's cookie, and says
 * what the X server answered.  With --other-key it uses a random key, which
 * the service must refuse.
 *
 *   xntsrv-tls-probe HOST PORT [--other-key]
 *
 * Exit status: 0 the X server accepted, 1 it answered otherwise, 2 the
 * encrypted connection failed, 3 anything else.
 *
 * SPDX-License-Identifier: MIT
 */
#include "../common/xntsrv-common.h"

#include <winsock2.h>
#include <ws2tcpip.h>
#include <shlobj.h>

#include <openssl/rand.h>

#include "../bridge/xntsrv-tls.h"

#include <string>

static unsigned char g_key[XNT_TLS_KEY_LEN];
static char g_identity[XNT_TLS_IDENTITY_MAX];

static int UseKey(SSL *ssl, const EVP_MD *, const unsigned char **id, size_t *idlen, SSL_SESSION **session)
{
    *session = xnt_tls_session(ssl, g_key, XNT_TLS_AES);
    *id = (const unsigned char *)g_identity;
    *idlen = strlen(g_identity);
    return *session != NULL;
}

static std::string ReadFileBytes(const std::wstring &path)
{
    std::string data;
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    if (h == INVALID_HANDLE_VALUE)
        return data;
    char buf[4096];
    DWORD n = 0;
    while (ReadFile(h, buf, sizeof buf, &n, NULL) && n > 0)
        data.append(buf, n);
    CloseHandle(h);
    return data;
}

/* The cookie of the first MIT-MAGIC-COOKIE-1 entry in an Xauthority file. */
static std::string Cookie(const std::string &file)
{
    size_t at = 0;
    auto counted = [&](std::string *out) {
        if (at + 2 > file.size())
            return false;
        size_t len = ((unsigned char)file[at] << 8) | (unsigned char)file[at + 1];
        at += 2;
        if (at + len > file.size())
            return false;
        *out = file.substr(at, len);
        at += len;
        return true;
    };
    while (at + 2 <= file.size()) {
        std::string address, number, name, data;
        at += 2; /* family */
        if (!counted(&address) || !counted(&number) || !counted(&name) || !counted(&data))
            break;
        if (name == "MIT-MAGIC-COOKIE-1")
            return data;
    }
    return "";
}

static void Pad(std::string *s)
{
    while (s->size() % 4)
        s->push_back('\0');
}

int wmain(int argc, wchar_t **argv)
{
    if (argc < 3)
        return 3;
    bool otherKey = argc > 3 && lstrcmpW(argv[3], L"--other-key") == 0;

    PWSTR base = NULL;
    std::wstring dir;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, NULL, &base)))
        dir = std::wstring(base) + L"\\" + xnt::kUserDataDir + L"\\";
    CoTaskMemFree(base);
    std::string key = ReadFileBytes(dir + xnt::kUserKeyFile);
    std::string cookie = Cookie(ReadFileBytes(dir + L"Xauthority"));
    if (key.size() != XNT_TLS_KEY_LEN || cookie.empty()) {
        wprintf(L"no user-key or cookie in %ls\n", dir.c_str());
        return 3;
    }
    if (otherKey)
        RAND_bytes(g_key, sizeof g_key);
    else
        memcpy(g_key, key.data(), sizeof g_key);
    if (!xnt_tls_identity(g_key, XNT_TLS_AES, g_identity))
        return 3;

    WSADATA wsa;
    WSAStartup(MAKEWORD(2, 2), &wsa);
    char host[256], port[16];
    WideCharToMultiByte(CP_UTF8, 0, argv[1], -1, host, sizeof host, NULL, NULL);
    WideCharToMultiByte(CP_UTF8, 0, argv[2], -1, port, sizeof port, NULL, NULL);
    addrinfo hints = {}, *res = NULL;
    hints.ai_socktype = SOCK_STREAM;
    SOCKET s = INVALID_SOCKET;
    if (getaddrinfo(host, port, &hints, &res) == 0) {
        for (addrinfo *ai = res; ai && s == INVALID_SOCKET; ai = ai->ai_next) {
            s = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
            if (s != INVALID_SOCKET && connect(s, ai->ai_addr, (int)ai->ai_addrlen) != 0) {
                closesocket(s);
                s = INVALID_SOCKET;
            }
        }
        freeaddrinfo(res);
    }
    if (s == INVALID_SOCKET) {
        wprintf(L"cannot connect to %ls:%ls\n", argv[1], argv[2]);
        return 3;
    }

    SSL_CTX *ctx = SSL_CTX_new(TLS_client_method());
    if (!ctx || !xnt_tls_configure(ctx))
        return 3;
    SSL_CTX_set_psk_use_session_callback(ctx, UseKey);
    SSL *ssl = SSL_new(ctx);
    if (!ssl || !xnt_tls_client_cipher(ssl, XNT_TLS_AES) || !SSL_set_fd(ssl, (int)s) || SSL_connect(ssl) != 1) {
        wprintf(L"encrypted connection failed\n");
        return 2;
    }
    wprintf(L"encrypted: %hs, %hs, %hs\n", SSL_get_version(ssl), SSL_get_cipher_name(ssl), xnt_tls_group(ssl));

    /* X connection setup, little-endian, with the cookie. */
    const std::string name = "MIT-MAGIC-COOKIE-1";
    std::string setup = { 'l', 0, 11, 0, 0, 0 };
    setup.push_back((char)(name.size() & 0xff));
    setup.push_back((char)(name.size() >> 8));
    setup.push_back((char)(cookie.size() & 0xff));
    setup.push_back((char)(cookie.size() >> 8));
    setup.append(2, '\0');
    setup += name;
    Pad(&setup);
    setup += cookie;
    Pad(&setup);
    unsigned char reply = 0xff;
    if (SSL_write(ssl, setup.data(), (int)setup.size()) != (int)setup.size() || SSL_read(ssl, &reply, 1) != 1) {
        wprintf(L"no answer from the X server\n");
        return 1;
    }
    const wchar_t *answers[] = { L"Failed", L"Success", L"Authenticate" };
    wprintf(L"X server: %ls\n", reply <= 2 ? answers[reply] : L"?");
    return reply == 1 ? 0 : 1;
}
