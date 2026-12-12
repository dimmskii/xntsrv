# Changelog

Each release's section becomes its release notes on GitHub (the release
workflow copies it), so write it for people installing XNTsrv.

## 0.2.1-beta1

The first beta of XNTsrv 0.2: games and fullscreen programs work as they
should, and the setup wizard installs the WSL bridge itself. It includes the
security fix of 0.1.6-beta2. **Please try it and report what does not work**
(GitHub issues).

### New

- **The mouse in games.** Games that read the mouse's own movement (SDL's
  relative mouse mode: every Quake engine, and most SDL games) no longer
  spin endlessly. They get the mouse's real, unaccelerated movement, which
  does not stop at the edge of the screen; the pointer is hidden and kept
  inside the game window while the game holds it, and let go when you
  switch away.
- **Fullscreen.** Programs that ask for fullscreen get it: no frame, the
  whole monitor, the taskbar out of the way, and their window back where it
  was when they leave it. That covers games, a browser's F11 and its video
  fullscreen (YouTube), and anything else that asks the standard way.
- **The wizard sets up WSL completely:** it lists your WSL distributions,
  installs the bridge in the ones you tick, and says what it will do on a
  summary page before doing it.
- **An icon of its own.**

### Fixed

- The X server cookie fix from 0.1.6-beta2: on about one installation in
  16, programs on the computer could connect without the cookie.
- GTK and Qt programs (Firefox, say) now see that a window manager is
  running, so they use what it offers, fullscreen among it.

**Install:** run `xntsrv-0.2.1-beta1-setup.exe` on Windows, over an earlier
version if you have one (it is not code-signed yet, so SmartScreen warns:
"More info", then "Run anyway"); your settings are kept. At the end, the
**Bridge Service Setup Wizard** sets up the services and installs the bridge
in your WSL distributions. Turn WSLg off and restart WSL first. To install
the bridge by hand instead, in a distribution:

```sh
curl -fsSL https://raw.githubusercontent.com/dimmskii/xntsrv/v0.2.1-beta1/xntsrv/bridge/xntsrv-install.sh | sudo env XNTSRV_BASE_URL=https://raw.githubusercontent.com/dimmskii/xntsrv/v0.2.1-beta1/xntsrv/bridge bash
```

See the [installation guide](https://github.com/dimmskii/xntsrv/blob/v0.2.1-beta1/docs/en-US/setup/00-installation.md)
for the details. The version is 0.2.1.9100 (Apps, and each program's
`--version`).

### Known limits

- The installer is not code-signed yet.
- The VMware socket route is turned off for now; VMware guests use the TCP
  route.
- OpenGL through the X server is limited to OpenGL 1.4, and programs in WSL
  draw in software by default, so 3D games are slow at large sizes.
- Pointers that invert what is under them in Windows (the text I-beam, in
  some schemes) are drawn black.

## 0.1.6-beta2

The second beta of XNTsrv 0.1.6. **It fixes a security problem in
0.1.6-beta1: please upgrade.**

### Fixed

- **Programs on your computer could reach the X server without its
  cookie.** The cookie is a random secret; the server read its file as
  text, and Windows takes one particular byte as the end of a text file.
  About one cookie in 16 holds that byte, and on those installations the
  server read no cookie at all, so any program on the computer could
  connect to it: see what is on your screen and type into your windows.
  Other computers could get in the same way only through XNTsrv's TCP
  route with its encryption set to optional or disabled; with the default,
  enforced, only connections holding your key get through. The file is now
  read as it is, and your cookie stays the same across the upgrade.
- The server reads the cookie file again whenever it changes, not only when
  it gets newer: a file replaced within the same second was missed.

**Install:** run `xntsrv-0.1.6-beta2-setup.exe` on Windows over beta1 (it is
not code-signed yet, so SmartScreen warns: "More info", then "Run anyway");
your settings are kept. On a new installation, the **Bridge Service Setup
Wizard** at the end sets up the services. Turn WSLg off and restart WSL,
then install the bridge in each WSL distribution (installations of beta1's
bridge need nothing new):

```sh
curl -fsSL https://raw.githubusercontent.com/dimmskii/xntsrv/v0.1.6-beta2/xntsrv/bridge/xntsrv-install.sh | sudo env XNTSRV_BASE_URL=https://raw.githubusercontent.com/dimmskii/xntsrv/v0.1.6-beta2/xntsrv/bridge bash
```

See the [installation guide](https://github.com/dimmskii/xntsrv/blob/v0.1.6-beta2/docs/en-US/setup/00-installation.md)
for the details. The version is 0.1.6.9200 (Apps, and each program's
`--version`). Everything else is as in 0.1.6-beta1, below.

## 0.1.6-beta1

The first beta of XNTsrv 0.1.6, its first release: an X server for Windows,
based on VcXsrv, made to give WSL graphical Linux programs and sound with
nothing to set up, as an alternative to WSLg. **Please try it and report what
does not work** (GitHub issues); 0.1.6 itself follows once it has been tried
more widely.

**Install:** run `xntsrv-0.1.6-beta1-setup.exe` on Windows (it is not
code-signed yet, so SmartScreen warns: "More info", then "Run anyway"). At
the end, the **Bridge Service Setup Wizard** sets up the services: whether
XNTsrv starts when you log in, the WSL and TCP routes, and their sound and
encryption. Turn WSLg off and restart WSL, then install the bridge in each
WSL distribution:

```sh
curl -fsSL https://raw.githubusercontent.com/dimmskii/xntsrv/v0.1.6-beta1/xntsrv/bridge/xntsrv-install.sh | sudo env XNTSRV_BASE_URL=https://raw.githubusercontent.com/dimmskii/xntsrv/v0.1.6-beta1/xntsrv/bridge bash
```

See the [installation guide](https://github.com/dimmskii/xntsrv/blob/v0.1.6-beta1/docs/en-US/setup/00-installation.md)
for the details, and [Other Linux machines](https://github.com/dimmskii/xntsrv/blob/v0.1.6-beta1/docs/en-US/setup/02-setup-tcp.md)
for VMware guests and the like. The version is 0.1.6.9100 (Apps, and each
program's `--version`).

### What's in it

- **WSL without the network:** Linux programs reach Windows over the Hyper-V
  socket, so firewalls, VPNs and network changes do not get in the way.
- **Encrypted, per user, by default:** everything the bridge sends is
  encrypted (TLS 1.3 with a key kept in your Windows profile, and a
  post-quantum key exchange, X25519 + ML-KEM-768), and unencrypted
  connections are refused unless you allow them. The key also decides whose
  display a connection reaches.
- **Several Windows users at once:** each user gets their own display and
  sound server, and each user's WSL reaches their own.
- **Set up with a wizard:** the Bridge Service Setup Wizard (Start menu,
  XNTsrv) sets the services up, and can be run again any time.
- **Sound:** Linux programs play and record through Windows, using a
  PulseAudio build of our own that lets go of the sound devices when idle.
- **Looks like Windows:** X programs follow your Windows settings: display
  scale, fonts and font smoothing, pointer scheme, light or dark mode,
  classic colours, and the console's look for terminals.
- **Other Linux machines** (VMware guests, say) reach XNTsrv over the local
  network through the XNTsrv TCP service, also encrypted.
- **Up to date:** the X server carries the xorg-server security fixes
  published since VcXsrv's last release, and OpenSSL 3.5.

### Known limits

- The installer is not code-signed yet.
- The VMware socket route is turned off for now; VMware guests use the TCP
  route.
- OpenGL through the X server is limited to OpenGL 1.4; programs render in
  software inside the guest by default, or with Mesa's Direct3D 12 driver
  under WSL.
- The wizard does not install the bridge in your WSL distributions yet; run
  the install script above in each.

## 0.1.6

The first release of XNTsrv: an X server for Windows, based on VcXsrv, made to
give WSL graphical Linux programs and sound with nothing to set up, as an
alternative to WSLg.

**Install:** run `xntsrv-0.1.6-setup.exe` on Windows (it is not code-signed
yet, so SmartScreen warns: "More info", then "Run anyway"), turn WSLg off and
restart WSL, then install the bridge in each WSL distribution:

```sh
curl -fsSL https://raw.githubusercontent.com/dimmskii/xntsrv/v0.1.6/xntsrv/bridge/xntsrv-install.sh | sudo bash
```

See the [installation guide](https://github.com/dimmskii/xntsrv/blob/v0.1.6/docs/en-US/setup/00-installation.md)
for the details, and [Other Linux machines](https://github.com/dimmskii/xntsrv/blob/v0.1.6/docs/en-US/setup/02-setup-tcp.md)
for VMware guests and the like.

### What's in it

- **WSL without the network:** Linux programs reach Windows over the Hyper-V
  socket, the way WSL itself talks to Windows, so firewalls, VPNs and network
  changes do not get in the way.
- **Encrypted, per user:** everything the bridge sends is encrypted (TLS 1.3
  with a key kept in your Windows profile, and a post-quantum key exchange,
  X25519 + ML-KEM-768). The key also decides whose display a connection
  reaches.
- **Several Windows users at once:** each user gets their own display and
  sound server, and each user's WSL reaches their own.
- **Nothing to start:** a Windows service starts the server when you log in
  and keeps it running; the Bridge Service Setup Wizard, offered at the end
  of the installer, sets the services up.
- **Sound:** Linux programs play and record through Windows, using a
  PulseAudio build of our own that lets go of the sound devices when idle.
- **Looks like Windows:** X programs follow your Windows settings: display
  scale, fonts and font smoothing, pointer scheme, light or dark mode,
  classic colours, and the console's look for terminals.
- **Other Linux machines** (VMware guests, say) reach XNTsrv over the local
  network instead, through the XNTsrv TCP service, also encrypted.
- **Up to date:** the X server carries the xorg-server security fixes
  published since VcXsrv's last release, and OpenSSL 3.5.

### Known limits

- The installer is not code-signed yet.
- The VMware socket route is turned off for now; VMware guests use the TCP
  route.
- OpenGL through the X server is limited to OpenGL 1.4; programs render in
  software inside the guest by default, or with Mesa's Direct3D 12 driver
  under WSL.

See [TODO.md](https://github.com/dimmskii/xntsrv/blob/v0.1.6/TODO.md) for
what is planned.
