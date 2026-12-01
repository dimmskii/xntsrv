# PulseAudio for Windows, as XNTsrv ships it: upstream PulseAudio at a pinned
# commit, with the patches in patches/, cross-compiled with MinGW (32-bit).
#
#   docker build --output type=local,dest=out xntsrv/audio
#
# leaves out/pulseaudio.zip, whose pulseaudio\bin is what the installer puts
# in <install>\audio\bin.
#
# Based on the PulseAudio stage of pulseaudio-win32's build
# (https://github.com/pgaskin/pulseaudio-win32, MIT licence, Copyright (c)
# 2021 Patrick Gaskin), as are patches/0001-*.patch and mingw32-deps.sh.  Its
# installer, service, icon and resource stages are left out: XNTsrv starts
# pulseaudio.exe itself.

FROM opensuse/tumbleweed AS build
RUN zypper --non-interactive addrepo https://download.opensuse.org/repositories/windows:mingw:win32/openSUSE_Tumbleweed/windows:mingw:win32.repo && \
    zypper --non-interactive --gpg-auto-import-keys refresh && \
    zypper --non-interactive install \
        wget m4 git-core meson bsdtar gzip xmlstarlet findutils rpm \
        mingw32-filesystem mingw32-cross-gcc mingw32-cross-gcc-c++ mingw32-cross-binutils mingw32-cross-pkgconf \
        intltool gettext-tools orc \
        mingw32-libsndfile-devel mingw32-libintl-devel mingw32-win_iconv-devel mingw32-pcre-devel \
        mingw32-libspeex-devel mingw32-liborc-devel mingw32-libtool && \
    zypper clean
# Meson's own cross file for 32-bit MinGW, at a fixed revision.
RUN mkdir -p /usr/local/share/meson/cross && \
    wget -qO /usr/local/share/meson/cross/mingw32 https://raw.githubusercontent.com/mesonbuild/meson/ca30550e065991f9b2438e2a6fabc64fd2248806/cross/linux-mingw-w64-32bit.txt

# PulseAudio 15.0 plus a build fix (the commit pulseaudio-win32 v5 builds).
ARG PULSEAUDIO_COMMIT=6329a2498eb038f8a9537888280a62b00a93f68e
RUN git init -q /src/pulseaudio && \
    git -C /src/pulseaudio remote add origin https://gitlab.freedesktop.org/pulseaudio/pulseaudio.git && \
    git -C /src/pulseaudio fetch -q --depth 1 origin ${PULSEAUDIO_COMMIT} && \
    git -C /src/pulseaudio checkout -q FETCH_HEAD
COPY patches/ /src/patches/
RUN git -C /src/pulseaudio apply --verbose /src/patches/*.patch
ARG XNTSRV_AUDIO_VERSION=dev
RUN echo "15.0-xntsrv-${XNTSRV_AUDIO_VERSION}" | tee /src/pulseaudio/.tarball-version /src/pulseaudio/.version

# -std=gnu17 and the -Wno-error flags: PulseAudio 15 predates GCC 14, which
# turned these warnings into errors.
RUN meson setup \
        --cross-file mingw32 \
        -Dtests=false \
        -Ddatabase=simple \
        -Ddoxygen=false \
        -Dman=false \
        -Drunning-from-build-tree=false \
        -Dlegacy-database-entry-format=false \
        -Dprefix=/pulseaudio \
        -Dmodlibexecdir=/pulseaudio/bin \
        -Dbluez5=disabled \
        -Dc_args="-D__USE_MINGW_ANSI_STDIO=1 -D_WIN32_WINNT=0x0601 -std=gnu17 -Wno-error=incompatible-pointer-types -Wno-error=implicit-function-declaration -Wno-error=int-conversion" \
        /build/pulseaudio /src/pulseaudio && \
    ninja -C /build/pulseaudio && \
    meson install -C /build/pulseaudio
# Only the programs and modules: no static or development files, and no
# configuration, since XNTsrv's launcher writes the server's whole script.
RUN find /pulseaudio -name '*.a' -delete && \
    rm -rf /pulseaudio/lib /pulseaudio/include /pulseaudio/share /pulseaudio/etc /pulseaudio/bin/pa-info
COPY mingw32-deps.sh /src/
RUN bash /src/mingw32-deps.sh "https://download.opensuse.org/repositories/windows:/mingw:/win32/openSUSE_Tumbleweed" /pulseaudio/bin && \
    bsdtar -acf /pulseaudio.zip -C / pulseaudio

FROM scratch
COPY --from=build /pulseaudio.zip /
