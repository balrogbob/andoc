#!/bin/sh
# Builds a test with dev.sh (our library on the host) and with plain host gcc/glibc,
# runs both and requires identical output.   devcmp.sh test.c...
here=$(cd "$(dirname "$0")" && pwd)
out=$here/../../out/posix-libc
mkdir -p "$out"
rc=0
for t in "$@"; do
  n=$(basename "$t" .c)
  "$here/dev.sh" "$t" -o "$out/$n.dev" >"$out/$n.dev.log" 2>&1 || { echo "FAIL(build dev) $n"; cat "$out/$n.dev.log"; rc=1; continue; }
  gcc -std=gnu11 -O1 -w -D_GNU_SOURCE "$t" -o "$out/$n.host" -lm || { echo "FAIL(build host) $n"; rc=1; continue; }
  "$out/$n.dev" > "$out/$n.dev.out" 2>&1; "$out/$n.host" > "$out/$n.host.out" 2>&1
  if cmp -s "$out/$n.dev.out" "$out/$n.host.out"; then echo "ok $n"; else
    echo "FAIL $n"; diff "$out/$n.dev.out" "$out/$n.host.out" | head -${LINES_MAX:-20}; rc=1; fi
done
exit $rc
