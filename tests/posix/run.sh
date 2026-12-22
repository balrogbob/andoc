#!/bin/sh
# Runs the POSIX layer tests: tests/posix/run.sh [AREA...]   (prints "posix: OK")
#
# Areas are the directories below tests/posix (core, libc, thread, ...). In an
# area, every NAME.c is a test program and every helpers/NAME.c a helper that
# tests may run (built as NAME.exe next to the tests; tests run with that
# directory as the current directory). Each test is built by
#   andoc --target=x86_64-windows-posix -O0 and -O2
# and run under Wine (tests/win/wine.sh). It passes when it exits 0, prints
# something, and no output line starts with "FAIL". A test containing the line
#   /* posix-test: compare-host */
# is also built with the host C compiler for Linux and its whole output must
# be identical (that is how formatting is checked against glibc). A file
# NAME.args holds arguments for the program.
#
# Environment: ANDOC, HOSTCC (default cc), OUT_BASE (default tests/out/posix),
# POSIX_TEST_FLAGS (extra andoc options), POSIX_TEST_EXTRA (extra sources
# linked into every test and helper), POSIX_TEST_FILTER (only tests whose
# name contains it), POSIX_TEST_TIMEOUT (seconds per test, default 180; a test
# that hangs exits 124).
ROOT=$(cd "$(dirname "$0")/../.." && pwd)
ANDOC=${ANDOC:-$ROOT/andoc}
HOSTCC=${HOSTCC:-cc}
OUT=${OUT_BASE:-$ROOT/tests/out/posix}
WINE="$ROOT/tests/win/wine.sh"
export ANDOC_RESOURCE_DIR=${ANDOC_RESOURCE_DIR:-$ROOT}
# Wine maps non-ASCII file names through the host locale; use UTF-8.
if locale -a 2>/dev/null | grep -qi "^c\.utf-\?8$"; then export LC_ALL=C.UTF-8; fi

if [ ! -f "$ROOT/lib/x86_64-windows-posix/libandoc_posix.a" ]; then
  echo "posix: lib/x86_64-windows-posix/libandoc_posix.a is missing (make rt)"
  exit 1
fi

if [ $# -gt 0 ]; then areas="$*"; else
  areas=$(cd "$ROOT/tests/posix" && for d in */; do d=${d%/}; [ -d "$d" ] && echo "$d"; done)
fi

fail=0
pass=0
for area in $areas; do
  src="$ROOT/tests/posix/$area"
  [ -d "$src" ] || { echo "posix: no area $area"; fail=1; continue; }
  for opt in O0 O2; do
    out="$OUT/$area/$opt"
    mkdir -p "$out"
    if [ -d "$src/helpers" ]; then
      for h in "$src"/helpers/*.c; do
        [ -f "$h" ] || continue
        hn=$(basename "$h" .c)
        # shellcheck disable=SC2086
        if ! "$ANDOC" --target=x86_64-windows-posix -$opt $POSIX_TEST_FLAGS -o "$out/$hn.exe" "$h" \
             $POSIX_TEST_EXTRA > "$out/$hn.build.log" 2>&1; then
          echo "FAIL $area/helpers/$hn ($opt): build"; sed 's/^/  /' "$out/$hn.build.log" | head -20
          fail=1
        fi
      done
    fi
    for t in "$src"/*.c; do
      [ -f "$t" ] || continue
      n=$(basename "$t" .c)
      case "$n" in *"${POSIX_TEST_FILTER:-}"*) ;; *) continue ;; esac
      args=""
      [ -f "$src/$n.args" ] && args=$(cat "$src/$n.args")
      # Tests named c23_* are C23 programs.
      case "$n" in c23_*) std=-std=c23 ;; *) std= ;; esac
      # shellcheck disable=SC2086
      if ! "$ANDOC" --target=x86_64-windows-posix -$opt $std $POSIX_TEST_FLAGS -o "$out/$n.exe" "$t" \
           $POSIX_TEST_EXTRA > "$out/$n.build.log" 2>&1; then
        echo "FAIL $area/$n ($opt): build"; sed 's/^/  /' "$out/$n.build.log" | head -20
        fail=1; continue
      fi
      # shellcheck disable=SC2086
      (cd "$out" && timeout -k 5 "${POSIX_TEST_TIMEOUT:-180}" "$WINE" "./$n.exe" $args > "$n.out" 2> "$n.err" < /dev/null)
      rc=$?
      if [ $rc -ne 0 ] || [ ! -s "$out/$n.out" ] || grep -q '^FAIL' "$out/$n.out"; then
        echo "FAIL $area/$n ($opt): exit $rc"
        tail -n 15 "$out/$n.out" | sed 's/^/  out: /'
        grep -v '^wine: \|^[0-9a-f]*:fixme:\|^[0-9a-f]*:err:' "$out/$n.err" | tail -n 10 | sed 's/^/  err: /'
        fail=1; continue
      fi
      if grep -q '^/\* posix-test: compare-host \*/' "$t" && [ $opt = O0 ]; then
        # shellcheck disable=SC2086
        if ! "$HOSTCC" -O1 -w -o "$out/$n.host" "$t" -lm -lpthread > "$out/$n.hbuild.log" 2>&1; then
          echo "FAIL $area/$n: host build"; head -20 "$out/$n.hbuild.log" | sed 's/^/  /'
          fail=1; continue
        fi
        # shellcheck disable=SC2086
        (cd "$out" && "./$n.host" $args > "$n.hout" 2>/dev/null < /dev/null)
        if ! cmp -s "$out/$n.out" "$out/$n.hout"; then
          echo "FAIL $area/$n: output differs from the host's"
          diff "$out/$n.hout" "$out/$n.out" 2>/dev/null | head -20 | sed 's/^/  /'
          fail=1; continue
        fi
      fi
      pass=$((pass + 1))
    done
  done
done
if [ $fail -ne 0 ]; then
  echo "posix: FAILED ($pass passed)"
  exit 1
fi
echo "posix: OK ($pass passed)"
