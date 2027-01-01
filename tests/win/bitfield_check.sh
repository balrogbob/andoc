#!/usr/bin/env bash
# The layout of bit-fields for x86_64-windows, against mingw-w64 gcc, under
# Wine: sizes, alignments, offsets, the bytes that stores and initializers
# write, and the values read back, for fixed and random structures in C and
# C++ (tests/win/bitfields.py), at -O0 and -O2.
#
#   tests/win/bitfield_check.sh [PROGRAMS] [SEED] [STRUCTURES]
#
# Prints "bitfield_check: OK" when all agree; the programs that do not are
# kept in tests/out/win/bitfields. Needs `make rt-windows`.
# Environment: ANDOC, MINGW_CC, MINGW_CXX, JOBS (how many programs at once).
set -u
ROOT=$(cd "$(dirname "$0")/../.." && pwd)
ANDOC=${ANDOC:-$ROOT/andoc}
CC=${MINGW_CC:-x86_64-w64-mingw32-gcc}
CXX=${MINGW_CXX:-x86_64-w64-mingw32-g++}
WINE="$ROOT/tests/win/wine.sh"
OUT="$ROOT/tests/out/win/bitfields"
export ANDOC_RESOURCE_DIR=${ANDOC_RESOURCE_DIR:-$ROOT}

# one LANGUAGE SEED STRUCTURES
one() {
  local lang=$1 b="$OUT/$1.$2" ref="$CC -std=gnu2x" drv="-std=gnu23" ok=1 opt
  local src="$b.c"
  if [ "$lang" = c++ ]; then
    command -v "$CXX" > /dev/null || { echo "$lang $2: skipped, no $CXX"; return; }
    src="$b.cpp" ref="$CXX -static -std=gnu++20" drv="--driver-mode=g++ -std=gnu++20"
  fi
  python3 "$ROOT/tests/win/bitfields.py" "$lang" "$2" "$3" > "$src" &&
    $ref -w -O0 "$src" -o "$b.ref.exe" > "$b.log" 2>&1 && "$WINE" "$b.ref.exe" > "$b.ref" 2> /dev/null ||
    { echo "FAIL $lang $2: no reference"; head -5 "$b.log"; return; }
  for opt in -O0 -O2; do
    if ! "$ANDOC" $drv --target=x86_64-windows -w $opt "$src" -o "$b$opt.exe" > "$b.log" 2>&1; then
      echo "FAIL $lang $2 $opt: build"; head -5 "$b.log"; ok=0; continue
    fi
    "$WINE" "$b$opt.exe" > "$b$opt.out" 2> /dev/null
    if ! cmp -s "$b.ref" "$b$opt.out"; then
      echo "FAIL $lang $2 $opt ($src)"; diff "$b.ref" "$b$opt.out" | head -6; ok=0
    fi
  done
  [ $ok = 1 ] && { echo "pass"; rm -f "$b".* "$b"-*; }
}

if [ "${1:-}" = --one ]; then shift; one "$@"; exit 0; fi
programs=${1:-4} seed=${2:-1} structures=${3:-150}
command -v "$CC" > /dev/null || { echo "bitfield_check: $CC not found" >&2; exit 2; }
mkdir -p "$OUT"
# The first run creates Wine's prefix, which two must not do at once.
echo 'int main(void) { return 0; }' > "$OUT/first.c"
"$CC" "$OUT/first.c" -o "$OUT/first.exe" && "$WINE" "$OUT/first.exe" > /dev/null 2>&1 ||
  { echo "bitfield_check: cannot run programs" >&2; exit 2; }
for ((i = 0; i < programs; i++)); do
  echo "c $((seed + i)) $structures"
  echo "c++ $((seed + i)) $structures"
done | xargs -P "${JOBS:-$(nproc)}" -L 1 "$0" --one > "$OUT/log"
grep -v '^pass$' "$OUT/log"
grep -q '^FAIL' "$OUT/log" && { echo "bitfield_check: failed"; exit 1; }
echo "bitfield_check: $(grep -c '^pass$' "$OUT/log") programs of $structures structures and more agree"
echo "bitfield_check: OK"
