#!/usr/bin/env bash
# Windows x64 unwind tables (.pdata/.xdata) emitted by andoc, at -O0 and -O2.
#
#   tests/win/unwind_check.sh
#
#  1. tests/win/unwind/walk.c, built and linked by andoc alone: walks its own
#     stack with RtlVirtualUnwind and RtlCaptureStackBackTrace from a deep
#     andoc chain, and longjmps with msvcrt's _setjmp(buf, frame) through andoc
#     frames (also run natively on Windows by tests/win/native_check.sh).
#  2. C++ exceptions: tests/win/unwind/cxx_main.cpp (mingw-w64 g++, SEH)
#     throws through the andoc functions of tests/win/unwind/cxx_andoc.c and
#     checks every callee-saved register after the catch. andoc's objects are
#     converted to COFF by tests/win/elf2coff.py (R_X86_64_32 in .pdata and
#     .xdata becomes IMAGE_REL_AMD64_ADDR32NB) and linked by g++.
#  3. Structure: tests/win/unwind/check_unwind.py compares the unwind codes
#     that `objdump -p` decodes with the prologue and epilogue instructions of
#     every function in andoc-linked images (walk.c, the C runtime tests,
#     tests/c), and checks that every function of andoc's objects without an
#     entry is a true leaf.
#
# Prints "unwind_check: OK" when everything passes. Programs run under Wine
# (tests/win/wine.sh) unless RUN is set. Environment: ANDOC, MINGW_CXX
# (x86_64-w64-mingw32-g++), OBJDUMP (x86_64-w64-mingw32-objdump).
set -u
ROOT=$(cd "$(dirname "$0")/../.." && pwd)
ANDOC=${ANDOC:-$ROOT/andoc}
CXX=${MINGW_CXX:-x86_64-w64-mingw32-g++}
OBJDUMP=${OBJDUMP:-x86_64-w64-mingw32-objdump}
RUN=${RUN-sh $ROOT/tests/win/wine.sh}
SRC="$ROOT/tests/win/unwind"
OUT="$ROOT/tests/out/win/unwind"
export ANDOC_RESOURCE_DIR=${ANDOC_RESOURCE_DIR:-$ROOT}
mkdir -p "$OUT/c"
fail=0
images=()

run_expect() {   # run_expect NAME EXE EXPECTED-LINE
    local out
    out=$($RUN "$2" 2>&1 | tr -d '\r')
    local st=$?
    if [ $st -ne 0 ] || [ "$(printf '%s\n' "$out" | tail -1)" != "$3" ]; then
        echo "unwind_check: $1: FAILED (status $st)"; printf '%s\n' "$out" | head -20; fail=1
    else
        echo "unwind_check: $1 ok"
    fi
}

for opt in -O0 -O2; do
    # 1. andoc-only stack walk and msvcrt longjmp
    exe="$OUT/walk$opt.exe"
    if "$ANDOC" --target=x86_64-windows $opt "$SRC/walk.c" -o "$exe" 2> "$OUT/walk$opt.log"; then
        run_expect "walk $opt" "$exe" "walk: OK"
        images+=("$exe")
    else
        echo "unwind_check: walk $opt: build failed"; cat "$OUT/walk$opt.log"; fail=1
    fi

    # 2. C++ exceptions through andoc frames
    if ! command -v "$CXX" > /dev/null 2>&1; then
        echo "unwind_check: $CXX not found (install g++-mingw-w64-x86-64)"; fail=1
    elif "$CXX" -O2 -c "$SRC/cxx_main.cpp" -o "$OUT/cxx_main.o" 2> "$OUT/cxx$opt.log" &&
         "$ANDOC" --target=x86_64-windows $opt -c "$SRC/cxx_andoc.c" -o "$OUT/cxx_andoc$opt.o" 2>> "$OUT/cxx$opt.log" &&
         python3 "$ROOT/tests/win/elf2coff.py" "$OUT/cxx_andoc$opt.o" "$OUT/cxx_andoc$opt.obj" 2>> "$OUT/cxx$opt.log" &&
         "$CXX" -static "$OUT/cxx_main.o" "$OUT/cxx_andoc$opt.obj" -o "$OUT/cxx$opt.exe" 2>> "$OUT/cxx$opt.log"; then
        run_expect "c++ exceptions $opt" "$OUT/cxx$opt.exe" "cxx: OK"
    else
        echo "unwind_check: c++ exceptions $opt: build failed"; cat "$OUT/cxx$opt.log"; fail=1
    fi
done

# 3. Structure. Images: walk.c, the C runtime tests, tests/c (with its
# support files; tests that do not build for Windows are skipped). Objects:
# the same tests/c objects at -O0, -O1 and -O2, and the runtime archive's.
objs=()
for opt in -O0 -O1 -O2; do
    for t in t_stdio t_libc t_tls; do
        exe="$OUT/c/$t$opt.exe"
        "$ANDOC" --target=x86_64-windows $opt "$ROOT/tests/win/crt/$t.c" "$ROOT/tests/win/crt/ctors.c" \
            -o "$exe" 2> /dev/null && images+=("$exe")
    done
    for s in common abi_helper; do
        "$ANDOC" --target=x86_64-windows $opt -c "$ROOT/tests/c/$s.c" -o "$OUT/c/$s$opt.o" 2> /dev/null
    done
    for f in "$ROOT"/tests/c/*.c; do
        b=$(basename "$f" .c)
        case $b in common|abi_helper) continue ;; esac
        o="$OUT/c/$b$opt.o"
        case $b in c23_*) std=-std=gnu23 ;; *) std= ;; esac
        "$ANDOC" --target=x86_64-windows $opt $std -c "$f" -o "$o" 2> /dev/null || continue
        objs+=("$o")
        "$ANDOC" --target=x86_64-windows "$o" "$OUT/c/common$opt.o" "$OUT/c/abi_helper$opt.o" \
            -o "$OUT/c/$b$opt.exe" 2> /dev/null && images+=("$OUT/c/$b$opt.exe")
    done
done
objs+=("$ROOT"/lib/x86_64-windows/rt-obj/*.o)
if [ ${#objs[@]} -lt 40 ] || [ ${#images[@]} -lt 40 ]; then
    echo "unwind_check: too few objects (${#objs[@]}) or images (${#images[@]}) built"; fail=1
fi
if python3 "$SRC/check_unwind.py" --objdump "$OBJDUMP" "${images[@]}" --obj "${objs[@]}" > "$OUT/structure.log" 2>&1; then
    echo "unwind_check: structure ok ($(tail -1 "$OUT/structure.log" | sed 's/check_unwind: //'))"
else
    echo "unwind_check: structure FAILED"; head -30 "$OUT/structure.log"; fail=1
fi

[ $fail -eq 0 ] && echo "unwind_check: OK"
exit $fail
