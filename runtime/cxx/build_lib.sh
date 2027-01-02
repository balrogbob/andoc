#!/bin/sh
# Builds the C++ library's compiled part (runtime/cxx/*.cpp) with andoc++.
# Usage: build_lib.sh <target> <archive> <object directory> [<ar>]
#
# The objects depend on the C library whose headers they are compiled with, so
# there is an archive for each: `make rt` makes lib/ARCH/libandocstd_gnu.a when
# this machine has glibc's headers for ARCH, and tools/android-resources.sh
# makes libandocstd.a from the NDK's (ANDOC_RESOURCE_DIR says where they are).
# For the Windows targets the archive is libandocstd.a too.
set -u
target=$1 lib=$2 obj=$3 ar=${4:-ar}
root=$(cd "$(dirname "$0")/../.." && pwd)
export ANDOC_RESOURCE_DIR="${ANDOC_RESOURCE_DIR:-$root}"
if ! printf '#include <stdlib.h>\n#include <wchar.h>\n' |
     "$root/andoc" --target="$target" -fsyntax-only -x c - 2> /dev/null; then
  echo "$(basename "$lib"): not built, no C library headers for $target"
  exit 0
fi
mkdir -p "$obj" || exit 1
# Relative names: they end up in the objects, which are the same on every host.
here=$PWD
case $obj in /* | ?:*) ;; *) obj=$here/$obj ;; esac
case $ANDOC_RESOURCE_DIR in /* | ?:*) ;; *) ANDOC_RESOURCE_DIR=$here/$ANDOC_RESOURCE_DIR ;; esac
case $lib in /* | ?:*) ;; *) lib=$here/$lib ;; esac
cd "$root" || exit 1
LC_ALL=C; export LC_ALL   # the order of the files is the same on every host, too
objs= bad=0
for f in runtime/cxx/*.cpp; do
  o=$obj/$(basename "$f" .cpp).o
  "$root/andoc" --target="$target" -std=c++17 -O2 -fPIC -fvisibility=hidden -c "$f" -o "$o" || bad=1
  objs="$objs $o"
done
[ $bad = 0 ] || exit 1
$ar rcs "$lib" $objs
