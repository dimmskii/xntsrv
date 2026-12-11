# Routes and services

The X server and the sound server listen only on this computer (`127.0.0.1`), behind a firewall rule that keeps the X server off the network. Each way of reaching them from outside is a separate Windows service, which you can start, stop and set to manual or automatic in `services.msc`. **Every route is encrypted by default** (see [Encryption](00-encryption.md)).

| Service | Starts | Route |
|---|---|---|
| XNTsrv WSL | with Windows | The Hyper-V socket of each user's running WSL virtual machine. Follows WSL restarts. Encrypted only, unless its `Encryption` value (under `HKLM\SOFTWARE\XNTsrv\WSL`) says otherwise. |
| XNTsrv TCP | only when you start it | This computer's network addresses, limited to the local subnet by a firewall rule. Encrypted only, unless its `Encryption` value (under `HKLM\SOFTWARE\XNTsrv\TCP`) says otherwise. To restrict it further, list addresses or adapter names in the `Listen` value (`REG_MULTI_SZ`) there. Carries sound only when the `Audio` value there is 1. |
| XNTsrv VMware | not installed | $\color{red}{\textbf{Currently broken}}$ (see [VMware status](../setup/02-setup-tcp.md#vmware-status)). The VMware (VMCI) socket, for Linux virtual machines under VMware Workstation or Player on this computer. VMware guests use XNTsrv TCP for now. |
| XNTsrv Session | with Windows | Not a route: runs the X server for each user while they are logged in, starting it again if it ends. Stopping or restarting it closes those servers and the Linux programs on them. |

## Displays and ports

Each Windows user gets a display of their own when they first log in (the first user `:0`, the next `:1`, and so on), kept under `HKLM\SOFTWARE\XNTsrv\Displays`, so several users' servers run side by side. Display N's X server listens on `127.0.0.1:6000+N` and its sound server on `4713+N`.

- **WSL:** each user's WSL virtual machine gets its own listener, and its connections go to that user's display. An encrypted connection goes to the display of the user whose key it carries.
- **TCP:** the service listens on 6000+N (and 4713+N for sound) for every display. An encrypted connection goes to its key's user's display, whichever of those ports it came in on. An unencrypted one, where allowed, goes to the display its port names, so a program connecting without a bridge picks its user with `DISPLAY=host:N`.

The firewall rule for the TCP service opens ports 6000-6063 and 4713-4776 to the local subnet only.

<!-- Page footer: previous, contents, next, in the reading order of README.md. -->

---

← [Encryption](00-encryption.md) · [Contents](../README.md) · [If something does not work](../troubleshooting.md) →

<!-- /Page footer -->
