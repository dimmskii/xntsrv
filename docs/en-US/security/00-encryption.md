# Encryption

**Every connection from a Linux program to XNTsrv is encrypted by default**, whichever route it takes: the Hyper-V socket from WSL, TCP from other machines, and any route added later. The bridge in the guest encrypts; the XNTsrv WSL and TCP services on Windows decrypt, and hand the bytes to the X server and the sound server, which only ever see them on `127.0.0.1`, inside Windows. Unencrypted connections are refused unless you allow them.

## Why

It is one answer to several worries at once:

- **Windows cannot lock down a Hyper-V socket.** Any user may listen on one, for any virtual machine, and Windows offers no way to say which user may use which. With several people logged in at once (fast user switching, a second session), another user's programs that learned your WSL's virtual machine ID could listen in place of XNTsrv. Encryption makes that pointless: without your key they can neither read your programs' traffic nor connect as you.
- **The local network is shared.** Over TCP, anyone on the same network could watch the traffic: everything you type into a Linux program, everything it shows. Encrypted, they see nothing.
- **Whose display is this?** A connection's key says which Windows user it belongs to, so each user's guests reach only that user's display and sound, whatever port or virtual machine they come in on.

The X and sound cookies stay as a second lock: a connection must be encrypted with your key, and its program must present your cookie.

## How

- **TLS 1.3** (the successor to SSL), with no certificates. Both ends hold your **user key**: 32 random bytes that XNTsrv makes in `%LOCALAPPDATA%\XNTsrv\user-key` when your server first starts, beside your cookies, protected by your Windows profile's permissions. It is used as a pre-shared key; it is never sent, only an id derived from it.
- **A fresh key exchange for every connection**, on top of the user key: the hybrid **X25519 + ML-KEM-768** (post-quantum), so traffic recorded today stays private even if the user key is stolen later, and even against a future quantum computer.
- **AES-256-GCM**, or **ChaCha20-Poly1305** where the processor has no AES instructions. Both are fast: interactive use (round trips, menus) costs no measurable time; opening a connection costs a few milliseconds more.
- **OpenSSL 3.5**, built into the services and into the bridge shipped with Windows. A bridge built from source in a guest uses the distribution's OpenSSL; older than 3.5, it falls back to X25519 alone.

## Where the key comes from

- **WSL** reads it through `/mnt/c`, as it reads the cookies; nothing to do.
- **Other Linux machines** need a copy in `/etc/xntsrv/user-key`, readable by root only (see [Other Linux machines](../setup/02-setup-tcp.md)).

Until a guest has the key, its bridge tries unencrypted, says so in its log, and is refused (by default). After `xntsrv-reset` you get a new key, and guests other than WSL need the new copy.

## The `Encryption` setting

Each route decides what it accepts, with an `Encryption` value (`REG_DWORD`) under `HKLM\SOFTWARE\XNTsrv\WSL` or `HKLM\SOFTWARE\XNTsrv\TCP`, which the Bridge Service Setup Wizard sets (Start menu, **XNTsrv**), or `xntsrv-register --set=tcp.encryption=1` from an administrator prompt. It is read for every connection, so a change applies at once, with no restart:

| `Encryption` | Accepts |
|---|---|
| 2, or no value (**the default**) | **Enforce:** encrypted connections only. |
| 1 | **Optional:** encrypted and unencrypted, on the same ports. Needed for X programs connecting straight over the network without a bridge (`DISPLAY=host:N`), and for bridges that have no key. |
| 0 | **Disabled:** unencrypted only; for troubleshooting. |

For example, to let X programs on another machine connect without a bridge:

```
reg add HKLM\SOFTWARE\XNTsrv\TCP /v Encryption /t REG_DWORD /d 1 /f
```

and to go back to the default, `reg delete HKLM\SOFTWARE\XNTsrv\TCP /v Encryption /f`.

## Checking

- **In the guest:** `journalctl -u xntsrv-bridge | grep -i -E 'encrypt|key'` says which key the bridge uses, or that it has none.
- **On Windows:** the services' console mode (see [The command line](../usage/02-command-line.md)) logs each connection as encrypted, with the key exchange it used and whose display it went to, or why it was refused.

<!-- Page footer: previous, contents, next, in the reading order of README.md. -->

---

← [The command line](../usage/02-command-line.md) · [Contents](../README.md) · [Routes and services](01-routes.md) →

<!-- /Page footer -->
