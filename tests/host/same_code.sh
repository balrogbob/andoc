#!/bin/bash
# andoc must not depend on the compiler that builds it: built by gcc and by
# clang it has to make the same objects (tests/c, for both architectures).
# Finds results that depend on the order in which C evaluates arguments.
#
#   tests/host/same_code.sh [DIR]     (skipped without clang)
set -u
ROOT=$(cd "$(dirname "$0")/../.." && pwd)
D=${1:-$ROOT/tests/out/same_code}
command -v clang > /dev/null && command -v gcc > /dev/null || { echo "same_code: SKIP (needs gcc and clang)"; exit 0; }
export ANDOC_RESOURCE_DIR=$ROOT D
mkdir -p "$D"
for cc in gcc clang; do
  $cc -std=gnu11 -O2 -w -o "$D/andoc-$cc" "$ROOT"/src/*.c -lm &
done
wait
[ -x "$D/andoc-gcc" ] && [ -x "$D/andoc-clang" ] || { echo "same_code: andoc does not build"; exit 1; }

one() {   # source, architecture, options
  local f=$1 a=$2 o=$3 n flags
  flags=$(sed -n 's%^// flags: *%%p' "$f" | head -1)      # as tests/abi has them
  n=$D/$(basename "$f").$a$o
  for cc in gcc clang; do
    rm -f "$n.$cc.o"
    "$D/andoc-$cc" --target=$a-linux-gnu $o $flags -c -w "$f" -o "$n.$cc.o" 2> "$n.$cc.log"
    echo "status $?" >> "$n.$cc.log"
  done
  if ! cmp -s "$n.gcc.log" "$n.clang.log" || { [ -f "$n.gcc.o" ] && ! cmp -s "$n.gcc.o" "$n.clang.o"; }; then
    echo "DIFFERENT $f $a $o"
  fi
  [ -n "${KEEP:-}" ] || rm -f "${n:?}".*
}
export -f one
files=("$ROOT"/tests/c/*.c)
for g in "$ROOT"/tests/bench/simd/*.c; do [ -f "$g" ] && files+=("$g"); done
for f in "${files[@]}"; do
  for a in x86_64 aarch64; do for o in -O0 -O2; do printf '%s\0' "$f" "$a" "$o"; done; done
done > "$D/list"
# Vectors of 32 bytes: the ABI's cases and random programs.
avx=("$ROOT"/tests/abi/cases/vectors_avx.c)
for i in 1 2 3 4 5 6; do
  a=avx; [ $((i % 2)) = 0 ] && a=avx2
  { echo "// flags: -m$a"; python3 -B "$ROOT/tests/fuzz/gen_vec.py" $i x86_64-$a; } > "$D/vec$i.c"
  avx+=("$D/vec$i.c")
done
for f in "${avx[@]}"; do for o in -O0 -O2; do printf '%s\0' "$f" x86_64 "$o"; done; done >> "$D/list"
xargs -0 -n 3 -P "${JOBS:-4}" bash -c 'one "$@"' _ < "$D/list" > "$D/result"
cat "$D/result"
if [ -s "$D/result" ]; then echo "same_code: FAILED"; exit 1; fi
echo "same_code: OK (${#files[@]} files, ${#avx[@]} with AVX)"
