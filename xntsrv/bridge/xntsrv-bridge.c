/*
 * xntsrv-bridge - guest-side socket forwarder for XNTsrv.
 *
 * X clients only speak Unix sockets and TCP.  XNTsrv listens on the
 * hypervisor socket (Hyper-V sockets for WSL2, VMCI for VMware), which a
 * Linux guest reaches as AF_VSOCK.  This program listens on one or more
 * Unix sockets inside the guest and forwards each connection to the host.
 *
 * It is deliberately generic (any number of LISTEN=TARGET mappings): the
 * install script gives it X's socket and the audio (PulseAudio) one, which
 * the host relays to its audio server.  With no mappings it carries X only.
 *
 * With --key, what it sends to the host is encrypted: TLS 1.3 with the
 * Windows user's key (see xntsrv-tls.h), which also tells the host whose
 * display the connection is for.  A key file that is not there means no key
 * yet (the guest has not been given one): connections go unencrypted, with a
 * message.  A key file that is there but cannot be used stops the connection.
 * Built without OpenSSL (no XNTSRV_TLS), it only speaks unencrypted.
 *
 * SPDX-License-Identifier: MIT
 */
#define _GNU_SOURCE
#include <errno.h>
#include <netdb.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <linux/vm_sockets.h>
#include <fcntl.h>
#include <time.h>

#ifdef XNTSRV_TLS
#include "xntsrv-tls.h"
#endif

#define DEFAULT_MAPPING "/tmp/.X11-unix/X0=vsock:2:106000"
#define MAX_MAPPINGS 16
#define BUFSZ 65536

struct mapping {
    const char *listen_path;
    const char *target;
    int fd;
};

static const char *progname = "xntsrv-bridge";
static const char *key_path; /* --key */

static void usage(FILE *out)
{
    fprintf(out,
        "Usage: %s [OPTION]... [LISTEN=TARGET]...\n"
        "Forward Unix socket connections in this guest to the XNTsrv host.\n\n"
        "  LISTEN   path of the Unix socket to create\n"
        "  TARGET   vsock:CID:PORT | unix:PATH | tcp:HOST:PORT\n\n"
        "Options:\n"
        "  -m, --mode MODE   octal permissions for created sockets (default 0666)\n"
        "  -k, --key FILE    encrypt what goes to the host, with this key (the\n"
        "                    Windows user's user-key); unencrypted while it is missing\n"
        "  -h, --help        show this help\n\n"
        "With no mapping given, uses %s\n"
        "(vsock CID 2 is the host).\n",
        progname, DEFAULT_MAPPING);
}

static int set_addr_un(struct sockaddr_un *sa, const char *path)
{
    memset(sa, 0, sizeof *sa);
    sa->sun_family = AF_UNIX;
    if (strlen(path) >= sizeof sa->sun_path) {
        fprintf(stderr, "%s: path too long: %s\n", progname, path);
        return -1;
    }
    strcpy(sa->sun_path, path);
    return 0;
}

/* Check a target's syntax without connecting. */
static int target_valid(const char *t)
{
    unsigned cid, port;
    char tail;

    if (!strncmp(t, "vsock:", 6))
        return sscanf(t + 6, "%u:%u%c", &cid, &port, &tail) == 2;
    if (!strncmp(t, "unix:", 5))
        return t[5] != '\0';
    if (!strncmp(t, "tcp:", 4)) {
        const char *colon = strrchr(t + 4, ':');
        return colon && colon != t + 4 && colon[1] != '\0';
    }
    return 0;
}

static int connect_target(const char *t)
{
    int fd = -1;

    if (!strncmp(t, "vsock:", 6)) {
        struct sockaddr_vm sa = { .svm_family = AF_VSOCK };
        unsigned cid, port;

        sscanf(t + 6, "%u:%u", &cid, &port);
        sa.svm_cid = cid;
        sa.svm_port = port;
        fd = socket(AF_VSOCK, SOCK_STREAM | SOCK_CLOEXEC, 0);
        if (fd >= 0 && connect(fd, (struct sockaddr *)&sa, sizeof sa) == 0)
            return fd;
    } else if (!strncmp(t, "unix:", 5)) {
        struct sockaddr_un sa;

        if (set_addr_un(&sa, t + 5) < 0)
            return -1;
        fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
        if (fd >= 0 && connect(fd, (struct sockaddr *)&sa, sizeof sa) == 0)
            return fd;
    } else {
        struct addrinfo hints = { .ai_socktype = SOCK_STREAM }, *res, *ai;
        char host[256];
        const char *colon = strrchr(t + 4, ':');
        size_t hlen = (size_t)(colon - (t + 4));

        if (hlen >= sizeof host)
            return -1;
        memcpy(host, t + 4, hlen);
        host[hlen] = '\0';
        if (getaddrinfo(host, colon + 1, &hints, &res) != 0)
            return -1;
        for (ai = res; ai; ai = ai->ai_next) {
            fd = socket(ai->ai_family, ai->ai_socktype | SOCK_CLOEXEC, 0);
            if (fd >= 0 && connect(fd, ai->ai_addr, ai->ai_addrlen) == 0) {
                /* Send each write at once: X sends many small messages, and
                 * Nagle's algorithm would hold some back until the server
                 * acknowledges the previous ones, which Windows may delay. */
                int on = 1;

                setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &on, sizeof on);
                freeaddrinfo(res);
                return fd;
            }
            if (fd >= 0)
                close(fd);
            fd = -1;
        }
        freeaddrinfo(res);
        return -1;
    }

    if (fd >= 0) {
        int saved = errno;
        close(fd);
        errno = saved;
    }
    return -1;
}

static int write_all(int fd, const char *buf, size_t len)
{
    while (len > 0) {
        ssize_t n = write(fd, buf, len);
        if (n < 0) {
            if (errno == EINTR)
                continue;
            return -1;
        }
        buf += n;
        len -= (size_t)n;
    }
    return 0;
}

/* Copy both directions until both sides have closed. */
static void relay(int a, int b)
{
    static char buf[BUFSZ];
    struct pollfd p[2] = { { a, POLLIN, 0 }, { b, POLLIN, 0 } };
    int open_dirs = 2;

    while (open_dirs > 0) {
        if (poll(p, 2, -1) < 0) {
            if (errno == EINTR)
                continue;
            return;
        }
        for (int i = 0; i < 2; i++) {
            ssize_t n;

            if (p[i].fd < 0 || !(p[i].revents & (POLLIN | POLLHUP | POLLERR)))
                continue;
            n = read(p[i].fd, buf, sizeof buf);
            if (n < 0 && errno == EINTR)
                continue;
            if (n <= 0) {
                /* Pass the end-of-stream on and stop watching this side. */
                shutdown(i ? a : b, SHUT_WR);
                p[i].fd = -1;
                open_dirs--;
                continue;
            }
            if (write_all(i ? a : b, buf, (size_t)n) < 0)
                return;
        }
    }
}

#ifdef XNTSRV_TLS
/* Wait until fd is ready for `events`; 0 on error. */
static int wait_for(int fd, short events)
{
    struct pollfd p = { fd, events, 0 };

    while (poll(&p, 1, -1) < 0)
        if (errno != EINTR)
            return 0;
    return 1;
}

/* After the handshake, TLS writes its records into memory (out), and they go
 * to the socket in one write: one system call for a whole read's worth of
 * records rather than one per 16 KB record, which costs on vsock. */
static BIO *out;

/* Write what TLS has produced to the non-blocking socket fd. */
static int flush_out(int fd)
{
    char *data;
    long len = BIO_get_mem_data(out, &data);

    while (len > 0) {
        ssize_t n = write(fd, data, (size_t)len);

        if (n > 0) {
            data += n;
            len -= n;
        } else if (n < 0 && errno == EINTR) {
            continue;
        } else if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
            if (!wait_for(fd, POLLOUT))
                return -1;
        } else {
            return -1;
        }
    }
    (void)BIO_reset(out);
    return 0;
}

/* Encrypt all of buf, and send it. */
static int tls_write_all(SSL *ssl, int fd, const char *buf, size_t len)
{
    while (len > 0) {
        int n = SSL_write(ssl, buf, len > 0x40000000 ? 0x40000000 : (int)len);

        if (n <= 0)
            return -1; /* writing to memory cannot be told to wait */
        buf += n;
        len -= (size_t)n;
    }
    return flush_out(fd);
}

/* Send TLS's end-of-stream (close_notify); the socket stays open for reading. */
static void tls_close_write(SSL *ssl, int fd)
{
    SSL_shutdown(ssl);
    flush_out(fd);
}

/* Copy both directions between `plain` and TLS on `fd`, until both have
 * closed.  Records are sent as soon as there is something to send. */
static void relay_tls(int plain, SSL *ssl, int fd)
{
    static char buf[BUFSZ];
    int open_plain = 1, open_tls = 1; /* still reading from each side */

    out = BIO_new(BIO_s_mem());
    if (!out)
        return;
    SSL_set0_wbio(ssl, out);
    fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) | O_NONBLOCK);
    while (open_plain || open_tls) {
        struct pollfd p[2] = { { open_plain ? plain : -1, POLLIN, 0 }, { open_tls ? fd : -1, POLLIN, 0 } };

        /* Hand on everything TLS has already decrypted or can read now. */
        while (open_tls) {
            /* Gather decrypted records up to a buffer's worth, and hand them
             * on in one write. */
            size_t filled = 0;
            int err = SSL_ERROR_NONE;

            while (filled < sizeof buf) {
                int n = SSL_read(ssl, buf + filled, (int)(sizeof buf - filled));

                if (n <= 0) {
                    err = SSL_get_error(ssl, n);
                    break;
                }
                filled += (size_t)n;
            }
            if (filled > 0 && write_all(plain, buf, filled) < 0)
                return;
            if (err == SSL_ERROR_NONE)
                continue; /* the buffer filled: there may be more */
            if (err == SSL_ERROR_WANT_READ)
                break;
            /* close_notify, or the connection ended. */
            shutdown(plain, SHUT_WR);
            open_tls = 0;
            p[1].fd = -1;
        }
        /* Reading can make TLS answer (a key update, say). */
        if (flush_out(fd) < 0)
            return;
        if (!open_plain && !open_tls)
            break;
        if (poll(p, 2, -1) < 0) {
            if (errno == EINTR)
                continue;
            return;
        }
        if (p[0].fd >= 0 && (p[0].revents & (POLLIN | POLLHUP | POLLERR))) {
            ssize_t n = read(plain, buf, sizeof buf);

            if (n < 0 && errno == EINTR)
                continue;
            if (n <= 0) {
                tls_close_write(ssl, fd);
                open_plain = 0;
            } else if (tls_write_all(ssl, fd, buf, (size_t)n) < 0) {
                return;
            }
        }
        /* TLS readable: read at the top of the loop. */
    }
}

/* Has this processor AES instructions?  Then AES-256-GCM, else ChaCha20. */
static int has_aes(void)
{
    char line[4096];
    int found = 0;
    FILE *f = fopen("/proc/cpuinfo", "r");

    if (!f)
        return 1;
    while (!found && fgets(line, sizeof line, f))
        if (!strncmp(line, "flags", 5) || !strncmp(line, "Features", 8))
            found = strstr(line, " aes") != NULL ? 1 : -1;
    fclose(f);
    return found >= 0;
}

static unsigned char tls_key[XNT_TLS_KEY_LEN];
static char tls_identity[XNT_TLS_IDENTITY_MAX];
static int tls_cipher;
static SSL_CTX *tls_ctx;

static int use_key(SSL *ssl, const EVP_MD *md, const unsigned char **id, size_t *idlen, SSL_SESSION **sess)
{
    (void)md;
    *sess = xnt_tls_session(ssl, tls_key, tls_cipher);
    *id = (const unsigned char *)tls_identity;
    *idlen = strlen(tls_identity);
    return *sess != NULL;
}

/* Set up TLS once, in the parent, so that each connection's process starts
 * with it (the first set-up costs a few milliseconds).  0 on failure. */
static int tls_prepare(void)
{
    tls_ctx = SSL_CTX_new(TLS_client_method());
    if (!tls_ctx || !xnt_tls_configure(tls_ctx)) {
        fprintf(stderr, "%s: cannot set up TLS\n", progname);
        return 0;
    }
    SSL_CTX_set_psk_use_session_callback(tls_ctx, use_key);
    /* XNTSRV_TLS_CIPHER=aes or chacha overrides the choice (for tests). */
    const char *forced = getenv("XNTSRV_TLS_CIPHER");
    if (forced && !strcmp(forced, "aes"))
        tls_cipher = XNT_TLS_AES;
    else if (forced && !strcmp(forced, "chacha"))
        tls_cipher = XNT_TLS_CHACHA;
    else
        tls_cipher = has_aes() ? XNT_TLS_AES : XNT_TLS_CHACHA;
    return 1;
}

/* Encrypt the connection to the host on `fd`.  Returns the TLS state, or
 * NULL after saying why. */
static SSL *tls_connect(int fd, const char *target)
{
    SSL *ssl;

    if (!tls_ctx)
        return NULL;
    ssl = SSL_new(tls_ctx);
    if (!ssl || !xnt_tls_client_cipher(ssl, tls_cipher) || !SSL_set_fd(ssl, fd) || SSL_connect(ssl) != 1) {
        fprintf(stderr, "%s: the encrypted connection to %s failed (is the key the Windows user's current user-key?)\n",
                progname, target);
        ERR_print_errors_fp(stderr);
        SSL_free(ssl);
        return NULL;
    }
    return ssl;
}
#endif /* XNTSRV_TLS */

/* Read the key: 1 when there is one, 0 when its file does not exist (no
 * key: unencrypted), -1 when it exists but cannot be used (refuse). */
static int read_key(void)
{
    if (!key_path)
        return 0;
    int fd = open(key_path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) {
        if (errno == ENOENT)
            return 0;
        fprintf(stderr, "%s: cannot read the key %s: %s\n", progname, key_path, strerror(errno));
        return -1;
    }
#ifdef XNTSRV_TLS
    unsigned char extra;
    ssize_t n = read(fd, tls_key, sizeof tls_key);
    int more = n == (ssize_t)sizeof tls_key && read(fd, &extra, 1) > 0;
    close(fd);
    if (n != (ssize_t)sizeof tls_key || more) {
        fprintf(stderr, "%s: %s is not a key (it must be %d bytes)\n", progname, key_path, XNT_TLS_KEY_LEN);
        return -1;
    }
    if (!xnt_tls_identity(tls_key, tls_cipher, tls_identity))
        return -1;
    return 1;
#else
    close(fd);
    fprintf(stderr, "%s: built without encryption: the key %s is not used\n", progname, key_path);
    return 0;
#endif
}

/* The key as last read, in the parent.  Reading it through /mnt/c (WSL)
 * takes milliseconds, so it is read again at most every KEY_REFRESH seconds,
 * when a connection comes: a new key takes effect within that time. */
#define KEY_REFRESH 10
static int key_state;    /* what read_key() last said */
static time_t key_read; /* when, by the monotonic clock; 0: never */

static int current_key(void)
{
    struct timespec t;

    clock_gettime(CLOCK_MONOTONIC, &t);
    if (key_read == 0 || t.tv_sec - key_read >= KEY_REFRESH) {
        key_state = read_key();
        key_read = t.tv_sec > 0 ? t.tv_sec : 1;
    }
    return key_state;
}

static int make_listener(const char *path, mode_t mode)
{
    struct sockaddr_un sa;
    struct stat st;
    char dir[sizeof sa.sun_path];
    char *slash;
    int fd;

    if (set_addr_un(&sa, path) < 0)
        return -1;

    /* Create the parent directory the way X expects /tmp/.X11-unix to be. */
    strcpy(dir, path);
    slash = strrchr(dir, '/');
    if (slash && slash != dir) {
        *slash = '\0';
        if (mkdir(dir, 01777) == 0)
            chmod(dir, 01777);
    }

    /* Replace a stale socket, but never remove anything that is not one. */
    if (lstat(path, &st) == 0) {
        if (!S_ISSOCK(st.st_mode)) {
            fprintf(stderr, "%s: %s exists and is not a socket\n", progname, path);
            return -1;
        }
        unlink(path);
    }

    fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd < 0 || bind(fd, (struct sockaddr *)&sa, sizeof sa) < 0 ||
        chmod(path, mode) < 0 || listen(fd, 64) < 0) {
        fprintf(stderr, "%s: cannot listen on %s: %s\n", progname, path, strerror(errno));
        if (fd >= 0)
            close(fd);
        return -1;
    }
    return fd;
}

static struct mapping maps[MAX_MAPPINGS];
static int nmaps;

static void cleanup(int sig)
{
    for (int i = 0; i < nmaps; i++)
        if (maps[i].fd >= 0)
            unlink(maps[i].listen_path);
    _exit(sig == 0 ? 1 : 0);
}

int main(int argc, char **argv)
{
    struct pollfd pfds[MAX_MAPPINGS];
    struct sigaction sa_chld = { .sa_handler = SIG_IGN, .sa_flags = SA_NOCLDWAIT };
    struct sigaction sa_term = { .sa_handler = cleanup };
    mode_t mode = 0666;
    char *default_map = NULL;

    for (int i = 1; i < argc; i++) {
        char *arg = argv[i], *eq;

        if (!strcmp(arg, "-h") || !strcmp(arg, "--help")) {
            usage(stdout);
            return 0;
        }
        if (!strcmp(arg, "-k") || !strcmp(arg, "--key")) {
            if (++i >= argc) {
                usage(stderr);
                return 2;
            }
            key_path = argv[i];
            continue;
        }
        if (!strncmp(arg, "--key=", 6)) {
            key_path = arg + 6;
            continue;
        }
        if (!strcmp(arg, "-m") || !strcmp(arg, "--mode")) {
            char *end;

            if (++i >= argc) {
                usage(stderr);
                return 2;
            }
            mode = (mode_t)strtoul(argv[i], &end, 8);
            if (*end != '\0' || mode > 0777) {
                fprintf(stderr, "%s: invalid mode: %s\n", progname, argv[i]);
                return 2;
            }
            continue;
        }
        eq = strchr(arg, '=');
        if (arg[0] == '-' || !eq || eq == arg || nmaps == MAX_MAPPINGS) {
            fprintf(stderr, "%s: invalid argument: %s\n", progname, arg);
            usage(stderr);
            return 2;
        }
        *eq = '\0';
        maps[nmaps].listen_path = arg;
        maps[nmaps].target = eq + 1;
        nmaps++;
    }

    if (nmaps == 0) {
        default_map = strdup(DEFAULT_MAPPING);
        *strchr(default_map, '=') = '\0';
        maps[0].listen_path = default_map;
        maps[0].target = default_map + strlen(default_map) + 1;
        nmaps = 1;
    }

    for (int i = 0; i < nmaps; i++) {
        maps[i].fd = -1;
        if (!target_valid(maps[i].target)) {
            fprintf(stderr, "%s: invalid target: %s\n", progname, maps[i].target);
            return 2;
        }
    }

    sigaction(SIGCHLD, &sa_chld, NULL);
    sigaction(SIGINT, &sa_term, NULL);
    sigaction(SIGTERM, &sa_term, NULL);
    signal(SIGPIPE, SIG_IGN);

    for (int i = 0; i < nmaps; i++) {
        maps[i].fd = make_listener(maps[i].listen_path, mode);
        if (maps[i].fd < 0)
            cleanup(0);
        pfds[i].fd = maps[i].fd;
        pfds[i].events = POLLIN;
        fprintf(stderr, "%s: %s -> %s\n", progname, maps[i].listen_path, maps[i].target);
    }
    if (key_path)
#ifdef XNTSRV_TLS
    {
        if (!tls_prepare())
            cleanup(0);
        fprintf(stderr, "%s: encrypting with the key %s\n", progname, key_path);
    }
#else
        fprintf(stderr, "%s: built without encryption; the key %s is not used\n", progname, key_path);
#endif

    for (;;) {
        if (poll(pfds, (nfds_t)nmaps, -1) < 0) {
            if (errno == EINTR)
                continue;
            perror(progname);
            cleanup(0);
        }
        for (int i = 0; i < nmaps; i++) {
            int client;
            pid_t pid;

            if (!(pfds[i].revents & POLLIN))
                continue;
            client = accept4(maps[i].fd, NULL, NULL, SOCK_CLOEXEC);
            if (client < 0)
                continue;
            int keyed = current_key();
            pid = fork();
            if (pid == 0) {
                int host;

                signal(SIGINT, SIG_DFL);
                signal(SIGTERM, SIG_DFL);
                for (int j = 0; j < nmaps; j++)
                    close(maps[j].fd);
                if (keyed < 0)
                    _exit(1);
                if (keyed == 0 && key_path)
                    fprintf(stderr, "%s: no key at %s yet: this connection is not encrypted"
                            " (an XNTsrv route set to enforce encryption refuses it)\n", progname, key_path);
                host = connect_target(maps[i].target);
                if (host < 0) {
                    fprintf(stderr, "%s: cannot reach %s: %s\n", progname,
                            maps[i].target, strerror(errno));
                    _exit(1);
                }
#ifdef XNTSRV_TLS
                if (keyed) {
                    SSL *ssl = tls_connect(host, maps[i].target);
                    if (!ssl)
                        _exit(1);
                    relay_tls(client, ssl, host);
                    _exit(0);
                }
#endif
                relay(client, host);
                _exit(0);
            }
            close(client);
        }
    }
}
