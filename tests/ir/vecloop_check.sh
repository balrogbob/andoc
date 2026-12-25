#!/usr/bin/env bash
# Differential test for loops with vectors (src/ir_vecloop.c, iv_widen in
# src/ir_opt.c): counters of all types, steps, bounds and offsets.
#
#   tests/ir/vecloop_check.sh [seeds] [first seed]
#
# The programs of vecloop_gen.py run compiled by gcc and by andoc at -O2, on
# x86_64 and aarch64 (under qemu), and must print the same.
#
# Environment: ANDOC overrides the compiler binary (default: <repo>/andoc).
set -u

ROOT=$(cd "$(dirname "$0")/../.." && pwd)
ANDOC=${ANDOC:-$ROOT/andoc}
export ANDOC_RESOURCE_DIR=${ANDOC_RESOURCE_DIR:-$ROOT}
seeds=${1:-4}
first=${2:-1}
D=$(mktemp -d)
trap 'rm -rf "${D:?}"' EXIT
status=0
gccopts="-w -O1 -fno-strict-aliasing -fwrapv"

check() {   # name, gcc, options of andoc, how to run
    $2 $gccopts "$D/t.c" -o "$D/ref" -static || exit 2
    if ! "$ANDOC" $3 -O2 -c "$D/t.c" -o "$D/t.o" || ! $2 "$D/t.o" -o "$D/t" -static; then
        echo "seed $s, $1: does not compile"
        status=1
        return
    fi
    $4 "$D/ref" > "$D/ref.txt"
    timeout 60 $4 "$D/t" > "$D/t.txt"
    if ! cmp -s "$D/ref.txt" "$D/t.txt"; then
        echo "seed $s, $1: different output, first in function $(diff "$D/ref.txt" "$D/t.txt" | sed -n 's/^< \([0-9]*\) .*/\1/p' | head -1)"
        status=1
    fi
}

for s in $(seq "$first" $((first + seeds - 1))); do
    python3 -B "$ROOT/tests/ir/vecloop_gen.py" "$s" 150 > "$D/t.c"
    check x86_64 gcc "-target x86_64-linux-gnu" ""
    if command -v aarch64-linux-gnu-gcc > /dev/null && command -v qemu-aarch64 > /dev/null; then
        check aarch64 aarch64-linux-gnu-gcc "-target aarch64-linux-gnu" qemu-aarch64
    fi
done
[ $status = 0 ] && echo "vecloop_check: OK" || echo "vecloop_check: FAILED"
exit $status
