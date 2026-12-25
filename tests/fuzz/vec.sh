#!/bin/bash
# Random programs with many live vectors (gen_vec.py), compiled by gcc and by
# andoc at -O0, -O1 and -O2 on x86_64 and aarch64 (under qemu); all must print the
# same. With AVX and AVX2 also of 32 bytes, if the processor has them.
#
#   tests/fuzz/vec.sh [COUNT] [SEED]      (default: 40 programs from seed 1)
#
# A program with different output is saved in tests/out/fuzz/.
# Environment: ANDOC; JOBS (default 2).
set -u
ROOT=$(cd "$(dirname "$0")/../.." && pwd)
export ROOT ANDOC=${ANDOC:-$ROOT/andoc} ANDOC_RESOURCE_DIR=${ANDOC_RESOURCE_DIR:-$ROOT}
count=${1:-40}
first=${2:-1}
export D=$(mktemp -d)
trap 'rm -rf "${D:?}"' EXIT
mkdir -p "$ROOT/tests/out/fuzz"

one() {   # seed, architecture
    local s=$1 arch=$2 cc=gcc run= opt=-msse4.2 n="$D/$1.$2"
    [ "$arch" = aarch64 ] && cc=aarch64-linux-gnu-gcc run=qemu-aarch64 opt=
    case $arch in *-avx*) opt=-m${arch#*-} ;; esac
    python3 -B "$ROOT/tests/fuzz/gen_vec.py" "$s" "$arch" > "$n.c"
    if ! $cc $opt -w -O1 -fwrapv -fno-strict-aliasing -ffp-contract=off -static "$n.c" -o "$n.ref" 2> "$n.err"; then
        echo "seed $s, $arch: gcc: $(grep -m1 error "$n.err")"
        return
    fi
    if ! timeout 60 $run "$n.ref" > "$n.want"; then
        echo "seed $s, $arch: gcc's program fails"
        return
    fi
    for O in 0 1 2; do
        local why=
        if ! "$ANDOC" -target "${arch%-avx*}-linux-gnu" $opt -w -O$O -ffp-contract=off -c "$n.c" -o "$n.o" 2> "$n.err"; then
            why="does not compile: $(grep -m1 error "$n.err")"
        elif ! $cc -static "$n.o" -o "$n.exe" 2> "$n.err"; then
            why="does not link"
        elif ! timeout 60 $run "$n.exe" > "$n.got" 2>&1 || ! cmp -s "$n.want" "$n.got"; then
            why="different output, first in $(diff "$n.want" "$n.got" | sed -n 's/^< \(fn[0-9]*\) .*/\1/p' | head -1)"
        fi
        if [ -n "$why" ]; then
            cp "$n.c" "$ROOT/tests/out/fuzz/vec-$s-$arch.c"
            echo "seed $s, $arch -O$O: $why"
        fi
    done
    rm -f "$n".*
}
export -f one

archs=x86_64
grep -qw avx2 /proc/cpuinfo 2> /dev/null && archs="x86_64 x86_64-avx x86_64-avx2"
if command -v aarch64-linux-gnu-gcc > /dev/null && command -v qemu-aarch64 > /dev/null; then
    archs="$archs aarch64"
fi
for s in $(seq "$first" $((first + count - 1))); do
    for a in $archs; do echo "$s $a"; done
done | xargs -P "${JOBS:-2}" -L 1 bash -c 'one "$0" "$1"' > "$D/log" 2> /dev/null
sort -n -k2 "$D/log"
if [ -s "$D/log" ]; then
    echo "vec fuzz: $(wc -l < "$D/log") failures"
    exit 1
fi
echo "vec fuzz: $count programs, no difference"
