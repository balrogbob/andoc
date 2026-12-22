#!/usr/bin/env bash
# Microsoft x64 calling convention test (andoc --target=x86_64-windows against
# mingw-w64 gcc), run under Wine.
#
#   tests/win/abi_check.sh [CASE...]
#
# Each case is tests/win/abi/<name>.c, built in two halves from one source:
# the caller half (with main) and the callee half (-DABI_CALLEE, no main).
# Each half is built by andoc (at -O0 and at -O2) and by mingw gcc; every
# pairing is linked by mingw gcc and run under Wine, and its output must equal
# the all-gcc build's. A file tests/win/abi/<name>.S, when present, is
# assembled by mingw gcc and linked into every pairing (register sentinels).
#
# Until andoc has a PE linker, andoc's ELF objects are converted to COFF by
# tests/win/elf2coff.py and linked by mingw gcc.
#
# A case whose first line is "// andoc-only" is not compared with gcc: its
# halves are built by andoc only (both opt levels, all pairings), and the
# reference is the same source built by gcc with -DREF_GCC (a case uses it to
# replace what gcc does differently, such as long double, which is double on
# Windows but x87 in mingw gcc).
#
# A line "// expect-asm: FUNC REGEX" in a case checks the disassembly
# (objdump) of FUNC in andoc's callee objects at both levels for an
# instruction matching REGEX (used for stack probes, which Wine does not need,
# so a missing probe would not crash there).
#
# Prints "abi_check: OK" when every case passes.
# Environment: ANDOC (default <repo>/andoc), MINGW_CC (x86_64-w64-mingw32-gcc),
#   OUT_BASE (default <repo>/tests/out/win/abi).
set -u

ROOT=$(cd "$(dirname "$0")/../.." && pwd)
SRC="$ROOT/tests/win/abi"
OUT="${OUT_BASE:-$ROOT/tests/out/win/abi}"
ANDOC=${ANDOC:-$ROOT/andoc}
CC=${MINGW_CC:-x86_64-w64-mingw32-gcc}
WINE="$ROOT/tests/win/wine.sh"
export ANDOC_RESOURCE_DIR=${ANDOC_RESOURCE_DIR:-$ROOT}

names=()
for a in "$@"; do names+=("${a%.c}"); done
if [ ${#names[@]} -eq 0 ]; then
    for f in "$SRC"/*.c; do names+=("$(basename "$f" .c)"); done
fi
command -v "$CC" > /dev/null || { echo "abi_check: $CC not found" >&2; exit 2; }
mkdir -p "$OUT"

fail=0
total=0

# andoc_obj SRC OUT.obj OPT DEFS...: andoc ELF object -> PE/COFF object.
andoc_obj() {
    local src=$1 obj=$2 opt=$3
    shift 3
    "$ANDOC" --target=x86_64-windows -c "$opt" "$@" "$src" -o "$obj.o" > "$obj.log" 2>&1 &&
        python3 "$ROOT/tests/win/elf2coff.py" "$obj.o" "$obj" >> "$obj.log" 2>&1
}

# andoc's _BitInt code may call its runtime library.
rt=()
for o in bitint bitint_fp; do
    if python3 "$ROOT/tests/win/elf2coff.py" "$ROOT/lib/x86_64-windows/rt-obj/$o.o" "$OUT/rt_$o.obj" \
            > /dev/null 2>&1; then
        rt+=("$OUT/rt_$o.obj")
    fi
done

for name in "${names[@]}"; do
    src="$SRC/$name.c"
    [ -f "$src" ] || { echo "[$name] no such case"; fail=$((fail + 1)); continue; }
    total=$((total + 1))
    base="$OUT/$name"
    only_andoc=0
    head -1 "$src" | grep -q '^// andoc-only' && only_andoc=1
    extra=()
    if [ -f "$SRC/$name.S" ]; then
        if ! "$CC" -c "$SRC/$name.S" -o "$base.S.obj" > "$base.S.log" 2>&1; then
            echo "[$name] assembling $name.S FAILED:"; head -c 800 "$base.S.log"
            fail=$((fail + 1)); continue
        fi
        extra=("$base.S.obj")
    fi

    ok=1
    whos=()
    for half in caller callee; do
        defs=()
        [ $half = callee ] && defs=(-DABI_CALLEE)
        for opt in O0 O2; do
            if ! andoc_obj "$src" "$base.andoc$opt.$half.obj" "-$opt" "${defs[@]}"; then
                echo "[$name] andoc -$opt $half build FAILED:"; head -c 1200 "$base.andoc$opt.$half.obj.log"
                ok=0
            fi
        done
        gdefs=("${defs[@]}")
        [ $only_andoc = 1 ] && gdefs+=(-DREF_GCC)
        if ! "$CC" -std=gnu11 -w -O1 "${gdefs[@]}" -c "$src" -o "$base.gcc.$half.obj" \
                > "$base.gcc.$half.log" 2>&1; then
            echo "[$name] gcc $half build FAILED:"; head -c 800 "$base.gcc.$half.log"
            ok=0
        fi
    done
    [ $ok = 1 ] || { fail=$((fail + 1)); continue; }

    while read -r fn re; do
        for opt in O0 O2; do
            if ! x86_64-w64-mingw32-objdump -d "$base.andoc$opt.callee.obj" |
                    awk -v f="<$fn>:" '$2 == f { on = 1; next } on && /^$/ { exit } on' |
                    grep -Eq -- "$re"; then
                echo "[$name] andoc -$opt: $fn has no instruction matching /$re/"
                ok=0
            fi
        done
    done < <(sed -n 's%^// expect-asm: *%%p' "$src")
    [ $ok = 1 ] || { fail=$((fail + 1)); continue; }

    ref="$base.ref.exe"
    if ! "$CC" -o "$ref" "$base.gcc.caller.obj" "$base.gcc.callee.obj" "${extra[@]}" \
            > "$base.ref.link.log" 2>&1; then
        echo "[$name] reference link FAILED:"; head -c 800 "$base.ref.link.log"
        fail=$((fail + 1)); continue
    fi
    timeout 60 "$WINE" "$ref" > "$base.ref.out" 2>&1; echo "exit $?" >> "$base.ref.out"
    if ! grep -q '^exit 0$' "$base.ref.out"; then
        echo "[$name] reference exited non-zero:"; tail -3 "$base.ref.out"
        fail=$((fail + 1)); continue
    fi

    if [ $only_andoc = 1 ]; then
        pairs="andocO0:andocO0 andocO2:andocO2 andocO0:andocO2 andocO2:andocO0"
    else
        pairs="andocO0:andocO0 andocO2:andocO2 andocO0:gcc gcc:andocO0 andocO2:gcc gcc:andocO2"
    fi
    for pair in $pairs; do
        cw=${pair%%:*}
        ew=${pair##*:}
        exe="$base.$cw-$ew.exe"
        out="$base.$cw-$ew.out"
        if ! "$CC" -o "$exe" "$base.$cw.caller.obj" "$base.$ew.callee.obj" "${extra[@]}" "${rt[@]}" \
                > "$base.$cw-$ew.link.log" 2>&1; then
            echo "[$name] caller=$cw callee=$ew LINK FAILED:"; head -c 800 "$base.$cw-$ew.link.log"
            ok=0; continue
        fi
        timeout 60 "$WINE" "$exe" > "$out" 2>&1; echo "exit $?" >> "$out"
        if ! cmp -s "$base.ref.out" "$out"; then
            echo "[$name] caller=$cw callee=$ew MISMATCH vs reference:"
            diff "$base.ref.out" "$out" | head -20
            ok=0
        fi
    done
    if [ $ok = 1 ]; then
        echo "[$name] OK ($(($(wc -l < "$base.ref.out") - 1)) lines)"
    else
        fail=$((fail + 1))
    fi
done

# The runtime's 128-bit helpers (runtime/int128.c, compiled by andoc into
# lib/x86_64-windows/libandoc_rt.a) must follow libgcc's Win64 convention:
# tests/c/int128.c built by andoc's own toolchain, and by gcc calling
# andoc's helpers in place of libgcc's.
RT_OBJ="$ROOT/lib/x86_64-windows/rt-obj/int128.o"
if [ $# -eq 0 ] && [ -f "$RT_OBJ" ]; then
    total=$((total + 1)); ok=1
    T="$ROOT/tests/c"
    base="$OUT/rt_int128"
    for opt in -O0 -O2; do
        if ! "$ANDOC" --target=x86_64-windows "$opt" -I"$T" "$T/int128.c" "$T/common.c" \
                "$T/abi_helper.c" -o "$base$opt.exe" > "$base$opt.log" 2>&1; then
            echo "[rt_int128] andoc $opt BUILD FAILED:"; head -c 800 "$base$opt.log"; ok=0; continue
        fi
        r=$(timeout 60 "$WINE" "$base$opt.exe" 2>&1 | tr -d '\r')
        [ "$r" = OK ] || { echo "[rt_int128] andoc $opt: $r"; ok=0; }
    done
    if python3 "$ROOT/tests/win/elf2coff.py" "$RT_OBJ" "$base.rt.obj" > "$base.gcc.log" 2>&1 &&
       "$CC" -w -O1 -I"$T" "$T/int128.c" "$T/common.c" "$T/abi_helper.c" "$base.rt.obj" \
            -o "$base.gcc.exe" >> "$base.gcc.log" 2>&1; then
        r=$(timeout 60 "$WINE" "$base.gcc.exe" 2>&1 | tr -d '\r')
        [ "$r" = OK ] || { echo "[rt_int128] gcc with andoc helpers: $r"; ok=0; }
    else
        echo "[rt_int128] gcc BUILD FAILED:"; head -c 800 "$base.gcc.log"; ok=0
    fi
    if [ $ok = 1 ]; then echo "[rt_int128] OK"; else fail=$((fail + 1)); fi
fi

echo "abi_check: $((total - fail))/$total cases passed"
if [ $fail -eq 0 ]; then
    echo "abi_check: OK"
    exit 0
fi
exit 1
