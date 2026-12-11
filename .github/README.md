# <img src="../docs/assets/icons/xntsrv-256.webp" width="40" height="40" alt=""> XNTsrv

*A better, up-to-date alternative to WSLg, and an X server for Windows.*

XNTsrv is a Windows X server, primarily meant as a graphical alternative to Microsoft's own WSLg. It gives you install-and-forget graphics and sound for WSL that are as native as WSL itself: Linux programs reach it over the internal Hyper-V socket, the way Microsoft intended, not over the network. That removes the usual worries about networking, firewalls, and VPN kill switches.

**Everything is encrypted, by default.** The bridge that carries Linux programs' connections to Windows encrypts them with TLS (the successor to SSL), on the Hyper-V socket, over TCP, and on any route added later, and XNTsrv refuses unencrypted connections unless you allow them. Each Windows user has a key of their own, kept in their Windows profile, and each connection adds a post-quantum key exchange on top. **It is one answer for a whole class of security worries,** not least one Windows itself leaves open: it gives Hyper-V sockets no way to say which user may use them, so with several people logged in at once (fast user switching, a second session), another user's programs that learned your WSL's virtual machine ID could listen in place of XNTsrv. With encryption, what they could get is unreadable, and they cannot connect as you without your key. See [Encryption](../docs/en-US/security/00-encryption.md).

It is based on [VcXsrv](https://github.com/marchaesen/vcxsrv).

## Screenshots

<table>
  <tr>
    <td align="center" width="50%">
      <a href="../docs/assets/screenshots/wsl-audacity.webp"><img src="../docs/assets/screenshots/wsl-audacity.webp" alt="Audacity in WSL on Windows 10, recording and playing back through XNTsrv"></a>
      <br><sub><b>WSL:</b> Audacity recording and playing back, X and sound over the Hyper-V socket, encrypted.</sub>
    </td>
    <td align="center" width="50%">
      <a href="../docs/assets/screenshots/vmware-supertuxkart.webp"><img src="../docs/assets/screenshots/vmware-supertuxkart.webp" alt="SuperTuxKart and st from a VMware guest on Windows 10 with a Vista-style theme and Aero Glass"></a>
      <br><sub><b>VMware guest, over TCP:</b> SuperTuxKart (rendered with VirtualGL) and st, on Windows 10 with a Vista-style theme and Aero Glass.</sub>
    </td>
  </tr>
</table>

> **Status: early development.** The first release is being prepared; until it is out, test installers come from CI. See [TODO.md](../TODO.md) for what is done and what is planned.

## Quick start

You need Windows 10 or 11 (64-bit) with WSL 2.

1. **Windows:** download `xntsrv-<version>-setup.exe` from the [Releases page](https://github.com/dimmskii/xntsrv/releases) (the newest release, or a beta to try it early) and run it; at the end, the Bridge Service Setup Wizard sets up the services. Turn WSLg off and restart WSL ([details](../docs/en-US/setup/00-installation.md)).
2. **Each WSL distribution:**

   ```sh
   curl -fsSL https://raw.githubusercontent.com/dimmskii/xntsrv/master/xntsrv/bridge/xntsrv-install.sh | sudo bash
   ```

3. **Open a new WSL terminal** and run a graphical program, such as `xeyes`.

Other Linux machines, such as VMware guests, reach XNTsrv over the local network instead, encrypted the same way: see [Other Linux machines](../docs/en-US/setup/02-setup-tcp.md).

## What you get

- **Native to WSL:** the Hyper-V socket, no network setup, nothing to start: a Windows service runs the server for you when you log in.
- **Encrypted, per user:** TLS 1.3 with a key per Windows user and a hybrid X25519 + ML-KEM-768 key exchange, enforced by default ([how](../docs/en-US/security/00-encryption.md)).
- **Several users at once:** each Windows user gets their own display, sound server and key, and their own WSL reaches only them.
- **Sound:** Linux programs play and record through Windows ([sound](../docs/en-US/usage/01-sound.md)).
- **Looks like Windows:** X programs follow your Windows settings: scale, fonts, pointers, colours, light or dark mode, the console's look for terminals ([usage](../docs/en-US/usage/00-usage.md)).

## Documentation

The full documentation is in [docs/](../docs/README.md): [installation](../docs/en-US/setup/00-installation.md), [WSL](../docs/en-US/setup/01-setup-wsl.md), [other Linux machines](../docs/en-US/setup/02-setup-tcp.md), [encryption](../docs/en-US/security/00-encryption.md), [routes and services](../docs/en-US/security/01-routes.md), [troubleshooting](../docs/en-US/troubleshooting.md) and [for developers](../docs/en-US/developers.md).

## Licence

XNTsrv's additions (`xntsrv/` and `docs/`) are MIT licensed unless a file says otherwise. The VcXsrv tree keeps its original licences (GPL-3.0 and the X11/MIT family); see `COPYING`. The installer also carries PulseAudio (LGPL) and OpenSSL (Apache 2.0); its `NOTICE.txt` lists them.
