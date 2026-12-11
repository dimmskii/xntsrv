# For developers

| Path | Contents |
|---|---|
| `xntsrv/` | Everything XNTsrv adds to the program. Upstream never touches this directory. |
| `xntsrv/launcher/` | `xntsrv.exe` and `xntsrvw.exe`. |
| `xntsrv/appearance/` | `xntsrv-appearance.exe`, which passes Windows appearance settings on to X programs. |
| `xntsrv/tools/` | The services and the `xntsrv-register`, `xntsrv-unregister` and `xntsrv-reset` tools; `xntsrv-tls-probe`, for the system test only. |
| `xntsrv/installer/` | The NSIS installer, the script that stages its contents, and the installer's system test. |
| `xntsrv/bridge/` | The Linux bridge, `xntsrv-tls.h` (the encryption settings both ends share), and the install, update and uninstall scripts. |
| `xntsrv/audio/` | The recipe for our PulseAudio build. |
| `xntsrv/bench/` | `xbench.py`, which measures how quickly the X server answers from inside a guest: connections, round trips, popups and image transfer. Python's standard library only. |
| `xntsrv/build/` | The recipe for building the X server from source, the script that renames it to XNTsrv at build time, and the OpenSSL build for the tools. |
| `docs/` | This documentation, by language (see [docs/README.md](../README.md)). |
| everything else | The VcXsrv source tree, kept identical to upstream wherever possible. `openssl/` is the vendored OpenSSL, used by the X server and, built separately, by the tools and the bridge. |

Branches: `master` is XNTsrv; `upstream` is an untouched mirror of VcXsrv `master`, updated automatically. Changes to upstream files are kept to a minimum so that merging stays painless.

## Building

- **The Windows programs** build with CMake. The services link OpenSSL 3.5 statically, so build that first, from `openssl/`:

  ```
  xntsrv\build\build-openssl.cmd C:\path\to\openssl-msvc
  cmake -S xntsrv -B build -A x64 -DXNTSRV_OPENSSL=C:\path\to\openssl-msvc
  cmake --build build --config Release
  ```

  `build-openssl.cmd` needs Perl (Strawberry Perl) and NASM. MinGW builds work too, with an OpenSSL configured for `mingw64` (`no-shared`).
- **The bridge** builds with `make -C xntsrv/bridge`; with `OPENSSL=<dir>` (an OpenSSL from `xntsrv/bridge/build-openssl.sh`) it can encrypt. `make static CC=musl-gcc OPENSSL=<dir>` gives the fully static bridge the installer ships.
- **The X server** builds with the `server` workflow's recipe, `xntsrv/build/build-server.cmd`; it takes about 20 minutes on CI.

## Tests

- `ctest --test-dir build -C Release` runs the launcher and tool tests; with `XNTSRV_SYSTEM_TESTS=1`, from an elevated prompt on a throwaway machine, also the system test, which installs real services.
- `xntsrv/installer/test.ps1` installs, upgrades and uninstalls the installer and checks the result, encryption included (CI runs it).
- `xntsrv/bridge/test.sh` tests the bridge, `tls` mode included; `test-install.sh` the install scripts (CI only: it installs a real service).

## Releasing

1. Set the version in `xntsrv/common/xntsrv-common.h` (`XNTSRV_VERSION`).
2. Add a section for it to `CHANGELOG.md` (`## <version>`); it becomes the release notes.
3. Tag and push: `git tag v<version> && git push origin v<version>`.

The `release` workflow builds everything again from the tagged commit, runs the system test, and leaves a draft release with the installer, the static bridge, `SHA256SUMS` and a build attestation; check it and publish it. Started by hand, or by a pull request that changes it, the workflow is a dry run that keeps the files as an artifact instead.

<!-- Page footer: previous, contents, next, in the reading order of README.md. -->

---

← [If something does not work](troubleshooting.md) · [Contents](README.md)

<!-- /Page footer -->
