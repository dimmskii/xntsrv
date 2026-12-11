# Using XNTsrv

1. **Nothing to start.** The XNTsrv Session service starts the X server when you log in to Windows, and right after installation, and starts it again if it ends. It shows no icon in the notification area, since the service decides when it ends: when you log off, or when the service is stopped in `services.msc`, which also closes the Linux programs shown on it. A server started from the Start menu instead shows the X icon, and the service leaves it alone.
2. **Open a new WSL terminal** and run a graphical program:

   ```sh
   xeyes
   ```

   Each program gets its own Windows window.

With several Windows users logged in at once, each has their own server, on a display of their own (the first user `:0`, the next `:1`, and so on), and each user's WSL reaches only theirs.

**Two locks on every connection.** Programs must present a cookie that XNTsrv creates in your Windows profile (the install script points `XAUTHORITY` at it), and the bridge's connection to Windows is encrypted with your user key, which the services require by default. See [Encryption](../security/00-encryption.md).

## Following the Windows appearance

X programs follow your Windows settings, and aim to look and behave like classic Windows programs:

- **Display and text:** the display scale, the interface font, and font smoothing (off, standard or ClearType, in your screen's colour order). Where the guest lacks the Windows font, fonts of the same width are used instead (Selawik, then Liberation Sans), not the much wider DejaVu Sans; WSL distributions use the fonts installed on Windows.
- **Pointers:** your pointer scheme and size.
- **Mouse and keyboard:** double-click time and distance, drag distance, caret blink rate and when it stops, animations on or off, and whether access keys are always underlined.
- **Behaviour:** scroll bars that stay visible, dialogs with a title bar and a row of buttons, window buttons on the right, and a click in a scroll bar's trough moving by a page.
- **Light or dark** app mode.
- **xterm-style terminals:** the look of the Windows console: its colours, font and size, window size, scrollback and cursor shape.

Change one in Windows and running programs are told; terminal settings apply to terminals opened afterwards. This reaches programs that listen for such settings (GTK 2 and 3, for example) and ones that read X resources; start the server with `xntsrv --no-appearance` to turn it off.

The pointer scheme is converted into an X cursor theme, and GTK 2 and GTK 3 programs get a theme in your classic Windows colours, drawn flat with no pictures, shadows or animations, with Windows' control sizes (23-pixel buttons and text boxes, 75-pixel dialog buttons) and text without kerning, as Windows draws it. Both are generated in your Windows profile. WSL distributions pick them up through the install script's profile file; other guests keep their own cursors and theme for now.

Known limits: in Windows' dark mode the classic colours stay light, so GTK's own dark theme is used there, with its own, larger sizes. Pointers that invert the screen under them in Windows, such as the default text pointer, come out black. GTK 3 programs that are already running keep their colours when you change the Windows colours.

## OpenGL

Programs render OpenGL in software inside WSL by default (`llvmpipe`). Under WSL, Mesa's Direct3D 12 driver draws on your Windows graphics card instead: `GALLIUM_DRIVER=d3d12 program`. OpenGL through the X server itself (`LIBGL_ALWAYS_INDIRECT=1`) reaches the Windows card too, but only offers OpenGL 1.4.

<!-- Page footer: previous, contents, next, in the reading order of README.md. -->

---

← [Uninstalling](../setup/03-uninstall.md) · [Contents](../README.md) · [Sound](01-sound.md) →

<!-- /Page footer -->
