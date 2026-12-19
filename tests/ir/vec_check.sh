#!/usr/bin/env bash
# Differential test for the loop vectorizer (src/ir_vec.c).
#
#   tests/ir/vec_check.sh [--arch x86_64|aarch64|all]
#
# Compiles every tests/ir/vec/*.c with andoc at -O0 (the reference) and at
# -O2 with ANDOC_IR_VEC=1 (vectorizer on), for x86_64 and aarch64 (run under
# qemu-aarch64), and fails if any output differs. reduce.c is also built with
# -ffast-math (its fp sums are over small integers, so they are exact in any
# order). Environment: ANDOC overrides the compiler binary (default:
# <repo>/andoc).
set -u

ROOT=$(cd "$(dirname "$0")/../.." && pwd)
ANDOC=${ANDOC:-$ROOT/andoc}
export ANDOC_RESOURCE_DIR=${ANDOC_RESOURCE_DIR:-$ROOT}
arch=all
[ "${1:-}" = "--arch" ] && arch=${2:-all}

if [ ! -x "$ANDOC" ]; then
    echo "error: andoc binary not found at $ANDOC (run make first)" >&2
    exit 2
fi

dir=$(mktemp -d "${TMPDIR:-/tmp}/ir-vec-check.XXXXXX")
trap 'rm -rf "$dir"' EXIT
fail=0

run_arch() {
    local tag=$1 tgt=$2 cc=$3 run=$4
    for src in "$ROOT"/tests/ir/vec/*.c; do
        local p=$(basename "$src" .c)
        for fm in "" "-ffast-math"; do
            if [ -n "$fm" ] && [ "$p" != reduce ]; then continue; fi
            local key; key=$(printf "%s%s" "$p" "$fm" | tr - _)
            local ref="$dir/$key.$tag.ref" vec="$dir/$key.$tag.vec"
            if ! "$ANDOC" $tgt -O0 $fm -c -o "$dir/$key.$tag.ref.o" "$src" 2> "$dir/err"; then
                echo "FAIL $tag $p$fm: andoc -O0 failed"; cat "$dir/err"; fail=1; continue
            fi
            if ! ANDOC_IR_VEC=1 "$ANDOC" $tgt -O2 $fm -c -o "$dir/$key.$tag.vec.o" "$src" 2> "$dir/err"; then
                echo "FAIL $tag $p$fm: andoc -O2 (ANDOC_IR_VEC=1) failed"; cat "$dir/err"; fail=1; continue
            fi
            if ! $cc -o "$ref.exe" "$dir/$key.$tag.ref.o" -lm 2> "$dir/err" ||
               ! $cc -o "$vec.exe" "$dir/$key.$tag.vec.o" -lm 2> "$dir/err"; then
                echo "FAIL $tag $p$fm: link failed"; cat "$dir/err"; fail=1; continue
            fi
            timeout 60 $run "$ref.exe" > "$ref" 2>&1
            timeout 60 $run "$vec.exe" > "$vec" 2>&1
            if cmp -s "$ref" "$vec"; then
                echo "ok   $tag $p$fm"
            else
                echo "FAIL $tag $p$fm: vectorized output differs from -O0"
                diff "$ref" "$vec" | head -10
                fail=1
            fi
        done
    done
}

if [ "$arch" = all ] || [ "$arch" = x86_64 ]; then
    run_arch x86_64 "" cc ""
fi
if [ "$arch" = all ] || [ "$arch" = aarch64 ]; then
    if command -v aarch64-linux-gnu-gcc >/dev/null && command -v qemu-aarch64 >/dev/null; then
        run_arch aarch64 "--target=aarch64-linux-gnu" aarch64-linux-gnu-gcc "qemu-aarch64 -L /usr/aarch64-linux-gnu"
    else
        echo "skip aarch64: aarch64-linux-gnu-gcc or qemu-aarch64 not installed"
    fi
fi

if [ $fail -eq 0 ]; then
    echo "vec_check: OK"
else
    echo "vec_check: FAILED"
fi
exit $fail
