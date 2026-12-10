#!/bin/sh
# Builds OpenSSL statically, for the bridge's encryption, from a source tree
# (this repository's openssl/ folder), into PREFIX (include/ and lib/), for
# the Makefile's OPENSSL=PREFIX.  Only what the bridge needs: libcrypto and
# libssl, no programs, tests or documentation.
#
#   build-openssl.sh SOURCE PREFIX [CC]
#
# CC=musl-gcc gives the fully static bridge that the Windows installer ships.
# musl-gcc does not see the kernel headers by default; they are added after
# its own.
#
# SPDX-License-Identifier: MIT
set -eu
src=$(cd "$1" && pwd)
prefix=$2
cc=${3:-cc}
mkdir -p "$prefix"
prefix=$(cd "$prefix" && pwd)
build=$(mktemp -d)
trap 'rm -rf "$build"' EXIT

extra=''
case $cc in
    *musl*) extra='-idirafter /usr/include -idirafter /usr/include/x86_64-linux-gnu' ;;
esac

cd "$build"
# shellcheck disable=SC2086 # $extra is a list of flags
CC=$cc "$src/Configure" linux-x86_64 no-shared no-tests no-docs no-apps no-module no-engine \
    no-dso no-legacy no-quic no-async --prefix="$prefix" --libdir=lib $extra >/dev/null
make -j"$(nproc)" build_libs >/dev/null
make install_dev >/dev/null 2>&1
echo "build-openssl.sh: $(sed -n 's/.*OPENSSL_VERSION_TEXT *"\(.*\)".*/\1/p' "$prefix/include/openssl/opensslv.h") in $prefix"
