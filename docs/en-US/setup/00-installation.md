# Installation on Windows

You need Windows 10 or 11 (64-bit) with WSL 2. Linux machines other than WSL (VMware guests, for one) are covered in [Other Linux machines](02-setup-tcp.md) once Windows is set up.

1. **Download the installer**, `xntsrv-<version>-setup.exe`, from the [Releases page](https://github.com/dimmskii/xntsrv/releases) (the newest release, or a beta to try it early). Each release also lists `SHA256SUMS` and carries a GitHub build attestation, which shows the installer was built by this repository's release workflow from the tagged source: `gh attestation verify xntsrv-<version>-setup.exe --repo dimmskii/xntsrv`.

   Before the first release, test installers come from CI: open the [latest successful builds](https://github.com/dimmskii/xntsrv/actions/workflows/windows.yml?query=branch%3Amaster+is%3Asuccess), pick the newest run, and download its `xntsrv-setup` artifact (you have to be signed in to GitHub), then unzip it.

2. **Run it.** It is not code-signed yet, so SmartScreen warns: choose "More info", then "Run anyway". It installs to `C:\Program Files\XNTsrv`.

   The components:

   | Component | |
   |---|---|
   | **Core X server** | Always installed: the X server, its tools, and the **XNTsrv** Start menu group, with **XNTsrv (Headless Start)** to start the server by hand. A firewall rule keeps the X server itself off the network. |
   | **Bridge services** → **Services** | The **XNTsrv Session** service, which starts your X server when you log in; the **XNTsrv WSL** service, which carries your WSL distributions' connections, encrypted, over the Hyper-V socket; and the **XNTsrv TCP** service, for Linux machines on the local network (disabled until you enable it). |
   | **Bridge services** → **Files for Linux guests** | The bridge, built with OpenSSL 3.5, which the Linux install script takes from here; without it, the script builds one from source. |
   | **Audio** | The sound server (PulseAudio). |
   | **Add to PATH** | Off unless ticked: puts the install folder on the system PATH, so `xntsrv` and the X tools (`xauth`, `xhost` and others) work from any prompt. It goes at the end of PATH, so programs of the same name that are already on it (PuTTY's `plink`, say) keep coming first. |

   An upgrade keeps your choices and the services' settings. A silent install (`/S`) has no wizard (below), so it enables the Session and WSL services itself where there were none; it takes `/NOSERVICES`, `/NOGUEST`, `/NOAUDIO` and `/PATH`, or the opposites (`/SERVICES`, `/GUEST`, `/AUDIO`, `/NOPATH`), and `/TCP` also enables the TCP service.

   When your server first starts, XNTsrv makes your **user key** (`%LOCALAPPDATA%\XNTsrv\user-key`) beside your X and sound cookies. It encrypts your connections and says they are yours; see [Encryption](../security/00-encryption.md).

3. **Set up the bridge services.** The installer's last page offers to **launch the Bridge Service Setup Wizard** (ticked). It asks, page by page:
   - whether XNTsrv starts when any Windows user logs in (the Session service);
   - which routes Linux programs may use: **WSL**, and **TCP** for other Linux machines;
   - for each route, sound, and its encryption: encrypted only (recommended), encrypted or unencrypted, or unencrypted only;
   - which of your WSL distributions get the bridge, installed or updated now (that needs an internet connection, for the sound packages), and which is XNTsrv's default distribution.

   **Apply** applies them, Windows asking for an administrator's permission for the services, and then installs the bridge in the distributions you ticked, showing what each one did. That replaces [step 2 of WSL setup](01-setup-wsl.md) for those distributions. It starts from your current settings (or, the first time, from the recommended ones: Session and WSL on), so run it again any time from the Start menu (**XNTsrv**, **Bridge Service Setup Wizard**). Until you run it, a new install leaves the services off.

4. **Turn WSLg off**, since XNTsrv takes its place. Add this to `%USERPROFILE%\.wslconfig`:

   ```ini
   [wsl2]
   guiApplications=false
   ```

5. **Restart WSL** so it picks up both changes:

   ```
   wsl --shutdown
   ```

<!-- Page footer: previous, contents, next, in the reading order of README.md. -->

---

[Contents](../README.md) · [WSL: the bridge](01-setup-wsl.md) →

<!-- /Page footer -->
