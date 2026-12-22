#!/bin/bash
# Builds andoc with AddressSanitizer and UndefinedBehaviorSanitizer and lets it
# compile its own sources, the C tests and the runtime for every target:
# memory errors in the compiler make its output depend on the host.
# Zero-length copies from a null pointer are not reported.
#   tests/ir/san_check.sh        CC=gcc  JOBS=4
cd "$(dirname "$0")/../.." || exit 1
OUT=${OUT:-tests/out/san}
mkdir -p "$OUT"
echo 'int main(void){return 0;}' > "$OUT/t.c"
if ! ${CC:-cc} -fsanitize=address,undefined "$OUT/t.c" -o "$OUT/t" 2>/dev/null; then
  echo "san_check: SKIP (no sanitizers)"
  exit 0
fi
${CC:-cc} -g -O1 -std=c11 -fsanitize=address,undefined -fno-sanitize=nonnull-attribute \
  -fno-sanitize-recover=undefined src/*.c -o "$OUT/andoc" -lm || exit 1
export ANDOC_RESOURCE_DIR=$PWD ASAN_OPTIONS=detect_leaks=0 OUT
one() {
  log=$OUT/log.$$
  # programs may be unsupported on a target; only sanitizer reports count
  timeout 120 "$OUT/andoc" "$@" -w -o "$OUT/o.$$.o" > "$log" 2>&1
  if grep -qE "runtime error|AddressSanitizer" "$log"; then
    echo "FAIL $*"
    grep -m3 -E "runtime error|AddressSanitizer| in .*src/" "$log"
  fi
  rm -f "$log" "$OUT/o.$$.o"
}
export -f one
# Random _BitInt programs, small enough that the constants dominate.
for s in 1 2 3; do
  python3 tests/bitint/gen.py $s 120 > "$OUT/bitint_gen$s.c"
  python3 tests/bitint/divide.py $s 400 > "$OUT/bitint_div$s.c"
done
{
  for f in tests/c/c23_*.c tests/abi/cases/bitint*.c "$OUT"/bitint_*.c; do
    for t in aarch64-linux-gnu x86_64-linux-gnu x86_64-windows; do
      for o in 0 2; do echo "--target=$t -std=gnu23 -O$o -c $f"; done
    done
  done
  for f in src/*.c tests/c/*.c; do
    for t in aarch64-linux-android24 x86_64-linux-android24; do echo "--target=$t -O2 -c $f"; done
    echo "-O0 -c $f"
    echo "-O2 -c $f"   # with the host's headers, which an Android target may lack here
    echo "--target=x86_64-windows -O2 -c $f"
  done
  for f in runtime/posix/*.c; do echo "--target=x86_64-windows-posix -O2 -idirafter include/windows -c $f"; done
} | xargs -P "${JOBS:-4}" -I{} bash -c 'one {}' > "$OUT/result" 2>&1
if [ -s "$OUT/result" ]; then
  cat "$OUT/result"
  echo "san_check: FAIL"
  exit 1
fi
echo "san_check: OK"
