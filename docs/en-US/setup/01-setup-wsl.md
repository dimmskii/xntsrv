# WSL: the bridge

Linux programs talk to an X server through a Unix socket, `/tmp/.X11-unix/X0`, and to a sound server through another, here `/run/xntsrv/pulse/native`. The **bridge** is a small program that listens on those sockets inside WSL and passes each connection to Windows over the Hyper-V socket, **encrypted** with your Windows user's key. Install it once in every distribution you want graphics and sound in:

```sh
curl -fsSL https://raw.githubusercontent.com/dimmskii/xntsrv/master/xntsrv/bridge/xntsrv-install.sh | sudo bash
```

To install the scripts of a given release instead of the latest, put its tag in place of `master` (for example `v0.1.6`).

That installs:

| File | Purpose |
|---|---|
| `/usr/local/lib/xntsrv/xntsrv-bridge` | The bridge. Taken from the Windows install, which builds it with OpenSSL 3.5 (TLS with the post-quantum key exchange); without that copy, built from source with your distribution's OpenSSL. |
| `/etc/systemd/system/xntsrv-bridge.service` | Keeps the bridge running, and gives it the path of your key. On a distribution without systemd there is no service, and the bridge starts with your login shell instead. |
| `/etc/profile.d/xntsrv.sh` | Sets `DISPLAY`, `XAUTHORITY`, `PULSE_SERVER`, `PULSE_COOKIE` and the cursor and GTK theme paths for login shells. |
| `/etc/fonts/conf.d/99-xntsrv-windows-fonts.conf` | Lets X programs use the fonts installed on Windows, read where they are, so they get Segoe UI and Consolas. Nothing is copied. |
| `/etc/alsa/conf.d/99-xntsrv-pulse.conf` | Sends programs that only know ALSA to the sound server. |
| `/usr/local/lib/xntsrv/route` | The route, host and sound choices the script made, which the update script keeps. |

**Encryption needs nothing from you under WSL:** the bridge reads your key, `%LOCALAPPDATA%\XNTsrv\user-key`, through `/mnt/c`, the same way it reads your cookies, and the XNTsrv WSL service only accepts encrypted connections. The script's last lines say which key it found. Check from a terminal with:

```sh
journalctl -u xntsrv-bridge | grep -i encrypt
```

For sound the script also installs your distribution's ALSA plugin for PulseAudio and PulseAudio's client tools (`pactl`, `paplay`) if they are missing. No sound server runs inside WSL. To leave sound out, run the script with `XNTSRV_AUDIO=no` (`… | sudo env XNTSRV_AUDIO=no bash`); `XNTSRV_AUDIO=yes` puts it back, and the update script keeps the choice. A machine with a sound card of its own keeps using it unless you give `XNTSRV_AUDIO=yes`, and so does a desktop session's own sound server (PipeWire or PulseAudio).

## Updating and removing

```sh
curl -fsSL https://raw.githubusercontent.com/dimmskii/xntsrv/master/xntsrv/bridge/xntsrv-update.sh | sudo bash
curl -fsSL https://raw.githubusercontent.com/dimmskii/xntsrv/master/xntsrv/bridge/xntsrv-uninstall.sh | sudo bash
```

The update stops the bridge before it installs the new one. **Run it from a terminal that is not itself an XNTsrv window** (Windows Terminal, say): a terminal shown through the bridge closes when the bridge stops, and takes the update with it. From such a terminal, run it detached instead:

```sh
sudo -v
curl -fsSL https://raw.githubusercontent.com/dimmskii/xntsrv/master/xntsrv/bridge/xntsrv-update.sh -o /tmp/xntsrv-update.sh
sudo setsid bash /tmp/xntsrv-update.sh </dev/null >/tmp/xntsrv-update.log 2>&1 &
```

Uninstalling leaves the distribution packages installed for sound.

WSL only? Skip the next two pages: go on to [Using XNTsrv](../usage/00-usage.md).

<!-- Page footer: previous, contents, next, in the reading order of README.md. -->

---

← [Installation on Windows](00-installation.md) · [Contents](../README.md) · [Other Linux machines and VMware guests (TCP)](02-setup-tcp.md) →

<!-- /Page footer -->
