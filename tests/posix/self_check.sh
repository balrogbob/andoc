#!/bin/sh
# andoc built by itself for x86_64-windows-posix, where fork() shares the
# parent's memory: several source files in one command must not see each
# other's macros and declarations. Runs andoc.exe under Wine
# (tests/win/wine.sh), or directly on Windows. Needs the runtime (make rt).
# Prints "self_check: OK".
root=$(cd "$(dirname "$0")/../.." && pwd)
out="$root/tests/out/posix/self"
ANDOC=${ANDOC:-$root/andoc}
ANDOC_RESOURCE_DIR=${ANDOC_RESOURCE_DIR:-$root}
export ANDOC_RESOURCE_DIR
case "$(uname -s)" in
  MINGW*|MSYS*|CYGWIN*|Windows_NT) run= ;;
  *)
    command -v wine > /dev/null || [ -x /usr/lib/wine/wine64 ] || { echo "self_check: SKIPPED (no wine)"; exit 0; }
    run="sh $root/tests/win/wine.sh" ;;
esac
rm -rf "${out:?}"
mkdir -p "$out/a b" && cd "$out" || exit 1
"$ANDOC" --target=x86_64-windows-posix -O1 -w -o andoc.exe "$root"/src/*.c -lm ||
  { echo "self_check: cannot build andoc.exe"; exit 1; }
fail=0
ok() { echo "self_check: $1 ok"; }
bad() { echo "self_check: $1: FAILED"; cat log 2> /dev/null; fail=1; }
try() { n=$1; shift; if $run ./andoc.exe "$@" > log 2>&1; then ok "$n"; else bad "$n"; fi; }
# prints NAME PROGRAM TEXT
prints() { if [ "$($run "$2" 2> log | tr -d '\r')" = "$3" ]; then ok "$1"; else bad "$1"; fi; }

printf '#include <stdint.h>\nuint8_t a = 40;\n#define TWO 3\nstatic int helper;\n' > m1.c
printf '#include <stdint.h>\n#include <stdio.h>\n#ifndef TWO\n#define TWO 2\n#endif\nextern uint8_t a;\nstatic long helper;\nint main(void) { printf("%%d %%s\\n", a + TWO + (int)helper, S); return 0; }\n' > "a b/m2.c"
for t in x86_64-windows-posix x86_64-windows; do
  try "two files, $t" --target=$t '-DS="x y\\z"' m1.c "a b/m2.c" -o "m $t.exe"
  prints "two files run, $t" "./m $t.exe" '42 x y\z'
done
try "-c with two files" -c --target=x86_64-windows-posix -DS='""' m1.c "a b/m2.c"
[ -s m1.o ] && [ -s m2.o ] && ok "both objects" || bad "both objects"
echo 'int broken(void) { return nothing; }' > bad.c
if $run ./andoc.exe -c --target=x86_64-windows-posix m1.c bad.c > log 2>&1; then bad "an error in the second file"
elif grep -q "bad.c:1" log; then ok "an error in the second file"; else bad "an error in the second file"; fi
if $run ./andoc.exe --target=x86_64-windows-posix -fsyntax-only -x c - < m1.c > log 2>&1; then ok "standard input"; else bad "standard input"; fi
[ $fail -eq 0 ] && echo "self_check: OK"
exit $fail
