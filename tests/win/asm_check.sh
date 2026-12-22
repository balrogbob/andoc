#!/usr/bin/env bash
# The assembler for Windows: what mingw-w64 gcc writes with -S.
#
#   tests/win/asm_check.sh
#
#  1. tests/win/unwind/cxx_andoc.c compiled to assembly by gcc, assembled by
#     andoc: C++ exceptions pass through these functions, so that the unwind
#     tables from .seh_* and the code are right.
#  2. Programs of tests/c, compiled to assembly by gcc, assembled and linked by
#     andoc.
#
# Prints "asm_check: OK" when everything passes. Environment: ANDOC, MINGW_CC,
# MINGW_CXX, RUN.
set -u
ROOT=$(cd "$(dirname "$0")/../.." && pwd)
ANDOC=${ANDOC:-$ROOT/andoc}
CC=${MINGW_CC:-x86_64-w64-mingw32-gcc}
CXX=${MINGW_CXX:-x86_64-w64-mingw32-g++}
RUN=${RUN-sh $ROOT/tests/win/wine.sh}
OUT="$ROOT/tests/out/win/asm"
export ANDOC_RESOURCE_DIR=${ANDOC_RESOURCE_DIR:-$ROOT}
mkdir -p "$OUT"
fail=0

check() {   # check NAME EXE LAST-LINE: the program was built if the log is empty
    local out st
    if [ ! -f "$2" ]; then
        echo "asm_check: $1: build failed"; head -20 "$OUT/log"; fail=1; return
    fi
    out=$($RUN "$2" 2>&1); st=$?
    out=$(printf '%s\n' "$out" | tr -d '\r')
    if [ $st -ne 0 ] || [ "$(printf '%s\n' "$out" | tail -1)" != "$3" ]; then
        echo "asm_check: $1: FAILED (status $st)"; printf '%s\n' "$out" | tail -20; fail=1
    else
        echo "asm_check: $1 ok"
    fi
}

U="$ROOT/tests/win/unwind"
"$CXX" -O2 -c "$U/cxx_main.cpp" -o "$OUT/cxx_main.o" || exit 1
for opt in "-O0" "-O2" "-O2 -masm=intel"; do
    exe="$OUT/cxx.exe"
    rm -f "$exe"
    # The attributes that only andoc needs are nothing to gcc.
    "$CC" $opt -w -S "$U/cxx_andoc.c" -o "$OUT/cxx.s" 2> "$OUT/log" &&
        "$ANDOC" --target=x86_64-windows -c "$OUT/cxx.s" -o "$OUT/cxx.o" 2>> "$OUT/log" &&
        python3 "$ROOT/tests/win/elf2coff.py" "$OUT/cxx.o" "$OUT/cxx.obj" 2>> "$OUT/log" &&
        "$CXX" -static "$OUT/cxx_main.o" "$OUT/cxx.obj" -o "$exe" 2>> "$OUT/log"
    check "exceptions through $opt" "$exe" "cxx: OK"
done

echo 'void __main(void) {}' > "$OUT/main.c"   # gcc calls it for constructors
for t in control compare varargs inline; do
    for opt in "-O0" "-O2"; do
        exe="$OUT/$t.exe"
        rm -f "$exe"
        : > "$OUT/log"
        "$CC" $opt -w -S -I"$ROOT/tests/c" "$ROOT/tests/c/$t.c" -o "$OUT/$t.s" 2>> "$OUT/log"
        "$ANDOC" --target=x86_64-windows "$OUT/$t.s" "$OUT/main.c" "$ROOT/tests/c/common.c" -o "$exe" 2>> "$OUT/log"
        check "$t $opt" "$exe" "OK"
    done
done
[ $fail -eq 0 ] && echo "asm_check: OK"
exit $fail
