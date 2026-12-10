#!/bin/bash
# Installs the XNTsrv bridge inside a WSL distribution, or any other Linux
# machine that reaches Windows over the network (a VMware guest, for one).
#
#   curl -fsSL https://raw.githubusercontent.com/dimmskii/xntsrv/master/xntsrv/bridge/xntsrv-install.sh | sudo bash
#
# Routes:
#   vsock  WSL 2: the Hyper-V socket, carried by the XNTsrv WSL service, which
#          sends each WSL VM to its own Windows user's display.
#   tcp    Everything else, VMware guests included: the network, carried by
#          the XNTsrv TCP service.  A Windows user's display N is on port
#          6000+N, its sound on 4713+N.  The script looks for the Windows
#          computer at the default gateway and at the first address of each
#          network this machine is on, or is told with XNTSRV_HOST.
#          (VMware's own socket, VMCI, is broken for now: TODO item 10.)
#
# The route, host and display are remembered in /usr/local/lib/xntsrv/route,
# so running this again, or xntsrv-update.sh, keeps them.
#
# It installs:
#   /usr/local/lib/xntsrv/xntsrv-bridge       the forwarder
#   /etc/systemd/system/xntsrv-bridge.service a service that keeps it running
#   /etc/profile.d/xntsrv.sh                  DISPLAY, XAUTHORITY, the audio server and the cursor and GTK theme paths
#                                             for login shells
#   /etc/fonts/conf.d/99-xntsrv-windows-fonts.conf
#                                             WSL only: the Windows fonts, used where they are
#   /etc/alsa/conf.d/99-xntsrv-pulse.conf     sends programs that only know ALSA to the audio server
#
# For audio it also installs the distribution's ALSA plugin for PulseAudio and
# PulseAudio's client tools (pactl, paplay) when they are missing; these stay
# when XNTsrv is uninstalled.  Programs here talk to XNTsrv's audio server on
# Windows; no sound server runs in this guest.
#
# On a distribution without systemd there is no service; the profile script
# starts the bridge at login instead.  xntsrv-uninstall.sh removes all of it.
#
# Optional files in /etc/xntsrv, which this script never creates or removes:
#   bridge.conf   may set XNTSRV_BRIDGE_ARGS to replace the bridge's mappings,
#                 for example XNTSRV_BRIDGE_ARGS=/tmp/.X11-unix/X1=vsock:2:106000
#   Xauthority    the X authentication cookie, and
#   pulse-cookie  the audio one, where they cannot be read straight from
#                 Windows (guests other than WSL)
#   user-key      the Windows user's key for encrypting what the bridge sends
#                 (%LOCALAPPDATA%\XNTsrv\user-key), likewise; readable by
#                 root only.  Until it is there the bridge sends unencrypted,
#                 which XNTsrv refuses unless the route's Encryption is 1.
#
# Environment:
#   XNTSRV_BASE_URL  where to fetch the other files from (default: this repository)
#   XNTSRV_ROUTE     vsock or tcp (default: vsock under WSL 2, else tcp); when
#                    given, the checks that this machine suits it are skipped
#   XNTSRV_HOST      tcp: the Windows computer's address (default: found)
#   XNTSRV_DISPLAY   tcp: the Windows user's display number (default 0); the
#                    XNTsrv Session service gives the first user to log on :0,
#                    the next :1, and so on (HKLM\SOFTWARE\XNTsrv\Displays)
#   XNTSRV_AUDIO     yes or no: send sound to Windows or not.  By default yes,
#                    unless this machine has a sound card of its own (a VMware
#                    guest's emulated one, say), which it then keeps using.
#                    Kept, when given, like the route.
#
# SPDX-License-Identifier: MIT
set -eu

BASE_URL=${XNTSRV_BASE_URL:-https://raw.githubusercontent.com/dimmskii/xntsrv/master/xntsrv/bridge}
LIBDIR=/usr/local/lib/xntsrv
BIN=$LIBDIR/xntsrv-bridge
UNIT=/etc/systemd/system/xntsrv-bridge.service
PROFILE=/etc/profile.d/xntsrv.sh
# The Windows installer ships a ready-made static binary.
WINDOWS_COPY="/mnt/c/Program Files/XNTsrv/guest/xntsrv-bridge"
SOCKET=/tmp/.X11-unix/X0
CONFIG=/etc/xntsrv/bridge.conf
LOCAL_COOKIE=/etc/xntsrv/Xauthority
LOCAL_PULSE_COOKIE=/etc/xntsrv/pulse-cookie
LOCAL_KEY=/etc/xntsrv/user-key
# The key the bridge encrypts with, set by main; empty: none known.
KEY=''
FONTS_CONF=/etc/fonts/conf.d/99-xntsrv-windows-fonts.conf
ALSA_CONF=/etc/alsa/conf.d/99-xntsrv-pulse.conf
SETTINGS=$LIBDIR/route
# The vsock ports the XNTsrv WSL service listens on (CID 2 is the host).
VSOCK_X_PORT=106000
VSOCK_AUDIO_PORT=104713
# The XNTsrv TCP service's ports for display 0; display N adds N.
TCP_X_PORT=6000
TCP_AUDIO_PORT=4713
MAX_DISPLAY=63
# Set by choose_route.
ROUTE=''
HOST=''
DISPLAY_NUMBER=0
X_TARGET=''
AUDIO_TARGET=''
# Where programs find the audio server: under the service's runtime
# directory, or, with no systemd, where a bridge started at login can create it.
PULSE_SOCKET_SYSTEMD=/run/xntsrv/pulse/native
PULSE_SOCKET_LOGIN=/tmp/.xntsrv-pulse/native

# A sound card ALSA can play to here.  WSL has none.
has_sound_card() { grep -q '^ *[0-9]' /proc/asound/cards 2>/dev/null; }

audio_wanted() {
    case ${XNTSRV_AUDIO:-} in
        yes) return 0 ;;
        no) return 1 ;;
        *) ! has_sound_card ;;
    esac
}

say() { printf 'xntsrv-install: %s\n' "$*"; }
die() { printf 'xntsrv-install: %s\n' "$*" >&2; exit 1; }

fetch() { # fetch URL DEST
    if command -v curl >/dev/null 2>&1; then
        curl -fsSL "$1" -o "$2"
    elif command -v wget >/dev/null 2>&1; then
        wget -qO "$2" "$1"
    else
        die "curl or wget is needed to download $1"
    fi
}

# Single-quote a string for use in a generated shell script.
quote() { printf "'%s'" "$(printf '%s' "$1" | sed "s/'/'\\\\''/g")"; }

is_wsl() { grep -qi microsoft /proc/version 2>/dev/null; }
is_vmware() { grep -qi vmware /sys/class/dmi/id/sys_vendor 2>/dev/null; }
has_systemd() { [ -d /run/systemd/system ]; }

# The settings an earlier install chose, as defaults for whichever of
# XNTSRV_ROUTE, XNTSRV_HOST and XNTSRV_DISPLAY are not given now.
load_settings() {
    [ -r "$SETTINGS" ] || return 0
    while IFS='=' read -r name value; do
        case $name in
            XNTSRV_ROUTE) XNTSRV_ROUTE=${XNTSRV_ROUTE:-$value} ;;
            XNTSRV_HOST) XNTSRV_HOST=${XNTSRV_HOST:-$value} ;;
            XNTSRV_DISPLAY) XNTSRV_DISPLAY=${XNTSRV_DISPLAY:-$value} ;;
            XNTSRV_AUDIO) XNTSRV_AUDIO=${XNTSRV_AUDIO:-$value} ;;
        esac
    done <"$SETTINGS"
}

save_settings() {
    mkdir -p "$LIBDIR"
    {
        echo '# Written by xntsrv-install.sh: the route it chose, kept by xntsrv-update.sh.'
        echo "XNTSRV_ROUTE=$ROUTE"
        if [ "$ROUTE" = tcp ]; then
            echo "XNTSRV_HOST=$HOST"
            echo "XNTSRV_DISPLAY=$DISPLAY_NUMBER"
        fi
        case ${XNTSRV_AUDIO:-} in
            yes|no) echo "XNTSRV_AUDIO=$XNTSRV_AUDIO" ;;
        esac
    } >"$SETTINGS"
    chmod 0644 "$SETTINGS"
}

# True if something accepts connections at host $1, port $2, within 2 seconds.
answers() { timeout 2 bash -c 'exec 3<>"/dev/tcp/$1/$2"' _ "$1" "$2" 2>/dev/null; }

# Where the Windows computer may be: the default gateway (WSL, and most
# virtual machines' NAT), and the first address of each network this machine
# is on (VMware gives the host .1 on its NAT and host-only networks); never
# this machine's own addresses, where a local X server may answer.
host_candidates() {
    command -v ip >/dev/null 2>&1 || return 0
    {
        ip -4 route show default 2>/dev/null | awk '$2 == "via" { print $3 }'
        ip -4 -o addr show scope global 2>/dev/null | awk '{ print $4 }' | while IFS=/ read -r addr prefix; do
            [ -n "$prefix" ] && [ "$prefix" -le 30 ] || continue
            IFS=. read -r a b c d <<<"$addr"
            n=$(( ((a << 24 | b << 16 | c << 8 | d) & (0xffffffff << (32 - prefix)) & 0xffffffff) + 1 ))
            printf '%d.%d.%d.%d\n' $((n >> 24 & 255)) $((n >> 16 & 255)) $((n >> 8 & 255)) $((n & 255))
        done
    } | awk -v own="$(ip -4 -o addr show 2>/dev/null | awk '{ sub("/.*", "", $4); print $4 }' | tr '\n' ' ')" '
        BEGIN { n = split(own, a, " "); for (i = 1; i <= n; i++) seen[a[i]] = 1 }
        !seen[$0]++'
}

# The first candidate where XNTsrv TCP answers for this display.
find_host() {
    port=$((TCP_X_PORT + DISPLAY_NUMBER))
    for candidate in $(host_candidates); do
        if answers "$candidate" "$port"; then
            printf '%s' "$candidate"
            return 0
        fi
    done
    return 1
}

# Decide how the bridge reaches Windows, and check this machine suits it.
choose_route() {
    load_settings
    ROUTE=${XNTSRV_ROUTE:-}
    if [ -n "$ROUTE" ]; then
        :
    elif is_wsl; then
        ROUTE=vsock
        [ -e /dev/vsock ] || die "no /dev/vsock here; WSL 1 is not supported, convert the distribution to WSL 2"
        if [ -S /mnt/wslg/.X11-unix/X0 ]; then
            die "WSLg is active and owns display :0. Turn it off: add 'guiApplications=false' under [wsl2] in %USERPROFILE%\\.wslconfig on Windows, run 'wsl --shutdown', and run this again"
        fi
    # Broken for now, so never chosen by itself (TODO item 10): VMware's own
    # socket (VMCI), which Linux reaches as the same vsock address as WSL.
    # VMware guests take the tcp route below meanwhile.
    # elif is_vmware; then
    #     ROUTE=vsock
    #     [ -e /dev/vsock ] || die "no /dev/vsock here; install open-vm-tools so that the VMware socket driver is loaded"
    else
        ROUTE=tcp
    fi

    case $ROUTE in
        vsock)
            X_TARGET=vsock:2:$VSOCK_X_PORT
            AUDIO_TARGET=vsock:2:$VSOCK_AUDIO_PORT
            ;;
        tcp)
            DISPLAY_NUMBER=${XNTSRV_DISPLAY:-0}
            case $DISPLAY_NUMBER in
                ''|*[!0-9]*) die "XNTSRV_DISPLAY must be a display number, 0 to $MAX_DISPLAY" ;;
            esac
            DISPLAY_NUMBER=$((10#$DISPLAY_NUMBER))
            [ "$DISPLAY_NUMBER" -le "$MAX_DISPLAY" ] || die "XNTSRV_DISPLAY must be a display number, 0 to $MAX_DISPLAY"
            HOST=${XNTSRV_HOST:-}
            if [ -z "$HOST" ]; then
                say "looking for XNTsrv TCP on the network (display :$DISPLAY_NUMBER, port $((TCP_X_PORT + DISPLAY_NUMBER)))"
                HOST=$(find_host) || die "XNTsrv TCP does not answer at any address tried ($(host_candidates | tr '\n' ' ')). On Windows, start the XNTsrv TCP service in services.msc and run this again, or name the Windows computer: ... | sudo env XNTSRV_HOST=192.168.x.y bash (add XNTSRV_DISPLAY=N if your Windows user's display is not :0)"
            fi
            case $HOST in
                *[!A-Za-z0-9.:_-]*) die "XNTSRV_HOST is not a host name or address: $HOST" ;;
            esac
            X_TARGET=tcp:$HOST:$((TCP_X_PORT + DISPLAY_NUMBER))
            AUDIO_TARGET=tcp:$HOST:$((TCP_AUDIO_PORT + DISPLAY_NUMBER))
            ;;
        *) die "XNTSRV_ROUTE must be vsock or tcp" ;;
    esac
    say "route: $ROUTE (X to $X_TARGET)"
}

# Prints the distribution family: debian, fedora, suse, arch, alpine or unknown.
distro_family() {
    id='' like=''
    if [ -r /etc/os-release ]; then
        id=$(. /etc/os-release && printf '%s' "${ID:-}")
        like=$(. /etc/os-release && printf '%s' "${ID_LIKE:-}")
    fi
    for word in $id $like; do
        case $word in
            debian|ubuntu) echo debian; return ;;
            fedora|rhel|centos) echo fedora; return ;;
            suse|opensuse*|sles) echo suse; return ;;
            arch) echo arch; return ;;
            alpine) echo alpine; return ;;
        esac
    done
    echo unknown
}

# The distribution's OpenSSL headers, for a bridge that can encrypt.
openssl_headers() { [ -e /usr/include/openssl/ssl.h ]; }

install_openssl_headers() {
    family=$(distro_family)
    say "installing OpenSSL's development files ($family)"
    case $family in
        debian) apt-get update -q && DEBIAN_FRONTEND=noninteractive apt-get install -y -q libssl-dev ;;
        fedora) dnf install -y openssl-devel ;;
        suse) zypper --non-interactive install libopenssl-devel ;;
        arch) pacman -S --noconfirm --needed openssl ;;
        alpine) apk add openssl-dev ;;
        *) false ;;
    esac
}

install_compiler() {
    family=$(distro_family)
    say "installing a C compiler ($family)"
    case $family in
        debian) apt-get update -q && DEBIAN_FRONTEND=noninteractive apt-get install -y -q gcc libc6-dev ;;
        fedora) dnf install -y gcc glibc-devel ;;
        suse) zypper --non-interactive install gcc glibc-devel linux-glibc-devel ;;
        arch) pacman -S --noconfirm --needed gcc ;;
        alpine) apk add gcc musl-dev linux-headers ;;
        *) die "no C compiler found and this distribution is not recognised; install gcc and run this again" ;;
    esac
}

# Put a working bridge binary at $BIN: the copy from the Windows install when
# it runs on this machine, otherwise one built from source.
install_binary() {
    tmp=$(mktemp -d)
    trap 'rm -rf "$tmp"' EXIT

    if [ -f "$WINDOWS_COPY" ] && cp "$WINDOWS_COPY" "$tmp/xntsrv-bridge" && chmod 0755 "$tmp/xntsrv-bridge" &&
        "$tmp/xntsrv-bridge" --help >/dev/null 2>&1; then
        say "using the bridge shipped with the Windows install"
    else
        command -v cc >/dev/null 2>&1 || command -v gcc >/dev/null 2>&1 || install_compiler
        say "building the bridge from source"
        fetch "$BASE_URL/xntsrv-bridge.c" "$tmp/xntsrv-bridge.c"
        fetch "$BASE_URL/xntsrv-tls.h" "$tmp/xntsrv-tls.h"
        compiler=$(command -v cc || command -v gcc)
        # With the distribution's OpenSSL it can encrypt; with OpenSSL older
        # than 3.5 the key exchange is X25519 alone, without ML-KEM.
        if { openssl_headers || install_openssl_headers; } &&
            "$compiler" -O2 -DXNTSRV_TLS -o "$tmp/xntsrv-bridge" "$tmp/xntsrv-bridge.c" -lssl -lcrypto; then
            say "built with the distribution's OpenSSL, for encryption"
        else
            "$compiler" -O2 -o "$tmp/xntsrv-bridge" "$tmp/xntsrv-bridge.c"
            say "built WITHOUT encryption: install your distribution's OpenSSL development files and run this again"
        fi
    fi

    mkdir -p "$(dirname "$BIN")"
    install -m 0755 "$tmp/xntsrv-bridge" "$BIN"
}

# Where the bridge finds its key: beside the Windows cookies under WSL, in
# /etc/xntsrv elsewhere.  Prints nothing when that is not known.
bridge_key() {
    cookie=$(windows_cookie)
    if [ -n "$cookie" ]; then
        printf '%s/user-key' "$(dirname "$cookie")"
    elif ! is_wsl; then
        printf '%s' "$LOCAL_KEY"
    fi
}

# The --key option for a systemd unit: quoted, with % doubled.
unit_key_option() {
    [ -n "$KEY" ] || return 0
    printf '"--key=%s" ' "$(printf '%s' "$KEY" | sed 's/%/%%/g; s/\\/\\\\/g; s/"/\\"/g')"
}

# The bridge's LISTEN=TARGET mappings: X, and audio unless left out.
bridge_args() {
    printf '%s=%s' "$SOCKET" "$X_TARGET"
    if audio_wanted; then
        printf ' %s=%s' "$1" "$AUDIO_TARGET"
    fi
}

# Stop whatever bridge is running, so the new one can take the socket.
stop_existing() {
    if has_systemd; then
        systemctl stop xntsrv-bridge.service 2>/dev/null || true
    fi
    pkill -x xntsrv-bridge 2>/dev/null || true
    # A socket left by a bridge someone ran by hand; the service may not be
    # allowed to replace another user's file.
    if is_wsl && [ -S "$SOCKET" ]; then
        rm -f "$SOCKET"
    fi
}

install_service() {
    cat >"$UNIT" <<EOF
[Unit]
Description=XNTsrv bridge (X11 and audio sockets to XNTsrv on Windows)
Documentation=https://github.com/dimmskii/xntsrv

[Service]
Environment="XNTSRV_BRIDGE_ARGS=$(bridge_args "$PULSE_SOCKET_SYSTEMD")"
# XNTSRV_BRIDGE_ARGS, when set there, replaces the mappings above.
EnvironmentFile=-$CONFIG
ExecStart=$BIN $(unit_key_option)\$XNTSRV_BRIDGE_ARGS
Restart=always
RestartSec=2
# /run/xntsrv, for the audio socket.
RuntimeDirectory=xntsrv
# The bridge only needs to create its sockets and open others.
NoNewPrivileges=yes
CapabilityBoundingSet=
ProtectSystem=strict
ProtectHome=yes
ReadWritePaths=/tmp
RestrictAddressFamilies=AF_UNIX AF_VSOCK AF_INET AF_INET6

[Install]
WantedBy=multi-user.target
EOF
    systemctl daemon-reload
    systemctl enable --now xntsrv-bridge.service >/dev/null 2>&1 || true
    sleep 1
    if ! systemctl is-active --quiet xntsrv-bridge.service; then
        journalctl -u xntsrv-bridge.service -n 20 --no-pager 2>/dev/null || true
        die "the xntsrv-bridge service did not start; its last messages are above. If display :0 belongs to an X server on this machine, give the bridge another socket in $CONFIG"
    fi
    say "service xntsrv-bridge is running"
}

# Where Windows keeps the current user's X authentication cookie, as a Linux
# path.  Prints nothing when it cannot be worked out.
windows_cookie() {
    cmd=/mnt/c/Windows/System32/cmd.exe
    [ -x "$cmd" ] || return 0
    dir=$(cd /mnt/c 2>/dev/null && "$cmd" /c 'echo %LOCALAPPDATA%' 2>/dev/null | tr -d '\r' | head -n 1) || return 0
    case $dir in
        ?:\\*) ;;
        *) return 0 ;;
    esac
    dir=$(wslpath -u "$dir" 2>/dev/null) || return 0
    printf '%s/XNTsrv/Xauthority' "$dir"
}

install_profile() {
    cookie=$(windows_cookie)
    if has_systemd; then
        pulse_socket=$PULSE_SOCKET_SYSTEMD
    else
        pulse_socket=$PULSE_SOCKET_LOGIN
    fi
    mkdir -p "$(dirname "$PROFILE")"
    {
        echo '# XNTsrv: send X11 programs to the XNTsrv X server on Windows.'
        echo '# Written by xntsrv-install.sh; removed by xntsrv-uninstall.sh.'
        echo '[ -n "${DISPLAY:-}" ] || export DISPLAY=:0'
        echo 'if [ -z "${XAUTHORITY:-}" ]; then'
        if [ -n "$cookie" ]; then
            echo "    export XAUTHORITY=$(quote "$cookie")"
        elif ! is_wsl; then
            # No Windows drive to read it from: use a copy placed on this machine.
            echo "    [ -r $LOCAL_COOKIE ] && export XAUTHORITY=$LOCAL_COOKIE"
        else
            # Not known at install time: take the first cookie found at login.
            echo '    for _xntsrv in /mnt/c/Users/*/AppData/Local/XNTsrv/Xauthority; do'
            echo '        [ -r "$_xntsrv" ] && export XAUTHORITY="$_xntsrv" && break'
            echo '    done'
            echo '    unset _xntsrv'
        fi
        echo 'fi'
        if audio_wanted; then
            # PULSE_SERVER set already: leave it be.  A sound server of this
            # session's own (a desktop guest's PipeWire or PulseAudio) is
            # left be too, unless XNTSRV_AUDIO=yes asked for Windows.
            if [ "${XNTSRV_AUDIO:-}" = yes ]; then
                echo '# Audio: to the XNTsrv audio server on Windows (XNTSRV_AUDIO=yes), even past a sound server of this session.'
                echo "if [ -z \"\${PULSE_SERVER:-}\" ]; then"
            else
                echo '# Audio: to the XNTsrv audio server on Windows, unless this session has its own.'
                echo "if [ -z \"\${PULSE_SERVER:-}\" ] && ! [ -S \"\${XDG_RUNTIME_DIR:-/nonexistent}/pulse/native\" ]; then"
            fi
            echo "    export PULSE_SERVER=unix:$pulse_socket"
            echo '    if [ -z "${PULSE_COOKIE:-}" ]; then'
            if [ -n "$cookie" ]; then
                echo "        export PULSE_COOKIE=$(quote "$(dirname "$cookie")/pulse-cookie")"
            elif ! is_wsl; then
                echo "        [ -r $LOCAL_PULSE_COOKIE ] && export PULSE_COOKIE=$LOCAL_PULSE_COOKIE"
            else
                echo '        for _xntsrv in /mnt/c/Users/*/AppData/Local/XNTsrv/pulse-cookie; do'
                echo '            [ -r "$_xntsrv" ] && export PULSE_COOKIE="$_xntsrv" && break'
                echo '        done'
                echo '        unset _xntsrv'
            fi
            echo '    fi'
            echo 'fi'
        fi
        if [ -n "$cookie" ]; then
            # XNTsrv converts the Windows pointer scheme into an X cursor theme
            # beside the cookie; put it where programs look for cursor themes.
            icons="$(dirname "$cookie")/share/icons"
            echo "case \":\${XCURSOR_PATH:-}:\" in"
            echo "    *:$(quote "$icons"):*) ;;"
            echo "    *) export XCURSOR_PATH=$(quote "$icons")\":\${XCURSOR_PATH:-\$HOME/.icons:/usr/share/icons:/usr/share/pixmaps}\" ;;"
            echo 'esac'
            # ...and the GTK themes it generates, on the data path GTK searches.
            data="$(dirname "$cookie")/share"
            echo "case \":\${XDG_DATA_DIRS:-}:\" in"
            echo "    *:$(quote "$data"):*) ;;"
            echo "    *) export XDG_DATA_DIRS=$(quote "$data")\":\${XDG_DATA_DIRS:-/usr/local/share:/usr/share}\" ;;"
            echo 'esac'
        fi
        if ! has_systemd; then
            echo '# No systemd here, so nothing else keeps the bridge running.'
            echo "if ! pgrep -x xntsrv-bridge >/dev/null 2>&1; then"
            echo '    mkdir -p "$HOME/.cache"'
            key_option=''
            if [ -n "$KEY" ]; then
                key_option="--key=$(quote "$KEY") "
            fi
            echo "    (setsid $BIN $key_option$(bridge_args "$pulse_socket") >>\"\$HOME/.cache/xntsrv-bridge.log\" 2>&1 &)"
            echo 'fi'
        fi
    } >"$PROFILE"
    chmod 0644 "$PROFILE"
    if [ -n "$cookie" ]; then
        say "X authentication cookie: $cookie"
    elif ! is_wsl; then
        say "X authentication: copy %LOCALAPPDATA%\\XNTsrv\\Xauthority from Windows to $LOCAL_COOKIE on this machine"
        if audio_wanted; then
            say "audio: likewise %LOCALAPPDATA%\\XNTsrv\\pulse-cookie to $LOCAL_PULSE_COOKIE"
        fi
    else
        say "could not ask Windows where the cookie is; login shells will look for it under /mnt/c/Users"
    fi
}

# Lets X programs use the fonts installed on Windows, read where they are,
# so that they get Windows' own Segoe UI and Consolas rather than fonts of
# other sizes.  Nothing is copied.
install_fonts() {
    is_wsl && [ -d /mnt/c/Windows/Fonts ] || return 0
    dirs=/mnt/c/Windows/Fonts
    # Fonts installed for one user only.
    cookie=$(windows_cookie)
    if [ -n "$cookie" ]; then
        own="$(dirname "$(dirname "$cookie")")/Microsoft/Windows/Fonts"
        [ -d "$own" ] && dirs="$dirs
$own"
    fi
    mkdir -p "$(dirname "$FONTS_CONF")"
    {
        echo '<?xml version="1.0"?>'
        echo '<!DOCTYPE fontconfig SYSTEM "urn:fontconfig:fonts.dtd">'
        echo '<!-- XNTsrv: the fonts installed on Windows.  Written by xntsrv-install.sh;'
        echo '     removed by xntsrv-uninstall.sh. -->'
        echo '<fontconfig>'
        printf '%s\n' "$dirs" | while IFS= read -r dir; do
            printf '  <dir>%s</dir>\n' "$(printf '%s' "$dir" | sed 's/&/\&amp;/g; s/</\&lt;/g; s/>/\&gt;/g')"
        done
        echo '</fontconfig>'
    } >"$FONTS_CONF"
    chmod 0644 "$FONTS_CONF"
    if command -v fc-cache >/dev/null 2>&1; then
        say "indexing the Windows fonts (only this once; it can take a minute)"
        printf '%s\n' "$dirs" | while IFS= read -r dir; do fc-cache "$dir" >/dev/null 2>&1 || true; done
    fi
    say "Windows fonts: $(printf '%s' "$dirs" | tr '\n' ' ')"
}

# The ALSA plugin that sends ALSA programs to a PulseAudio server, and
# PulseAudio's client tools, from the distribution.  Programs that speak
# PulseAudio (or PipeWire's PulseAudio interface) bring their own client
# library; programs that only know ALSA need the plugin.
pulse_plugin_present() {
    for dir in /usr/lib /usr/lib64 /usr/lib/*-linux-gnu*; do
        [ -e "$dir/alsa-lib/libasound_module_pcm_pulse.so" ] && return 0
    done
    return 1
}

install_audio_packages() {
    if pulse_plugin_present && command -v pactl >/dev/null 2>&1; then
        return 0
    fi
    family=$(distro_family)
    say "installing the ALSA plugin for PulseAudio and PulseAudio's client tools ($family)"
    case $family in
        debian) apt-get update -q && DEBIAN_FRONTEND=noninteractive apt-get install -y -q --no-install-recommends libasound2-plugins pulseaudio-utils ;;
        fedora) dnf install -y alsa-plugins-pulseaudio pulseaudio-utils ;;
        suse) zypper --non-interactive install alsa-plugins-pulse pulseaudio-utils ;;
        arch) pacman -S --noconfirm --needed alsa-plugins libpulse ;;
        alpine) apk add alsa-plugins-pulse pulseaudio-utils ;;
        *) false ;;
    esac || say "could not install them; programs that only know ALSA will have no sound (install your distribution's ALSA PulseAudio plugin by hand)"
}

install_audio() {
    install_audio_packages
    if pulse_plugin_present; then
        mkdir -p "$(dirname "$ALSA_CONF")"
        {
            echo '# XNTsrv: programs that only know ALSA play through PulseAudio, which'
            echo '# reaches the XNTsrv audio server on Windows.  Written by xntsrv-install.sh;'
            echo '# removed by xntsrv-uninstall.sh.'
            echo 'pcm.!default { type pulse }'
            echo 'ctl.!default { type pulse }'
        } >"$ALSA_CONF"
        chmod 0644 "$ALSA_CONF"
    fi
}

main() {
    [ "$(id -u)" = 0 ] || die "this needs root; run it with sudo"

    choose_route
    KEY=$(bridge_key)
    case ${XNTSRV_AUDIO:-} in
        ''|yes|no) ;;
        *) die "XNTSRV_AUDIO must be yes or no" ;;
    esac
    stop_existing
    install_binary
    save_settings
    install_profile
    install_fonts
    if audio_wanted; then
        install_audio
    else
        # Sound left out now, perhaps not before: ALSA programs go back to
        # this machine's own sound devices.
        rm -f "$ALSA_CONF"
    fi
    if has_systemd; then
        install_service
        say "manage it with: systemctl status xntsrv-bridge, journalctl -u xntsrv-bridge"
    else
        say "no systemd here: the bridge starts with your next login shell (log: ~/.cache/xntsrv-bridge.log)"
    fi
    if [ "$ROUTE" = tcp ]; then
        say "on Windows, the XNTsrv TCP service must be running (services.msc; set it to Automatic to keep it)"
        if audio_wanted; then
            say "for sound over the network, set the Audio value (REG_DWORD, 1) under HKLM\\SOFTWARE\\XNTsrv\\TCP on Windows"
        fi
    fi
    if [ -z "$KEY" ]; then
        say "encryption: off, since the key's place on Windows is not known here"
    elif [ -r "$KEY" ]; then
        say "encryption: with the key $KEY"
    elif is_wsl; then
        say "encryption: the key $KEY appears when XNTsrv starts on Windows; until then the bridge cannot connect"
    else
        say "encryption: copy %LOCALAPPDATA%\\XNTsrv\\user-key from Windows to $KEY (sudo install -m 0600 user-key $KEY); until then the bridge cannot connect, unless HKLM\\SOFTWARE\\XNTsrv\\TCP\\Encryption is 1 on Windows"
    fi
    if audio_wanted; then
        say "audio: programs reach XNTsrv's audio server on Windows (check from a new terminal with: pactl info)"
    elif [ -z "${XNTSRV_AUDIO:-}" ]; then
        say "audio: left to this machine's own sound card (XNTSRV_AUDIO=yes sends it to Windows instead)"
    fi
    say "done. Start XNTsrv on Windows, open a new terminal, and run a graphical program."
}

main "$@"
