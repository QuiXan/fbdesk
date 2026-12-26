#!/bin/sh
# Build the small static arm64 fbdesk using musl libc (about 190 KiB,
# compared with roughly 900 KiB for a static glibc build).
#
# It downloads the Debian arm64 musl/musl-dev .deb files into .musl-cache
# (no root, no installation) and extracts them into .musl-sysroot.  Only the
# aarch64-linux-gnu cross gcc, curl, dpkg-deb and make are required.
#
#   ./scripts/build-musl.sh
#   MUSL_VERSION=1.2.6-2 DEBIAN_MIRROR=https://deb.debian.org/debian ./scripts/build-musl.sh
set -eu

ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
cd "$ROOT"

CROSS=${CROSS_COMPILE:-aarch64-linux-gnu-}
CC=${CROSS}gcc
MUSL_VERSION=${MUSL_VERSION:-1.2.6-2}
DEBIAN_MIRROR=${DEBIAN_MIRROR:-https://mirrors.sustech.edu.cn/debian}
CACHE="$ROOT/.musl-cache"
SYSROOT="$ROOT/.musl-sysroot"
OBJ="$ROOT/.musl-obj"

LIBDIR="$SYSROOT/usr/lib/aarch64-linux-musl"
INCDIR="$SYSROOT/usr/include/aarch64-linux-musl"

if [ ! -f "$LIBDIR/libc.a" ] || [ ! -f "$INCDIR/stdio.h" ]; then
    mkdir -p "$CACHE" "$SYSROOT"
    for pkg in "musl_${MUSL_VERSION}_arm64.deb" \
               "musl-dev_${MUSL_VERSION}_arm64.deb"; do
        if [ ! -f "$CACHE/$pkg" ]; then
            echo "fetching $pkg"
            curl -4 -fL --retry 3 -o "$CACHE/$pkg" \
                "$DEBIAN_MIRROR/pool/main/m/musl/$pkg"
        fi
        dpkg-deb -x "$CACHE/$pkg" "$SYSROOT"
    done
fi

if [ ! -f "$LIBDIR/libc.a" ]; then
    echo "musl sysroot incomplete: $LIBDIR/libc.a missing" >&2
    exit 1
fi

GCCLIB=$("$CC" -print-file-name=libgcc.a)
GCCLIBDIR=$(dirname "$GCCLIB")
GCCINCLUDE=$("$CC" -print-file-name=include)

CFLAGS="-std=gnu11 -Os -Wall -Wextra -Wno-unused-parameter
  -fno-pie -fno-stack-protector -fno-asynchronous-unwind-tables
  -fno-unwind-tables -fno-ident -ffunction-sections -fdata-sections
  -nostdinc -isystem $INCDIR -isystem $GCCINCLUDE
  -idirafter /usr/include -idirafter /usr/include/aarch64-linux-gnu"

rm -rf "$OBJ"
mkdir -p "$OBJ"
SRC="src/gfx.c src/sysinfo.c src/vt.c src/pty.c src/config.c src/ui.c src/input.c src/fbdev.c src/calib.c src/main.c"
for f in $SRC; do
    # shellcheck disable=SC2086
    "$CC" $CFLAGS -c "$f" -o "$OBJ/$(basename "${f%.c}").o"
done

# shellcheck disable=SC2086
"$CC" -nostdlib -static -no-pie -Wl,--gc-sections -Wl,--build-id=none \
    -Wl,-z,noseparate-code -s -o "$ROOT/fbdesk" \
    "$LIBDIR/crt1.o" "$LIBDIR/crti.o" "$GCCLIBDIR/crtbeginT.o" "$OBJ"/*.o \
    -Wl,--start-group "$GCCLIB" "$GCCLIBDIR/libgcc_eh.a" "$LIBDIR/libc.a" \
    -Wl,--end-group "$GCCLIBDIR/crtend.o" "$LIBDIR/crtn.o"

ls -l "$ROOT/fbdesk"
echo "built static musl arm64: $ROOT/fbdesk"
