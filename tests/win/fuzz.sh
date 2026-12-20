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
               ! "$CC" "$W/a.obj" -o "$W/a.exe" >> "$W/a.log" 2>&1; then
                echo "[$gen $s -$opt] build FAILED"; tail -3 "$W/a.log"
                cp "$p" "$OUT/"; fails=$((fails + 1)); continue
            fi
            timeout 60 "$WINE" "$W/a.exe" 2>&1 | tr -d '\r' > "$W/a.out"
            if ! cmp -s "$W/ref.out" "$W/a.out"; then
                echo "[$gen $s -$opt] MISMATCH"; diff "$W/ref.out" "$W/a.out" | head -5
                cp "$p" "$OUT/"; fails=$((fails + 1))
            fi
        done
    done
done
echo "win fuzz: $runs runs, $fails failures"
[ $fails -eq 0 ]
