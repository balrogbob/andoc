#!/usr/bin/env bash
# Differential fuzzing of the Windows x64 code generation under Wine.
#
#   tests/win/fuzz.sh [COUNT] [SEED]
#
# Programs from tests/fuzz/gen.py and tests/fuzz/gen_stress.py (stress: many
# arguments, struct arguments and results, variadic and indirect calls, big
# frames) are compiled by andoc --target=x86_64-windows-posix (the generators
# assume LP64) at -O0, -O1 and -O2, linked by mingw gcc and run under Wine.
# The reference is the same program built by the host gcc -O0 for Linux and
# run natively (an LP64 program, as the posix flavour is). printf's %l
# conversions become %ll in every build, since the Windows C library's %lx
# reads 32 bits. Failing programs are kept in tests/out/win/fuzz/.
#
# FUZZ_UNWIND=1 also links tests/win/unwind/sampler.c: a thread that suspends
# the program at random instructions inside andoc code and walks its stack
# with the Windows unwind tables (.pdata/.xdata) up to main, in a second
# executable next to the compared one (the sampler runs main repeatedly
# beforehand, which changes the program's global state). Each sampled run
# must report no bad walk ("unwind sampler: ... 0 bad" on stderr).
# UW_SAMPLE_MS (default 300) is how long main is repeated while sampling.
set -u
ROOT=$(cd "$(dirname "$0")/../.." && pwd)
COUNT=${1:-50}
SEED=${2:-1}
ANDOC=${ANDOC:-$ROOT/andoc}
CC=${MINGW_CC:-x86_64-w64-mingw32-gcc}
WINE="$ROOT/tests/win/wine.sh"
OUT="$ROOT/tests/out/win/fuzz"
export ANDOC_RESOURCE_DIR=${ANDOC_RESOURCE_DIR:-$ROOT}
mkdir -p "$OUT"
W=$(mktemp -d "${TMPDIR:-/tmp}/andoc-winfuzz.XXXXXX")
trap 'rm -rf "$W"' EXIT
fails=0 runs=0
UNWIND=${FUZZ_UNWIND:-0}
samples=0
if [ "$UNWIND" = 1 ]; then
    for f in sampler sampler_begin sampler_end; do
        "$CC" -O2 -c "$ROOT/tests/win/unwind/$f.c" -o "$W/$f.o" || { echo "sampler build failed"; exit 2; }
    done
fi
for ((i = 0; i < COUNT; i++)); do
    s=$((SEED + i))
    for gen in gen gen_stress; do
        p="$W/$gen.$s.c"
        python3 "$ROOT/tests/fuzz/$gen.py" "$s" | sed 's/%l\([xdu]\)/%ll\1/g' > "$p" ||
            { echo "generator failed"; exit 2; }
        ${HOST_CC:-gcc} -w -O0 "$p" -o "$W/ref" > "$W/ref.log" 2>&1 || { echo "[$gen $s] reference build failed"; continue; }
        timeout 60 "$W/ref" > "$W/ref.out" 2>&1
        for opt in O0 O1 O2; do
            runs=$((runs + 1))
            if ! "$ANDOC" --target=x86_64-windows-posix -$opt -c "$p" -o "$W/a.o" > "$W/a.log" 2>&1 ||
               ! python3 "$ROOT/tests/win/elf2coff.py" "$W/a.o" "$W/a.obj" >> "$W/a.log" 2>&1 ||
               ! "$CC" "$W/a.obj" -o "$W/a.exe" >> "$W/a.log" 2>&1 ||
               { [ "$UNWIND" = 1 ] && ! "$CC" "$W/sampler.o" "$W/sampler_begin.o" "$W/a.obj" \
                     "$W/sampler_end.o" -o "$W/u.exe" >> "$W/a.log" 2>&1; }; then
                echo "[$gen $s -$opt] build FAILED"; tail -3 "$W/a.log"
                cp "$p" "$OUT/"; fails=$((fails + 1)); continue
            fi
            timeout 60 "$WINE" "$W/a.exe" 2>&1 | tr -d '\r' > "$W/a.out"
            if [ "$UNWIND" = 1 ]; then
                timeout 120 "$WINE" "$W/u.exe" > /dev/null 2> "$W/u.err"
                if ! grep -q "^unwind sampler: .* 0 bad" "$W/u.err"; then
                    echo "[$gen $s -$opt] UNWIND"; tr -d '\r' < "$W/u.err" | tail -3
                    cp "$p" "$OUT/"; fails=$((fails + 1)); continue
                fi
                n=$(sed -n 's/^unwind sampler: \([0-9]*\) samples.*/\1/p' "$W/u.err")
                samples=$((samples + ${n:-0}))
            fi
            if ! cmp -s "$W/ref.out" "$W/a.out"; then
                echo "[$gen $s -$opt] MISMATCH"; diff "$W/ref.out" "$W/a.out" | head -5
                cp "$p" "$OUT/"; fails=$((fails + 1))
            fi
        done
    done
done
if [ "$UNWIND" = 1 ]; then
    echo "win fuzz: $runs runs, $fails failures, $samples stack walks from andoc code"
else
    echo "win fuzz: $runs runs, $fails failures"
fi
[ $fails -eq 0 ]
