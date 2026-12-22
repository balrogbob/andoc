#!/usr/bin/env bash
# Random _BitInt programs (gen.py) and divisions (divide.py) compiled by andoc
# and compared with the results Python computes, on x86_64 and aarch64 (under
# qemu), -O0 and -O2.
#
#   tests/bitint/run.sh [ROUNDS [SEED [CASES [MAXWIDTH]]]]
#
# Default: 4 rounds of 250 cases and 2000 divisions each, widths up to 700 bits; every fourth round
# uses widths up to 3000. ARCHS selects the targets, e.g. ARCHS=x86_64; the two
# Windows ones, x86_64-windows and x86_64-windows-posix, run under Wine.
# SELF_CHECK=gcc-14 runs the programs through that compiler instead, to check
# the generator.
set -u
ROOT=$(cd "$(dirname "$0")/../.." && pwd)
ANDOC=${ANDOC:-$ROOT/andoc}
export ANDOC_RESOURCE_DIR=${ANDOC_RESOURCE_DIR:-$ROOT}
rounds=${1:-4} seed=${2:-1} cases=${3:-250} maxw=${4:-0}
out=${OUT_BASE:-$ROOT/tests/out}/bitint
mkdir -p "$out"
fail=0 n=0
for ((r = 0; r < rounds; r++, seed++)); do
    w=$maxw
    [ "$w" = 0 ] && { w=700; [ $((r % 4)) = 3 ] && w=3000; }
    for kind in gen divide; do
        src=$out/$kind$seed.c
        n_cases=$cases
        [ $kind = divide ] && n_cases=$((cases * 8))
        python3 "$ROOT/tests/bitint/$kind.py" "$seed" "$n_cases" "$w" > "$src" || exit 2
        ok=1
        for arch in ${ARCHS:-x86_64 aarch64}; do
            case $arch in
                x86_64) cc=cc run= ;;
                aarch64) cc=aarch64-linux-gnu-gcc run="qemu-aarch64 -L /usr/aarch64-linux-gnu" ;;
                x86_64-windows*) run=$ROOT/tests/win/wine.sh ;;
            esac
            for o in 0 2; do
                exe=$out/$kind$seed.$arch.$o
                if [ -n "${SELF_CHECK:-}" ]; then
                    [ $arch = x86_64 ] || continue
                    $SELF_CHECK -std=gnu23 -w -O$o "$src" -o "$exe" > "$exe.log" 2>&1
                elif [[ $arch = *windows* ]]; then
                    "$ANDOC" --target=$arch -std=gnu23 -O$o "$src" -o "$exe.exe" > "$exe.log" 2>&1 &&
                        mv "$exe.exe" "$exe"
                else
                    { "$ANDOC" --target=$arch-linux-gnu -std=gnu23 -O$o -c "$src" -o "$exe.o" &&
                      $cc "$exe.o" "$ROOT/lib/$arch/libandoc_rt.a" -o "$exe"; } > "$exe.log" 2>&1
                fi
                if [ $? = 0 ] && timeout 60 $run "$exe" >> "$exe.log" 2>&1; then
                    n=$((n + 1)); rm -f "$exe" "$exe.o" "$exe.log"
                else
                    echo "FAIL $kind seed $seed $arch -O$o ($exe.log)"; head -3 "$exe.log"
                    fail=$((fail + 1)) ok=0
                fi
            done
        done
        [ $ok = 1 ] && rm -f "$src"
    done
done
echo "bitint: $n passed, $fail failed"
[ $fail = 0 ]
