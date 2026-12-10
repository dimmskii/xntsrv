#!/bin/sh
# End-to-end test: client -> Unix socket -> xntsrv-bridge -> target echo server.
# Usage: test.sh PATH_TO_BRIDGE [unix | vsock | tls PATH_TO_TEST_TLS_PEER]
# tls: the bridge encrypts with a key, and test-tls-peer, holding the same
# key, plays the XNTsrv service; a bridge with another key gets nothing through.
set -eu
bridge=$1
kind=${2:-unix}
tmp=$(mktemp -d)
trap 'kill $spid $bpid 2>/dev/null || true; rm -rf "$tmp"' EXIT

if [ "$kind" = tls ]; then
    peer=$3
    head -c 32 /dev/urandom >"$tmp/key"
    head -c 32 /dev/urandom >"$tmp/other-key"
    "$peer" "$tmp/target" "$tmp/key" 2>"$tmp/peer.log" &
    spid=$!
    sleep 0.5
    send() { # send SOCKET: what comes back, or a mismatch
        python3 -c "
import socket
c = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
c.connect('$1')
payload = b'xntsrv' * 50000
got = b''
try:
    c.sendall(payload); c.shutdown(socket.SHUT_WR)
    while (d := c.recv(65536)):
        got += d
except OSError:
    print('closed'); raise SystemExit
print('ok' if got == payload.upper() else 'mismatch %d/%d' % (len(got), len(payload)))
"
    }
    "$bridge" --key "$tmp/key" "$tmp/sub/X0=unix:$tmp/target" 2>"$tmp/bridge.log" &
    bpid=$!
    sleep 0.5
    out=$(send "$tmp/sub/X0")
    echo "tls: $out ($(tail -n 1 "$tmp/peer.log"))"
    [ "$out" = ok ]
    grep -q 'TLSv1.3, TLS_AES_256_GCM_SHA384\|TLSv1.3, TLS_CHACHA20_POLY1305_SHA256' "$tmp/peer.log"
    grep -q 'X25519MLKEM768' "$tmp/peer.log" || echo "tls: note: no ML-KEM (OpenSSL older than 3.5)"
    kill $bpid
    # Processors without AES instructions get ChaCha20-Poly1305.
    XNTSRV_TLS_CIPHER=chacha "$bridge" --key "$tmp/key" "$tmp/sub/X2=unix:$tmp/target" 2>"$tmp/bridge3.log" &
    bpid=$!
    sleep 0.5
    out=$(send "$tmp/sub/X2")
    echo "tls, ChaCha20: $out ($(tail -n 1 "$tmp/peer.log"))"
    [ "$out" = ok ]
    tail -n 1 "$tmp/peer.log" | grep -q TLS_CHACHA20_POLY1305_SHA256
    kill $bpid
    "$bridge" --key "$tmp/other-key" "$tmp/sub/X1=unix:$tmp/target" 2>"$tmp/bridge2.log" &
    bpid=$!
    sleep 0.5
    out=$(send "$tmp/sub/X1")
    echo "tls, another key: $out (refused, as it should be)"
    case $out in closed|'mismatch 0/300000') ;; *) exit 1 ;; esac
    grep -q 'encrypted connection to .* failed' "$tmp/bridge2.log"
    exit 0
fi

if [ "$kind" = vsock ]; then
    target=vsock:1:106000   # CID 1 is loopback; needs the vsock_loopback module
    family="socket.AF_VSOCK"; addr="(1, 106000)"
else
    target=unix:$tmp/target
    family="socket.AF_UNIX"; addr="'$tmp/target'"
fi

# Echo server that upper-cases what it receives until the client half-closes.
python3 -c "
import socket
s = socket.socket($family, socket.SOCK_STREAM)
s.bind($addr); s.listen(4)
while True:
    c, _ = s.accept()
    while (d := c.recv(65536)):
        c.sendall(d.upper())
    c.close()
" &
spid=$!
sleep 0.5

"$bridge" "$tmp/sub/X0=$target" &
bpid=$!
sleep 0.5

out=$(python3 -c "
import socket
c = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
c.connect('$tmp/sub/X0')
payload = b'xntsrv' * 50000
c.sendall(payload); c.shutdown(socket.SHUT_WR)
got = b''
while (d := c.recv(65536)):
    got += d
print('ok' if got == payload.upper() else 'mismatch %d/%d' % (len(got), len(payload)))
")
echo "$kind: $out"
[ "$out" = ok ]
