# Other Linux machines and VMware guests (TCP)

The same install script works on any other Linux machine, a virtual machine under VMware Workstation or Player for one. Outside WSL it sets the bridge up to reach Windows over the local network, through the **XNTsrv TCP** service, **encrypted the same way as WSL**: the guest holds a copy of your user key, and the TCP service only accepts encrypted connections.

VMware's own socket (VMCI) would avoid the network, but that route is $\color{red}{\textbf{Currently broken}}$ for now; see [VMware status](#vmware-status).

## Setting it up

1. **On Windows**, start the **XNTsrv TCP** service in `services.msc` (set it to Automatic to keep it). For sound too, add the `Audio` value (`REG_DWORD`, 1) under `HKLM\SOFTWARE\XNTsrv\TCP` and restart the service.

2. **Copy your key and cookies into the guest.** It cannot read them from Windows by itself. From `%LOCALAPPDATA%\XNTsrv` on Windows:

   | File | In the guest | Readable by |
   |---|---|---|
   | `user-key` | `/etc/xntsrv/user-key` | root only: `sudo install -m 0600 user-key /etc/xntsrv/user-key` |
   | `Xauthority` | `/etc/xntsrv/Xauthority` | the users who should have access |
   | `pulse-cookie` | `/etc/xntsrv/pulse-cookie` | likewise |

   Without `user-key` the bridge can only try unencrypted, which the TCP service refuses (unless you allow it; see [Encryption](../security/00-encryption.md)). The key also tells the TCP service which Windows user's display the guest belongs to.

3. **Run the install script in the guest**, with the TCP service running:

   ```sh
   curl -fsSL https://raw.githubusercontent.com/dimmskii/xntsrv/master/xntsrv/bridge/xntsrv-install.sh | sudo bash
   ```

   It looks for Windows at the guest's default gateway and at the first address of each of its networks (where VMware puts the host on its NAT and host-only networks). If it does not find it, name the Windows computer:

   ```sh
   curl -fsSL https://raw.githubusercontent.com/dimmskii/xntsrv/master/xntsrv/bridge/xntsrv-install.sh | sudo env XNTSRV_HOST=192.168.56.1 bash
   ```

   The bridge then sends X to port 6000 on that host and sound to 4713, and the TCP service passes each encrypted connection to the display of the user whose key it carries. The choice is kept in `/usr/local/lib/xntsrv/route`, so the update script keeps it. `XNTSRV_ROUTE=tcp` gives the same setup inside WSL.

4. **Check** with `journalctl -u xntsrv-bridge | grep -i encrypt`: it should say `encrypting with the key /etc/xntsrv/user-key`.

### The bridge in a guest

A guest has no Windows install to take the bridge from, so the script builds it from source with the distribution's OpenSSL. That OpenSSL may be older than 3.5 (Ubuntu 24.04 has 3.0), and then the key exchange is X25519 alone rather than the hybrid post-quantum one. That is still safe while the key stays secret. For the full exchange, use the static bridge from the release (`xntsrv-bridge-x86_64`), or the one installed on Windows (`C:\Program Files\XNTsrv\guest\xntsrv-bridge`), after the install script:

```sh
sudo install -m 0755 xntsrv-bridge-x86_64 /usr/local/lib/xntsrv/xntsrv-bridge && sudo systemctl restart xntsrv-bridge
```

### Desktop guests

- If the guest runs its own X server on display `:0`, give the bridge different sockets in `/etc/xntsrv/bridge.conf`, for example `XNTSRV_BRIDGE_ARGS="/tmp/.X11-unix/X1=tcp:192.168.56.1:6000 /run/xntsrv/pulse/native=tcp:192.168.56.1:4713"`, and use `DISPLAY=:1` for programs meant for Windows.
- A desktop guest usually runs its own sound server (PipeWire or PulseAudio), and has a sound card of its own. The profile then leaves `PULSE_SERVER` alone, and programs keep using the guest's own sound, unless you installed with `XNTSRV_AUDIO=yes`.
- The bridge restarts when it is updated, and a terminal shown on XNTsrv closes with it; update from the guest's own terminal, or detached (see [Updating](01-setup-wsl.md#updating-and-removing)).

## VMware status

The **XNTsrv VMware** service, which listens on VMware's own socket (VMCI), is $\color{red}{\textbf{Currently broken}}$. It is not installed for now, and the install script never chooses that route by itself. On the one machine tried (VMware Workstation, Ubuntu 24.04 guest) the guest's connection is refused with `EINVAL`, and the guest kernel logs `Could not attach to queue pair with -10`. Before it comes back it needs testing across VMware Workstation and Player versions, VMCI and vsock driver versions on both sides (`vmci.sys`, the guest's `vmw_vsock_vmci_transport` and open-vm-tools), Windows builds, and guest kernels. Until then VMware guests use XNTsrv TCP, as above. See item 10 in [TODO.md](../../../TODO.md).

## OpenGL in a VMware guest

Programs drawn on XNTsrv render in software inside the guest (`llvmpipe`), since the guest's GPU can only draw for an X server inside the guest. Two ways to use a GPU instead:

- **Windows' GPU**, through XNTsrv: `LIBGL_ALWAYS_INDIRECT=1 program`. Only OpenGL 1.4, so it suits simple programs only.
- **VMware's GPU**, with [VirtualGL](https://virtualgl.org)'s EGL back end: `vglrun -d /dev/dri/card0 program`, after adding your user to the `video` and `render` groups. Up to OpenGL 4.3; each frame is sent to XNTsrv as a picture.

<!-- Page footer: previous, contents, next, in the reading order of README.md. -->

---

← [WSL: the bridge](01-setup-wsl.md) · [Contents](../README.md) · [Uninstalling](03-uninstall.md) →

<!-- /Page footer -->
