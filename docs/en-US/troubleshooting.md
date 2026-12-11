# If something does not work

On the Linux side:

```sh
systemctl status xntsrv-bridge      # is the bridge running?
journalctl -u xntsrv-bridge -e      # what did it say? (encryption, refusals, unreachable host)
echo "$DISPLAY $XAUTHORITY"         # are both set? (open a new terminal after installing)
pactl info                          # does sound reach Windows?
```

On the Windows side, check that **XNTsrv WSL** (or **XNTsrv TCP**) and **XNTsrv Session** are running in `services.msc`. The server writes a log to `%TEMP%\XNTsrv.0.log`. To see what a service does with each connection, run it in the foreground (see [The command line](usage/02-command-line.md)).

| Symptom | Likely cause |
|---|---|
| `Can't open display` at once | The bridge is not running, or `DISPLAY` is not set in this terminal. |
| `Can't open display`, and the bridge log says `no key at … yet` | The bridge has no user key, and the route enforces encryption. Under WSL: the key appears when your server first starts; check `%LOCALAPPDATA%\XNTsrv\user-key`. Elsewhere: copy it into the guest (see [Other Linux machines](setup/02-setup-tcp.md)). |
| `Can't open display`, and the bridge log says `the encrypted connection … failed` | The bridge's key is not your current one (after `xntsrv-reset`, say): copy it again. Or the route's `Encryption` is 0. |
| `Can't open display`, and the bridge log says `built without encryption` | The bridge was built without OpenSSL: install your distribution's OpenSSL development files (`libssl-dev`, `openssl-devel`) and run the install script again, or use the static bridge from the release. |
| `Can't open display`, and the bridge log says `cannot reach vsock:2:106000` | The XNTsrv WSL service is stopped, or WSL was not restarted after installing. |
| `Can't open display`, and the bridge log says `cannot reach tcp:…` | Outside WSL: the XNTsrv TCP service is stopped, the Windows address has changed (run the install script again with `XNTSRV_HOST`), or the guest is not on Windows' local subnet, which the firewall rule requires. |
| `Can't open display`, nothing in the bridge log | The X server is not running. Check that XNTsrv Session is running in `services.msc`; it starts the server and starts it again if it ends. |
| `Authorization required` or `No protocol specified` | `XAUTHORITY` does not point at your cookie. |
| `pactl info` says `Connection failure: Connection refused` | The X server is not running, or was started with `-A`, or the Audio component is not installed. Over TCP: the TCP service's `Audio` value is not 1. |
| `pactl info` says `Connection failure: Access denied` | `PULSE_COOKIE` does not point at your sound cookie. |
| A terminal closed during the bridge update, and nothing works now | The terminal was an XNTsrv window and closed when the bridge stopped, which stopped the update half way. Run the update again from another terminal, or detached (see [Updating](setup/01-setup-wsl.md#updating-and-removing)). |

<!-- Page footer: previous, contents, next, in the reading order of README.md. -->

---

← [Routes and services](security/01-routes.md) · [Contents](README.md) · [For developers](developers.md) →

<!-- /Page footer -->
