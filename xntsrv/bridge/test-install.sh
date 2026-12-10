#!/bin/bash
# System test for xntsrv-install.sh, xntsrv-update.sh and xntsrv-uninstall.sh.
# It installs a real service on the machine it runs on, so it is for CI: it
# needs passwordless sudo and a running systemd.
set -eu

here=$(cd "$(dirname "$0")" && pwd)

check() {
    desc=$1
    shift
    if "$@"; then
        echo "ok    $desc"
    else
        echo "FAIL  $desc" >&2
        exit 1
    fi
}

# Run a script the way the README shows it: piped into a root shell.  The
# setting makes it take the other files from this checkout; it is passed
# explicitly because sudo does not keep the environment.  Extra NAME=VALUE
# arguments are added to it.  The first install names the vsock route, which
# skips the WSL checks; the later ones keep the route it saved.
piped() { script=$1; shift; sudo env XNTSRV_BASE_URL="file://$here" "$@" bash <"$here/$script"; }

unit_has() { grep -q -- "$1" /etc/systemd/system/xntsrv-bridge.service; }

connects() { python3 -c "import socket; socket.socket(socket.AF_UNIX).connect('$1')"; }

installed() {
    check "$1: service active" systemctl is-active --quiet xntsrv-bridge
    check "$1: service enabled" systemctl is-enabled --quiet xntsrv-bridge
    check "$1: binary installed" test -x /usr/local/lib/xntsrv/xntsrv-bridge
    check "$1: socket exists" test -S /tmp/.X11-unix/X0
    check "$1: socket accepts a connection" connects /tmp/.X11-unix/X0
    check "$1: profile sets DISPLAY" sh -c 'unset DISPLAY; . /etc/profile.d/xntsrv.sh; [ "$DISPLAY" = :0 ]'
    check "$1: profile keeps an existing DISPLAY" sh -c 'DISPLAY=h:5; . /etc/profile.d/xntsrv.sh; [ "$DISPLAY" = h:5 ]'
}

audio_installed() {
    check "$1: audio socket accepts a connection" connects /run/xntsrv/pulse/native
    check "$1: profile sets PULSE_SERVER" env -i XDG_RUNTIME_DIR=/nonexistent sh -c \
        '. /etc/profile.d/xntsrv.sh; [ "$PULSE_SERVER" = unix:/run/xntsrv/pulse/native ]'
    check "$1: profile keeps an existing PULSE_SERVER" env -i PULSE_SERVER=tcp:h sh -c \
        '. /etc/profile.d/xntsrv.sh; [ "$PULSE_SERVER" = tcp:h ]'
    check "$1: ALSA plugin installed" sh -c 'ls /usr/lib/*/alsa-lib/libasound_module_pcm_pulse.so >/dev/null'
    check "$1: ALSA programs sent to PulseAudio" grep -q 'type pulse' /etc/alsa/conf.d/99-xntsrv-pulse.conf
    check "$1: PulseAudio client tools installed" command -v pactl
}

piped xntsrv-install.sh XNTSRV_ROUTE=vsock
installed install
audio_installed install
check 'install: X over vsock' unit_has '/tmp/.X11-unix/X0=vsock:2:106000'
check 'install: route saved' grep -qx 'XNTSRV_ROUTE=vsock' /usr/local/lib/xntsrv/route
# Outside WSL the key is expected in /etc/xntsrv; the bridge built from source
# with the distribution's OpenSSL can encrypt.
check 'install: the bridge is given the key' unit_has '"--key=/etc/xntsrv/user-key"'
check 'install: the bridge can encrypt' sh -c \
    'journalctl -u xntsrv-bridge -b --no-pager | grep -q "encrypting with the key /etc/xntsrv/user-key"'
session=$(mktemp -d)
python3 -c "import socket,os; os.makedirs('$session/pulse'); socket.socket(socket.AF_UNIX).bind('$session/pulse/native')"
check 'install: a session sound server is left alone' env -i XDG_RUNTIME_DIR="$session" sh -c \
    '. /etc/profile.d/xntsrv.sh; [ -z "${PULSE_SERVER:-}" ]'
piped xntsrv-install.sh
installed "install again"
audio_installed "install again"
piped xntsrv-update.sh
installed update
audio_installed update
check 'update: still vsock' unit_has '/tmp/.X11-unix/X0=vsock:2:106000'

# Without audio: X only.
piped xntsrv-install.sh XNTSRV_AUDIO=no
installed "no audio"
check 'no audio: no audio socket' sh -c '! [ -e /run/xntsrv/pulse/native ]'
check 'no audio: profile leaves PULSE_SERVER unset' env -i sh -c '. /etc/profile.d/xntsrv.sh; [ -z "${PULSE_SERVER:-}" ]'
check 'no audio: ALSA left to the machine' sh -c '! [ -e /etc/alsa/conf.d/99-xntsrv-pulse.conf ]'
piped xntsrv-update.sh
check 'no audio: kept by an update' sh -c '! [ -e /run/xntsrv/pulse/native ]'
piped xntsrv-install.sh XNTSRV_AUDIO=yes
audio_installed "audio again"
# Asked for by name, sound goes to Windows even past a session's own server.
fake_session=$(mktemp -d)
python3 -c "import socket,os; os.makedirs('$fake_session/pulse'); socket.socket(socket.AF_UNIX).bind('$fake_session/pulse/native')"
check 'audio yes: PULSE_SERVER set past a session sound server' env -i XDG_RUNTIME_DIR="$fake_session" sh -c \
    '. /etc/profile.d/xntsrv.sh; [ "$PULSE_SERVER" = unix:/run/xntsrv/pulse/native ]'

# The tcp route (everything but WSL), to a given host and display N: X on
# 6000+N, sound on 4713+N.  Kept by an update.
piped xntsrv-install.sh XNTSRV_ROUTE=tcp XNTSRV_HOST=127.0.0.1 XNTSRV_DISPLAY=3
installed tcp
audio_installed tcp
check 'tcp: X to display 3' unit_has '/tmp/.X11-unix/X0=tcp:127.0.0.1:6003'
check 'tcp: sound to display 3' unit_has '/run/xntsrv/pulse/native=tcp:127.0.0.1:4716'
piped xntsrv-update.sh
installed 'tcp update'
check 'tcp update: same host and display' unit_has '/tmp/.X11-unix/X0=tcp:127.0.0.1:6003'
check 'tcp: rejects a bad display' sh -c "! sudo env XNTSRV_ROUTE=tcp XNTSRV_DISPLAY=64 bash <'$here/xntsrv-install.sh' 2>/dev/null"
piped xntsrv-install.sh XNTSRV_ROUTE=vsock
check 'back to vsock' unit_has '/tmp/.X11-unix/X0=vsock:2:106000'

# A mapping set in the config file replaces the default ones.
sudo mkdir -p /etc/xntsrv
echo 'XNTSRV_BRIDGE_ARGS=/tmp/.X11-unix/X7=vsock:2:106000' | sudo tee /etc/xntsrv/bridge.conf >/dev/null
sudo systemctl restart xntsrv-bridge
sleep 1
check 'config: service active' systemctl is-active --quiet xntsrv-bridge
check 'config: uses the configured socket' test -S /tmp/.X11-unix/X7
check 'config: default socket not created' sh -c '! [ -e /tmp/.X11-unix/X0 ]'
sudo rm -rf /etc/xntsrv
sudo systemctl restart xntsrv-bridge
sleep 1
check 'config removed: back to the default socket' test -S /tmp/.X11-unix/X0

piped xntsrv-uninstall.sh
check 'uninstall: service stopped' sh -c '! systemctl is-active --quiet xntsrv-bridge'
check 'uninstall: files removed' sh -c \
    '! [ -e /usr/local/lib/xntsrv ] && ! [ -e /etc/systemd/system/xntsrv-bridge.service ] && ! [ -e /etc/profile.d/xntsrv.sh ] && ! [ -e /etc/alsa/conf.d/99-xntsrv-pulse.conf ]'
check 'uninstall: socket removed' sh -c '! [ -e /tmp/.X11-unix/X0 ]'
check 'uninstall: audio socket removed' sh -c '! [ -e /run/xntsrv/pulse/native ]'
check 'uninstall again: nothing to do' sh -c "sudo bash <'$here/xntsrv-uninstall.sh' | grep -q 'nothing was installed'"

# Outside WSL it takes the tcp route, and stops when XNTsrv TCP answers
# nowhere it looks and no host is given.
check 'outside WSL: tcp, refused when nothing answers' sh -c \
    "sudo bash <'$here/xntsrv-install.sh' 2>&1 | grep -q 'XNTsrv TCP does not answer'"
check 'outside WSL: nothing installed' sh -c '! [ -e /usr/local/lib/xntsrv ]'
check 'refuses without root' sh -c "! bash <'$here/xntsrv-install.sh' 2>/dev/null"

echo 'all install script checks passed'
