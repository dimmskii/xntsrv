/*
 * xntsrv-tls.h - the encrypted routes' TLS settings, shared by the bridge
 * (the client, in the guest) and the XNTsrv services (the server, on Windows).
 *
 * TLS 1.3 only.  Both ends hold the Windows user's key (user-key, 32 random
 * bytes) and use it as an external pre-shared key, with a key exchange on top
 * (psk_dhe_ke): the hybrid X25519 + ML-KEM-768 where both ends have OpenSSL
 * 3.5 or later, else X25519.  So a connection needs the key, and its traffic
 * stays private even if the key is stolen later.  There are no certificates.
 *
 * The client names the key by an id derived from it, never the key itself,
 * and says which cipher suite it wants, because TLS ties a pre-shared key to
 * one hash: AES-256-GCM (SHA-384) where the processor has AES instructions,
 * ChaCha20-Poly1305 (SHA-256) where it does not.  The identity reads
 * "xntsrv1/aes/<id>" or "xntsrv1/chacha/<id>", the id being 32 hex digits.
 *
 * Plain C (C99), so it also compiles as C++.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef XNTSRV_TLS_H
#define XNTSRV_TLS_H

#include <openssl/err.h>
#include <openssl/evp.h>
#include <openssl/ssl.h>

#include <stdio.h>
#include <string.h>

#define XNT_TLS_KEY_LEN 32
#define XNT_TLS_ID_LEN 32 /* hex digits in a key id */
/* "xntsrv1/chacha/" and the id, with room to spare. */
#define XNT_TLS_IDENTITY_MAX 64

/* What the server allows; the client asks for one of the two. */
#define XNT_TLS_SUITES "TLS_AES_256_GCM_SHA384:TLS_CHACHA20_POLY1305_SHA256"
/* Preferred first.  X25519MLKEM768 needs OpenSSL 3.5. */
#define XNT_TLS_GROUPS "X25519MLKEM768:X25519"
#define XNT_TLS_GROUPS_OLD "X25519"

enum { XNT_TLS_AES = 0, XNT_TLS_CHACHA = 1 };

static const char *const xnt_tls_cipher_names[2] = { "aes", "chacha" };

/* The key's id: the first 16 bytes of SHA-256("xntsrv user-key id" || key),
 * in lower-case hex.  0 on failure. */
static inline int xnt_tls_key_id(const unsigned char *key, char out[XNT_TLS_ID_LEN + 1])
{
    static const char label[] = "xntsrv user-key id";
    unsigned char md[EVP_MAX_MD_SIZE];
    unsigned int mdlen = 0;
    EVP_MD_CTX *ctx = EVP_MD_CTX_new();
    int ok = ctx && EVP_DigestInit_ex(ctx, EVP_sha256(), NULL) &&
             EVP_DigestUpdate(ctx, label, sizeof label - 1) && EVP_DigestUpdate(ctx, key, XNT_TLS_KEY_LEN) &&
             EVP_DigestFinal_ex(ctx, md, &mdlen) && mdlen >= XNT_TLS_ID_LEN / 2;

    EVP_MD_CTX_free(ctx);
    if (!ok)
        return 0;
    for (int i = 0; i < XNT_TLS_ID_LEN / 2; i++)
        snprintf(out + 2 * i, 3, "%02x", md[i]);
    return 1;
}

/* "xntsrv1/<cipher>/<id>" into out; its length, or 0 on failure. */
static inline size_t xnt_tls_identity(const unsigned char *key, int cipher, char out[XNT_TLS_IDENTITY_MAX])
{
    char id[XNT_TLS_ID_LEN + 1];

    if (!xnt_tls_key_id(key, id))
        return 0;
    int n = snprintf(out, XNT_TLS_IDENTITY_MAX, "xntsrv1/%s/%s", xnt_tls_cipher_names[cipher], id);
    return n > 0 && n < XNT_TLS_IDENTITY_MAX ? (size_t)n : 0;
}

/* Read an identity the client sent; 0 if it is not one of ours. */
static inline int xnt_tls_parse_identity(const unsigned char *identity, size_t len, int *cipher,
                                         char id[XNT_TLS_ID_LEN + 1])
{
    static const char prefix[] = "xntsrv1/";
    const char *p = (const char *)identity, *end = p + len;

    if (len <= sizeof prefix - 1 || memcmp(p, prefix, sizeof prefix - 1) != 0)
        return 0;
    p += sizeof prefix - 1;
    for (int c = 0; c < 2; c++) {
        size_t n = strlen(xnt_tls_cipher_names[c]);
        if ((size_t)(end - p) == n + 1 + XNT_TLS_ID_LEN && memcmp(p, xnt_tls_cipher_names[c], n) == 0 && p[n] == '/') {
            p += n + 1;
            for (int i = 0; i < XNT_TLS_ID_LEN; i++)
                if (!((p[i] >= '0' && p[i] <= '9') || (p[i] >= 'a' && p[i] <= 'f')))
                    return 0;
            memcpy(id, p, XNT_TLS_ID_LEN);
            id[XNT_TLS_ID_LEN] = '\0';
            *cipher = c;
            return 1;
        }
    }
    return 0;
}

/* A session holding the key, for the cipher suite named; NULL on failure. */
static inline SSL_SESSION *xnt_tls_session(SSL *ssl, const unsigned char *key, int cipher)
{
    static const unsigned char aes[2] = { 0x13, 0x02 }, chacha[2] = { 0x13, 0x03 };
    const SSL_CIPHER *suite = SSL_CIPHER_find(ssl, cipher == XNT_TLS_CHACHA ? chacha : aes);
    SSL_SESSION *session = SSL_SESSION_new();

    if (!suite || !session || !SSL_SESSION_set1_master_key(session, key, XNT_TLS_KEY_LEN) ||
        !SSL_SESSION_set_cipher(session, suite) || !SSL_SESSION_set_protocol_version(session, TLS1_3_VERSION)) {
        SSL_SESSION_free(session);
        return NULL;
    }
    return session;
}

/* The client offers only the cipher suite its key is set up for: offered
 * both, the server would take its first, and the key's hash would not match. */
static inline int xnt_tls_client_cipher(SSL *ssl, int cipher)
{
    return SSL_set_ciphersuites(ssl, cipher == XNT_TLS_CHACHA ? "TLS_CHACHA20_POLY1305_SHA256" : "TLS_AES_256_GCM_SHA384");
}

/* The settings both ends share; 0 on failure. */
static inline int xnt_tls_configure(SSL_CTX *ctx)
{
    if (!SSL_CTX_set_min_proto_version(ctx, TLS1_3_VERSION) || !SSL_CTX_set_max_proto_version(ctx, TLS1_3_VERSION) ||
        !SSL_CTX_set_ciphersuites(ctx, XNT_TLS_SUITES))
        return 0;
    if (!SSL_CTX_set1_groups_list(ctx, XNT_TLS_GROUPS)) {
        /* OpenSSL older than 3.5: no ML-KEM. */
        ERR_clear_error();
        if (!SSL_CTX_set1_groups_list(ctx, XNT_TLS_GROUPS_OLD))
            return 0;
    }
    /* Each connection starts from the key; nothing is resumed later. */
    SSL_CTX_set_options(ctx, SSL_OP_NO_TICKET);
    /* One read per record rather than two (header, then body), and with a
     * buffer that takes many records per read. */
    SSL_CTX_set_read_ahead(ctx, 1);
    SSL_CTX_set_default_read_buffer_len(ctx, 256 * 1024);
    /* The relays retry a write from the same data, not the same buffer. */
    SSL_CTX_set_mode(ctx, SSL_MODE_ACCEPT_MOVING_WRITE_BUFFER);
    return 1;
}

/* The name of the key exchange a connection used, for the logs. */
static inline const char *xnt_tls_group(SSL *ssl)
{
    const char *name = SSL_group_to_name(ssl, SSL_get_negotiated_group(ssl));
    return name ? name : "unknown";
}

#endif /* XNTSRV_TLS_H */
