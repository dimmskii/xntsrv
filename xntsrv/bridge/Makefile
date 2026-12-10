CC ?= cc
CFLAGS ?= -O2 -Wall -Wextra
PREFIX ?= /usr/local

# OPENSSL=DIR: an OpenSSL (3.5 or later for ML-KEM) built with include/ and
# lib/ under DIR, linked in statically, so that the bridge can encrypt (--key).
# Without it the bridge speaks unencrypted only.  build-openssl.sh makes one.
OPENSSL ?=
ifneq ($(OPENSSL),)
TLS_CFLAGS = -DXNTSRV_TLS -I$(OPENSSL)/include
TLS_LIBS = $(OPENSSL)/lib/libssl.a $(OPENSSL)/lib/libcrypto.a -lpthread
endif

xntsrv-bridge: xntsrv-bridge.c xntsrv-tls.h
	$(CC) $(CFLAGS) $(TLS_CFLAGS) $(LDFLAGS) -o $@ $< $(TLS_LIBS)

# The far end of test.sh's encrypted test; needs OPENSSL.
test-tls-peer: test-tls-peer.c xntsrv-tls.h
	$(CC) $(CFLAGS) $(TLS_CFLAGS) $(LDFLAGS) -o $@ $< $(TLS_LIBS)

static: LDFLAGS += -static -s
static: xntsrv-bridge

install: xntsrv-bridge
	install -D -m 0755 xntsrv-bridge $(DESTDIR)$(PREFIX)/lib/xntsrv/xntsrv-bridge

clean:
	rm -f xntsrv-bridge test-tls-peer

.PHONY: static install clean
