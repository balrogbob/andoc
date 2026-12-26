#!/usr/bin/env bash
# Speed of loops with vectors: andoc -O2 against gcc -O2.
#
#   tests/bench/simd/run.sh [--arch x86_64|aarch64] [--cc "andoc and options"] [name...]
#
# Prints the best time of one pass in ns, and that of andoc as a multiple of
# gcc's. aarch64 runs under qemu elsewhere, where only the results count.
# Environment: ANDOC, REF_CC, OUT_BASE.
set -eu

here=$(cd "$(dirname "$0")" && pwd)
ROOT=$(cd "$here/../../.." && pwd)
export ANDOC_RESOURCE_DIR=${ANDOC_RESOURCE_DIR:-$ROOT}
arch=$(uname -m)
cc=
names=()
while [ $# -gt 0 ]; do
    case "$1" in
        --arch) arch=$2; shift 2 ;;
        --cc) cc=$2; shift 2 ;;
        *) names+=("$1"); shift ;;
    esac
done
run=
case "$arch" in
    x86_64)
        ref=${REF_CC:-gcc}
        refopts="-msse4.2 -mpclmul"
        link=$ref ;;
    aarch64)
        ref=${REF_CC:-aarch64-linux-gnu-gcc}
        refopts="-march=armv8-a+crc"
        [ "$(uname -m)" = aarch64 ] || run="qemu-aarch64 -L /usr/aarch64-linux-gnu"
        link=$ref ;;
    *) echo "unknown architecture: $arch" >&2; exit 2 ;;
esac
cc=${cc:-${ANDOC:-$ROOT/andoc} --target=$arch-linux-gnu -O2}
out=${OUT_BASE:-$ROOT/tests/out/bench-simd}/$arch
mkdir -p "$out"
[ ${#names[@]} -gt 0 ] || names=(find xxh3 floats hex checksum matrix gnu)

$ref -O2 -c "$here/main.c" -o "$out/main.o"
printf '%-10s %10s %10s %7s\n' loop gcc andoc ratio
status=0
for n in "${names[@]}"; do
    $ref -O2 $refopts -c "$here/$n.c" -o "$out/$n.ref.o"
    if ! $cc -c "$here/$n.c" -o "$out/$n.o" 2> "$out/$n.log"; then
        printf '%-10s does not compile: %s\n' "$n" "$(grep -m1 error "$out/$n.log" || head -1 "$out/$n.log")"
        status=1
        continue
    fi
    $link "$out/main.o" "$out/$n.ref.o" -o "$out/$n.ref"
    $link "$out/main.o" "$out/$n.o" -o "$out/$n"
    # Each program twice, in turns: other processes disturb both alike.
    a=$($run "$out/$n.ref"); b=$($run "$out/$n") || b="$n 0 0 crash"
    a="$a $($run "$out/$n.ref")"; b="$b $($run "$out/$n" || echo "$n 0 0 crash")"
    echo "$a $b" | awk -v n="$n" '{
        g = $2 < $6 ? $2 : $6; m = $10 < $14 ? $10 : $14
        printf "%-10s %10.0f %10.0f %7.2f%s\n", n, g, m, m / g, $4 == $12 ? "" : "  WRONG RESULT"
        exit $4 != $12 }' || status=1
done
exit $status
