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

## Changes to upstream code

Upstream files (anything outside `xntsrv/` and `docs/`) are edited in place, not through `.patch` files. XNTsrv is a git fork of VcXsrv, and VcXsrv itself keeps its X server sources edited in its tree. Merging `upstream` carries our edits along, and a clash with an upstream change shows up as a merge conflict, at the point where a patch would stop applying. `.patch` files are only for sources fetched at build time, such as PulseAudio (`xntsrv/audio/patches/`). There, the patches are the only record of our changes.

Every edit is marked, in the file's own comment style: `/* ... */` in the X server's C, `//` in C++, `#` in scripts and requirement files.

- **`XNTsrv:` comment**: says what was changed and why. Placed on its own line, it marks the one statement, declaration or definition after it. A whole `if` or loop counts as one statement, even when only its first line is ours.
- **Trailing `/* XNTsrv */`**: marks just its own line.
- **`BEGIN XNTsrv` … `END XNTsrv`**: wrap anything larger, each on a line of its own. The reason may follow on the first line (`/* BEGIN XNTsrv: raw mouse movement */`) or come in an `XNTsrv:` comment inside.
- **Removed code**: leave an `XNTsrv:` comment where it was, saying what upstream did there.
- **`XNT_` conditionals**: code inside an `#if`/`#ifdef` on a macro of ours is ours.

Fixes taken from an upstream project (security fixes from xorg-server, say) are not marked; they keep that project's commit message. Neither is a vendored library replaced by an upstream release (OpenSSL 3.5): its commit names the version.

To list our edits:

```
git log --no-merges $(git merge-base upstream master)..master -- xorg-server mesalib
git grep -n -e "XNTsrv:" -e "BEGIN XNTsrv" -e "XNTsrv \*/" -- xorg-server mesalib
```

`git format-patch` over the same range turns them into patches, for example to offer one upstream.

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

## Versions and build numbers

A version has four parts, `MAJOR.MINOR.PATCH.BUILD`: the first three from `XNTSRV_VERSION` in `xntsrv/common/xntsrv-common.h`, the fourth a four-digit build number (Windows keeps each part in 16 bits, so it cannot have five). `--version` shows it with the commit (`xntsrv 0.1.6.1141 (3ae99577c)`), and so do the programs' file properties and the installer.

| Build | Meaning | Installer |
|---|---|---|
| `0000` | Built outside CI | — |
| `1000`–`8999` | Development: 1000 + the commits in the built commit's history since XNTsrv's first (`7ed16c2ef`), so the same commit always gets the same number | `xntsrv-0.1.6.1141-setup.exe` |
| `9100`–`9499` | Betas: `9100` beta 1 … `9400` beta 4; `9101` beta 1's first respin | `xntsrv-0.1.6-beta1-setup.exe` |
| `9500`–`9799` | Release candidates: `9500` RC1 … `9700` RC3 | `xntsrv-0.1.6-rc1-setup.exe` |
| `9800` | The release | `xntsrv-0.1.6-setup.exe` |
| `9801`–`9899` | Respins of the release | `xntsrv-0.1.6.9801-setup.exe` |
| `9900`–`9999` | Reserved | |

Windows compares versions part by part, so development < beta < release candidate < release < respin. CMake takes the build number and commit as `-DXNTSRV_BUILD=` and `-DXNTSRV_COMMIT=`; CI counts the commits with GitHub's compare API, without cloning the whole history.

## Releasing

1. Set the version in `xntsrv/common/xntsrv-common.h` (`XNTSRV_VERSION`).
2. Add a section for it to `CHANGELOG.md` (`## <version>`); it becomes the release notes. A beta or release candidate may have one of its own (`## 0.1.6-rc1`).
3. Tag and push: `git tag v0.1.6 && git push origin v0.1.6`. For a beta, `v0.1.6-beta1` (its respins `v0.1.6-beta1.1`, …); a release candidate, `v0.1.6-rc1`; a respin of the release, `v0.1.6+1`.

The `release` workflow builds everything again from the tagged commit, with the tag's build number, runs the system test, and leaves a draft release with the installer, the static bridge, `SHA256SUMS` and a build attestation (betas and release candidates marked as pre-releases); check it and publish it. Started by hand, or by a pull request that changes it, the workflow is a dry run that keeps the files as an artifact instead.

<!-- Page footer: previous, contents, next, in the reading order of README.md. -->

---

← [If something does not work](troubleshooting.md) · [Contents](README.md)

<!-- /Page footer -->
