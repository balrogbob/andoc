#!/usr/bin/env bash
# Runs tests/c/c23_library.c, the C23 library functions, for native Windows
# (x86_64-windows, ucrt) under Wine: tests/win/c23_check.sh
# Environment: ANDOC, OUT_BASE (default <repo>/tests/out/win/c23).
set -u
ROOT=$(cd "$(dirname "$0")/../.." && pwd)
OUT="${OUT_BASE:-$ROOT/tests/out/win/c23}"
ANDOC=${ANDOC:-$ROOT/andoc}
export ANDOC_RESOURCE_DIR=${ANDOC_RESOURCE_DIR:-$ROOT}
mkdir -p "$OUT"
fail=0
for opt in O0 O2; do
    if ! "$ANDOC" --target=x86_64-windows -std=c23 -$opt -o "$OUT/library_$opt.exe" \
        "$ROOT/tests/c/c23_library.c"; then
        echo "FAIL c23_library ($opt): build"; fail=1; continue
    fi
    "$ROOT/tests/win/wine.sh" "$OUT/library_$opt.exe" > "$OUT/$opt.out" 2> "$OUT/$opt.err"
    status=$?
    if [ $status -ne 0 ] || [ "$(tail -n 1 "$OUT/$opt.out" | tr -d '\r')" != OK ]; then
        echo "FAIL c23_library ($opt): exit $status"; tail -n 20 "$OUT/$opt.out"; fail=1
    fi
done
[ $fail -eq 0 ] && echo "c23_check: OK"
exit $fail
