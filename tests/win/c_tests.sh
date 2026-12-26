#!/usr/bin/env bash
# Runs the C test suite (tests/c/*.c) for Windows under Wine.
#
#   tests/win/c_tests.sh [TEST...]
#
# Each test is compiled by andoc --target=x86_64-windows-posix (the suite
# assumes LP64; the posix flavour has the same Microsoft x64 calling
# convention as the native one) at -O0 and -O2, converted to COFF by
# tests/win/elf2coff.py, linked by mingw gcc with the support files common.c
# and abi_helper.c (built by mingw gcc with long mapped to long long, so the
# two agree on LP64 types) and run under Wine. A test passes when it exits 0
# and its last line is "OK". Tests that need what Windows does not have
# (pthreads), or that assume what is not true on Windows, are skipped:
#   libc        needs C library headers for Windows (include/windows/, to come)
#   longdouble  expects long double to be wider than double
#
# Environment: ANDOC, MINGW_CC, OUT_BASE (default <repo>/tests/out/win/c).
set -u
ROOT=$(cd "$(dirname "$0")/../.." && pwd)
SRC="$ROOT/tests/c"
OUT="${OUT_BASE:-$ROOT/tests/out/win/c}"
ANDOC=${ANDOC:-$ROOT/andoc}
CC=${MINGW_CC:-x86_64-w64-mingw32-gcc}
WINE="$ROOT/tests/win/wine.sh"
export ANDOC_RESOURCE_DIR=${ANDOC_RESOURCE_DIR:-$ROOT}
mkdir -p "$OUT"

# Support files: system headers first, then long -> long long for the rest.
for s in common abi_helper; do
    {
        echo '#include <stdio.h>'
        echo '#include <stdlib.h>'
        echo '#include <string.h>'
        echo '#include <stdint.h>'
        echo '#define long long long'
        echo "#include \"$SRC/$s.c\""
    } > "$OUT/$s.wrap.c"
    if ! "$CC" -w -O1 -I"$SRC" -c "$OUT/$s.wrap.c" -o "$OUT/$s.obj" > "$OUT/$s.log" 2>&1; then
        echo "c_tests: building $s.c FAILED"; head -c 800 "$OUT/$s.log"; exit 1
    fi
done

# andoc's code for _BitInt, complex numbers and _Float16 may call its runtime library.
rt=()
for o in bitint bitint_fp complex cpu half; do
    if python3 "$ROOT/tests/win/elf2coff.py" "$ROOT/lib/x86_64-windows-posix/rt-obj/$o.o" \
            "$OUT/rt_$o.obj" > /dev/null 2>&1; then
        rt+=("$OUT/rt_$o.obj")
    fi
done

names=()
for a in "$@"; do names+=("${a%.c}"); done
if [ ${#names[@]} -eq 0 ]; then
    for f in "$SRC"/*.c; do
        b=$(basename "$f" .c)
        case "$b" in common|abi_helper) continue ;; esac
        names+=("$b")
    done
fi

pass=0 fail=0 skip=0
for t in "${names[@]}"; do
    if grep -q '#include <pthread.h>' "$SRC/$t.c"; then
        echo "[$t] skipped (pthreads)"; skip=$((skip + 1)); continue
    fi
    case "$t" in
        libc) echo "[$t] skipped (needs Windows C library headers)"; skip=$((skip + 1)); continue ;;
        c23_library|complex_library) echo "[$t] skipped (run by c23_check.sh)"; skip=$((skip + 1)); continue ;;
        longdouble|vector_16) echo "[$t] skipped (long double is double)"; skip=$((skip + 1)); continue ;;
        bitfield_page_end|memory_operands) echo "[$t] skipped (needs mmap)"; skip=$((skip + 1)); continue ;;
        vector_typedef) echo "[$t] skipped (needs <link.h>)"; skip=$((skip + 1)); continue ;;
    esac
    case "$t" in c23_*) std=-std=gnu23 ;; *) std= ;; esac
    for opt in O0 O2; do
        b="$OUT/$t.$opt"
        if ! "$ANDOC" --target=x86_64-windows-posix $std -"$opt" -c "$SRC/$t.c" -o "$b.o" > "$b.log" 2>&1 ||
           ! python3 "$ROOT/tests/win/elf2coff.py" "$b.o" "$b.obj" >> "$b.log" 2>&1 ||
           ! "$CC" -o "$b.exe" "$b.obj" "$OUT/common.obj" "$OUT/abi_helper.obj" "${rt[@]}" >> "$b.log" 2>&1; then
            echo "[$t -$opt] BUILD FAILED:"; tail -5 "$b.log"; fail=$((fail + 1)); continue
        fi
        timeout 60 "$WINE" "$b.exe" > "$b.out" 2>&1
        st=$?
        if [ $st -eq 0 ] && [ "$(tail -1 "$b.out" | tr -d '\r')" = OK ]; then
            pass=$((pass + 1))
        else
            echo "[$t -$opt] FAILED (exit $st):"; tail -5 "$b.out"; fail=$((fail + 1))
        fi
    done
done
echo "c_tests: $pass passed, $fail failed, $skip skipped"
[ $fail -eq 0 ]
