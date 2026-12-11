# Sound

The server starts a sound server (PulseAudio) along with it, hidden, which ends when the X server does. Linux programs play through Windows' default output device and record from its default input (the microphone). It lets go of the Windows sound devices after 10 seconds without use, so the microphone is not held open while nothing records.

The sound server listens on this computer only, behind its own cookie (`%LOCALAPPDATA%\XNTsrv\pulse-cookie`), to which the install script points `PULSE_COOKIE`. Its connections travel through the bridge **encrypted, like X's**. The XNTsrv WSL service carries them unless its `Audio` value (`REG_DWORD`, under `HKLM\SOFTWARE\XNTsrv\WSL`) is 0; the TCP service carries them only when its own `Audio` value (under `HKLM\SOFTWARE\XNTsrv\TCP`) is 1, since the microphone is behind it. The Bridge Service Setup Wizard's sound checkboxes set both.

It is left out when you start the server with `xntsrv -A` (`--no-audio`), when the Audio component is not installed, and when something on this computer already answers on its port, such as a PulseAudio server of your own, which is then used instead. Its log is `%LOCALAPPDATA%\XNTsrv\audio\pulseaudio.log`.

Check from WSL with `pactl info`: it should name the server `pulseaudio` and an output called `windows`.

With several users logged in at once, each user's sound server runs beside their X server, on port 4713+N for display N.

On Linux machines other than WSL, and in WSL distributions with a desktop of their own, see the sound notes in [Other Linux machines](../setup/02-setup-tcp.md#desktop-guests).

<!-- Page footer: previous, contents, next, in the reading order of README.md. -->

---

← [Using XNTsrv](00-usage.md) · [Contents](../README.md) · [The command line](02-command-line.md) →

<!-- /Page footer -->
