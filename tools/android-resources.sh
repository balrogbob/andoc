#!/bin/sh
# Assemble an AndoC resource directory for an Android target from the NDK.
#
#   tools/android-resources.sh NDK ARCH API OUT
#
#   NDK   Android NDK root (r26 or newer), e.g. $ANDROID_NDK_ROOT
#   ARCH  aarch64 or x86_64
#   API   minimum API level the output targets (24 or higher)
#   OUT   directory to create; afterwards ANDOC_RESOURCE_DIR=OUT works with
#         andoc --target=ARCH-linux-androidAPI (or andoc running on Android)
#
# Layout written (the paths src/main.c looks in):
#   OUT/include/                                   AndoC's own headers
#   OUT/sysroot/ARCH-linux-android/usr/include/    Bionic headers (this ABI only)
#   OUT/sysroot/ARCH-linux-android/usr/lib/ARCH-linux-android/API/
#                                                  libc.so, libm.so, ... stubs
#   OUT/lib/ARCH/crtbegin_dynamic.o, crtend_android.o, crtbegin_so.o, crtend_so.o
#   OUT/lib/ARCH/libandoc_c23.a                    C23 library functions
#   OUT/lib/ARCH/libandocxx.a                      C++ runtime (exceptions)
#   OUT/lib/ARCH/libandocstd.a                     C++ library, compiled here
#                                                  by ./andoc for this API
#   OUT/lib/ARCH/libandoc_rt.a                     helper routines (from
#                                                  lib/ARCH/ if built with
#                                                  `make rt`, else the NDK's
#                                                  compiler-rt builtins)
set -eu
[ $# = 4 ] || { sed -n 2,25p "$0"; exit 2; }
NDK=$1 ARCH=$2 API=$3 OUT=$4
ROOT=$(cd "$(dirname "$0")/.." && pwd)
case $ARCH in aarch64|x86_64) ;; *) echo "unknown ARCH '$ARCH'" >&2; exit 2;; esac
TRIPLE=$ARCH-linux-android

HOST_TAG=linux-x86_64
[ "$(uname -s)" = Darwin ] && HOST_TAG=darwin-x86_64
TC=$NDK/toolchains/llvm/prebuilt/$HOST_TAG
SYS=$TC/sysroot
[ -d "$SYS/usr/include" ] || { echo "no NDK sysroot at $SYS" >&2; exit 1; }
LIBDIR=$SYS/usr/lib/$TRIPLE/$API
[ -d "$LIBDIR" ] || { echo "the NDK has no API $API libraries for $TRIPLE" >&2; exit 1; }

rm -rf "$OUT"
mkdir -p "$OUT/lib/$ARCH" "$OUT/sysroot/$TRIPLE/usr/lib/$TRIPLE/$API"
cp -R "$ROOT/include" "$OUT/include"

# Headers: everything except the other ABIs' arch-specific directories.
INC=$OUT/sysroot/$TRIPLE/usr/include
mkdir -p "$INC"
for e in "$SYS/usr/include"/*; do
  n=$(basename "$e")
  case $n in *-linux-android*) [ "$n" = "$TRIPLE" ] || continue;; esac
  cp -R "$e" "$INC/"
done

# Stub shared libraries and start files for the API level.
for f in "$LIBDIR"/*.so "$LIBDIR"/crt*.o; do
  [ -e "$f" ] && cp "$f" "$OUT/sysroot/$TRIPLE/usr/lib/$TRIPLE/$API/"
done
for f in crtbegin_dynamic.o crtend_android.o crtbegin_so.o crtend_so.o; do
  cp "$LIBDIR/$f" "$OUT/lib/$ARCH/"
done

if [ -f "$ROOT/lib/$ARCH/libandoc_rt.a" ]; then
  cp "$ROOT/lib/$ARCH/libandoc_rt.a" "$OUT/lib/$ARCH/"
  for f in libandoc_c23.a libandocxx.a; do
    [ ! -f "$ROOT/lib/$ARCH/$f" ] || cp "$ROOT/lib/$ARCH/$f" "$OUT/lib/$ARCH/"
  done
  if [ -x "$ROOT/andoc" ]; then
    OUT=$(cd "$OUT" && pwd)
    ANDOC_RESOURCE_DIR=$OUT sh "$ROOT/runtime/cxx/build_lib.sh" "$TRIPLE$API" \
      "$OUT/lib/$ARCH/libandocstd.a" "$OUT/std-obj"
    rm -rf "$OUT/std-obj"
  fi
else
  RT=$(ls "$TC"/lib/clang/*/lib/linux/libclang_rt.builtins-$ARCH-android.a 2>/dev/null | head -1)
  [ -n "$RT" ] && cp "$RT" "$OUT/lib/$ARCH/libandoc_rt.a"
fi
echo "wrote $OUT ($(du -sh "$OUT" | cut -f1))"
