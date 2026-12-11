# Uninstalling

**Windows:** remove **XNTsrv** in Windows Settings under Apps. That closes the running servers, removes the services, firewall rules and machine-wide settings (`HKLM\SOFTWARE\XNTsrv`, including each route's `Encryption` value), and keeps each user's own files: their cookies, their user key and the generated themes in `%LOCALAPPDATA%\XNTsrv`. To delete those as well, for every user, run `xntsrv-reset` from an administrator prompt before uninstalling. A new user key then means guests other than WSL need the new copy.

**Linux:** in each distribution or guest:

```sh
curl -fsSL https://raw.githubusercontent.com/dimmskii/xntsrv/master/xntsrv/bridge/xntsrv-uninstall.sh | sudo bash
```

It leaves the distribution packages installed for sound, and `/etc/xntsrv` (the key and cookies you copied in, and `bridge.conf`), since you created those.

<!-- Page footer: previous, contents, next, in the reading order of README.md. -->

---

← [Other Linux machines and VMware guests (TCP)](02-setup-tcp.md) · [Contents](../README.md) · [Using XNTsrv](../usage/00-usage.md) →

<!-- /Page footer -->
