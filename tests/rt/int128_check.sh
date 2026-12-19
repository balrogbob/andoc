#!/usr/bin/env bash
# Differential test of the 128-bit integer helpers (runtime/int128.c).
#
#   tests/rt/int128_check.sh [RUNS]
#
# Each helper (__multi3, __divti3, __floattidf, __fixdfti, ...) is compiled
# twice: once with the host gcc and once with andoc for the aarch64 and x86_64
# android triples that 'make rt' uses. Only the helper symbols are renamed
# (objcopy --redefine-sym, to andoc_<name>), so the native __int128 operators
# in tests/rt/int128_test.c still reach libgcc's own helpers as the reference.
# The test compares every helper with the native result on edge and random
# inputs. x86_64 runs natively. aarch64 runs under qemu-aarch64 and is skipped
# when aarch64-linux-gnu-gcc, aarch64-linux-gnu-objcopy or qemu-aarch64 is
# missing.
#
# Environment: ANDOC overrides the compiler (default <repo>/andoc);
#   OUT_BASE overrides the output directory (default <repo>/tests/out).
set -u

ROOT=$(cd "$(dirname "$0")/../.." && pwd)
SRC="$ROOT/tests/rt"
OUT="${OUT_BASE:-$ROOT/tests/out}/int128"
ANDOC=${ANDOC:-$ROOT/andoc}
RUNS=${1:-200000}
export ANDOC_RESOURCE_DIR=${ANDOC_RESOURCE_DIR:-$ROOT}

HELPERS="__multi3 __divti3 __modti3 __udivti3 __umodti3 __udivmodti4
__ashlti3 __lshrti3 __ashrti3 __floattidf __floatuntidf __floattisf
__floatuntisf __fixdfti __fixunsdfti __fixsfti __fixunssfti"

RENAME=()
for h in $HELPERS; do
    RENAME+=(--redefine-sym "$h=andoc_$h")
done

mkdir -p "$OUT"
fail=0

# check <label> <cc> <objcopy> <runner> <andoc-triple> [cc flags...]
check() {
    local label=$1 cc=$2 objcopy=$3 runner=$4 triple=$5; shift 5
    local name=$label-$triple
    local gobj=$OUT/$name-gcc.o aobj=$OUT/$name-andoc.o
    local gbin=$OUT/$name-gcc aBin=$OUT/$name-andoc

    echo "== $label: gcc and andoc ($triple)"
    if ! "$cc" -std=gnu11 -O2 -c "$ROOT/runtime/int128.c" -o "$gobj" ||
       ! "$objcopy" "${RENAME[@]}" "$gobj" ||
       ! "$cc" -std=gnu11 -O2 "$@" -o "$gbin" "$SRC/int128_test.c" "$gobj"; then
        echo "int128: gcc build failed for $label" >&2
        fail=1; return
    fi
    if ! "$ANDOC" --target="$triple" -O1 -fPIC -c "$ROOT/runtime/int128.c" -o "$aobj" ||
       ! "$objcopy" "${RENAME[@]}" "$aobj" ||
       ! "$cc" -std=gnu11 -O2 "$@" -o "$aBin" "$SRC/int128_test.c" "$aobj"; then
        echo "int128: andoc build failed for $label" >&2
        fail=1; return
    fi
    for b in "$gbin" "$aBin"; do
        if ! $runner "$b" "$RUNS" > "$b.log"; then
            tail -n 40 "$b.log" >&2
            echo "int128: FAIL ($(basename "$b"))" >&2
            fail=1
        else
            echo "int128: ok ($(basename "$b"))"
        fi
    done
}

check x86_64 gcc objcopy "" x86_64-linux-android24

A64_CC=aarch64-linux-gnu-gcc
A64_OBJCOPY=aarch64-linux-gnu-objcopy
if command -v "$A64_CC" >/dev/null && command -v "$A64_OBJCOPY" >/dev/null &&
   command -v qemu-aarch64 >/dev/null; then
    check aarch64 "$A64_CC" "$A64_OBJCOPY" \
        "qemu-aarch64 -L /usr/aarch64-linux-gnu" aarch64-linux-android24 -static
else
    echo "== aarch64: skipped (needs $A64_CC, $A64_OBJCOPY and qemu-aarch64)"
fi

exit $fail
