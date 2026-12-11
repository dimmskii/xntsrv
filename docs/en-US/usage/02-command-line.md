# The command line

`xntsrv` starts the server from a prompt or script, and works from any folder:

```
xntsrv --help
xntsrv --mode=desktop --dpi=144
xntsrv --dry-run
```

`xntsrvw` is the same program without a console window, for shortcuts. Without `--display`, it uses the display the XNTsrv Session service gave you, and exits quietly if your server is already running in this session.

The services can run in the foreground for troubleshooting, saying what they do with each connection (encrypted or not, whose display, or why it was refused): stop the service in `services.msc` first, then run, from an administrator prompt,

```
"C:\Program Files\XNTsrv\xntsrv-service.exe" tcp --console
"C:\Program Files\XNTsrv\xntsrv-service.exe" wsl --console
```

and press Ctrl+C to stop; start the service again afterwards.

`xntsrv-reset`, from an administrator prompt, removes XNTsrv's services and settings, and every user's own files (cookies, user key, generated themes); it asks first, unless given `--yes`.

<!-- Page footer: previous, contents, next, in the reading order of README.md. -->

---

← [Sound](01-sound.md) · [Contents](../README.md) · [Encryption](../security/00-encryption.md) →

<!-- /Page footer -->
