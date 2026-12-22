#!/usr/bin/env bash
# Runs tests/c/c23_library.c and tests/c/complex_library.c, the C23 and the
# complex library functions, for native Windows (x86_64-windows, ucrt) under
# Wine: tests/win/c23_check.sh
# Environment: ANDOC, OUT_BASE (default <repo>/tests/out/win/c23).
set -u
ROOT=$(cd "$(dirname "$0")/../.." && pwd)
OUT="${OUT_BASE:-$ROOT/tests/out/win/c23}"
ANDOC=${ANDOC:-$ROOT/andoc}
export ANDOC_RESOURCE_DIR=${ANDOC_RESOURCE_DIR:-$ROOT}
mkdir -p "$OUT"
fail=0
for test in c23_library complex_library; do
    case $test in c23_*) std=c23 ;; *) std=gnu11 ;; esac
    for opt in O0 O2; do
        exe="$OUT/${test}_$opt"
        if ! "$ANDOC" --target=x86_64-windows -std=$std -$opt -o "$exe.exe" \
            "$ROOT/tests/c/$test.c"; then
            echo "FAIL $test ($opt): build"; fail=1; continue
        fi
        "$ROOT/tests/win/wine.sh" "$exe.exe" > "$exe.out" 2> "$exe.err"
        status=$?
        if [ $status -ne 0 ] || [ "$(tail -n 1 "$exe.out" | tr -d '\r')" != OK ]; then
            echo "FAIL $test ($opt): exit $status"; tail -n 20 "$exe.out"; fail=1
        fi
    done
done
[ $fail -eq 0 ] && echo "c23_check: OK"
exit $fail
