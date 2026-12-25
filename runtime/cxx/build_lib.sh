#!/bin/sh
# Adds the C++ library's compiled part to libandocxx.a (make rt).
# Usage: build_lib.sh <android triple> <directory> <ar> "<flags>" <source>...
android=$1 dir=$2 ar=$3 flags=$4
shift 4
export ANDOC_RESOURCE_DIR="$PWD"
triple=
for t in "${android%-android*}-gnu" "$android"; do
  if echo '#include <pthread.h>' | ./andoc --target="$t" -fsyntax-only -x c - 2>/dev/null; then
    triple=$t
    break
  fi
done
if [ -z "$triple" ]; then
  echo "rt-cxx: no C library headers for $android: $dir/libandocxx.a has no C++ library"
  exit 0
fi
for f in "$@"; do
  o=$dir/cxx-obj/lib_$(basename "$f" .cpp).o
  ./andoc --target="$triple" -std=c++17 $flags -c "$f" -o "$o" || exit 1
  "$ar" rs "$dir/libandocxx.a" "$o" 2>/dev/null || exit 1
done
