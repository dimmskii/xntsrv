# Installation on Windows

You need Windows 10 or 11 (64-bit) with WSL 2. Linux machines other than WSL (VMware guests, for one) are covered in [Other Linux machines](02-setup-tcp.md) once Windows is set up.

1. **Download the installer**, `xntsrv-<version>-setup.exe`, from the [latest release](https://github.com/dimmskii/xntsrv/releases/latest). Each release also lists `SHA256SUMS` and carries a GitHub build attestation, which shows the installer was built by this repository's release workflow from the tagged source: `gh attestation verify xntsrv-<version>-setup.exe --repo dimmskii/xntsrv`.

   Before the first release, test installers come from CI: open the [latest successful builds](https://github.com/dimmskii/xntsrv/actions/workflows/windows.yml?query=branch%3Amaster+is%3Asuccess), pick the newest run, and download its `xntsrv-setup` artifact (you have to be signed in to GitHub), then unzip it.

2. **Run it.** It is not code-signed yet, so SmartScreen warns: choose "More info", then "Run anyway". It installs to `C:\Program Files\XNTsrv`.

   On the components page you can leave out **Audio**, the **Files for Linux guests** (the bridge, which the Linux install script otherwise builds from source) and the **Start menu shortcut**. For a silent install, `/S` takes `/NOAUDIO`, `/NOGUEST` and `/NOSHORTCUT`; an upgrade keeps the previous choices unless told otherwise (`/AUDIO`, `/GUEST`, `/SHORTCUT`).

   What it sets up:
   - the **XNTsrv Session** service, which starts your X server when you log in (and right after installing);
   - the **XNTsrv WSL** service, which carries your WSL distributions' connections, encrypted, over the Hyper-V socket;
   - the **XNTsrv TCP** service, for Linux machines on the local network, installed but not started;
   - a firewall rule that keeps the X server itself off the network, and one that lets the TCP service answer the local subnet.

   When your server first starts, XNTsrv makes your **user key** (`%LOCALAPPDATA%\XNTsrv\user-key`) beside your X and sound cookies. It encrypts your connections and says they are yours; see [Encryption](../security/00-encryption.md).

3. **Turn WSLg off**, since XNTsrv takes its place. Add this to `%USERPROFILE%\.wslconfig`:

   ```ini
   [wsl2]
   guiApplications=false
   ```

4. **Restart WSL** so it picks up both changes:

   ```
   wsl --shutdown
   ```

Next: [install the bridge in WSL](01-setup-wsl.md).
