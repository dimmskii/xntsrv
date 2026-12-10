/*
 * test-tls-peer - the far end of the bridge's encrypted test: plays the
 * XNTsrv service's part with the settings in xntsrv-tls.h, on a Unix socket,
 * and sends back what it receives in upper case.  Says what each connection
 * negotiated on stderr.  For test.sh only; not installed.
 *
 *   test-tls-peer SOCKET KEYFILE
 *
 * SPDX-License-Identifier: MIT
 */
#define _GNU_SOURCE
#include "xntsrv-tls.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

static unsigned char key[XNT_TLS_KEY_LEN];
static char key_id[XNT_TLS_ID_LEN + 1];

static int find_key(SSL *ssl, const unsigned char *identity, size_t len, SSL_SESSION **sess)
{
    int cipher;
    char id[XNT_TLS_ID_LEN + 1];

    *sess = NULL;
    if (xnt_tls_parse_identity(identity, len, &cipher, id) && strcmp(id, key_id) == 0)
        *sess = xnt_tls_session(ssl, key, cipher);
    else
        fprintf(stderr, "test-tls-peer: unknown key: %.*s\n", (int)len, (const char *)identity);
    return 1;
}

int main(int argc, char **argv)
{
    if (argc != 3)
        return 2;
    FILE *f = fopen(argv[2], "rb");
    if (!f || fread(key, 1, sizeof key, f) != sizeof key || !xnt_tls_key_id(key, key_id))
        return 2;
    fclose(f);

    SSL_CTX *ctx = SSL_CTX_new(TLS_server_method());
    if (!ctx || !xnt_tls_configure(ctx))
        return 2;
    SSL_CTX_set_psk_find_session_callback(ctx, find_key);

    struct sockaddr_un sa = { .sun_family = AF_UNIX };
    strncpy(sa.sun_path, argv[1], sizeof sa.sun_path - 1);
    int s = socket(AF_UNIX, SOCK_STREAM, 0);
    if (bind(s, (struct sockaddr *)&sa, sizeof sa) || listen(s, 4))
        return 2;
    for (;;) {
        int c = accept(s, NULL, NULL);
        if (c < 0)
            continue;
        SSL *ssl = SSL_new(ctx);
        SSL_set_fd(ssl, c);
        if (SSL_accept(ssl) == 1) {
            fprintf(stderr, "test-tls-peer: %s, %s, %s\n", SSL_get_version(ssl), SSL_get_cipher_name(ssl),
                    xnt_tls_group(ssl));
            char buf[65536];
            int n;
            while ((n = SSL_read(ssl, buf, sizeof buf)) > 0) {
                for (int i = 0; i < n; i++)
                    buf[i] = (char)toupper((unsigned char)buf[i]);
                if (SSL_write(ssl, buf, n) != n)
                    break;
            }
            SSL_shutdown(ssl);
        } else {
            fprintf(stderr, "test-tls-peer: handshake failed\n");
        }
        SSL_free(ssl);
        close(c);
    }
}
