#!/usr/bin/env bash
# Differential test for the IR inliner and tail-recursion pass (src/ir_inline.c).
#
#   tests/ir/inline_check.sh [--arch x86_64|aarch64|all]
#
# Compiles every tests/ir/inline/*.c with andoc at -O0 (the reference: no
# IR module passes) and at -O2 (inlining, tail recursion and the optimizer),
# for x86_64 and aarch64 (run under qemu-aarch64), and fails if any output
# differs. The gcc output of each program is also compared with the -O0 one
# when gcc is available, so a wrong reference is caught too.
#
# Environment: ANDOC overrides the compiler binary (default: <repo>/andoc).
set -u

ROOT=$(cd "$(dirname "$0")/../.." && pwd)
ANDOC=${ANDOC:-$ROOT/andoc}
export ANDOC_RESOURCE_DIR=${ANDOC_RESOURCE_DIR:-$ROOT}
arch=all
[ "${1:-}" = "--arch" ] && arch=${2:-all}

if [ ! -x "$ANDOC" ]; then
    echo "error: andoc binary not found at $ANDOC (run make first)" >&2
    exit 2
fi

dir=$(mktemp -d "${TMPDIR:-/tmp}/ir-inline-check.XXXXXX")
trap 'rm -rf "$dir"' EXIT

fail=0
progs=$(ls "$ROOT"/tests/ir/inline/*.c)

run_arch() {
    local tag=$1 tgt=$2 cc=$3 run=$4
    for src in $progs; do
        local p
        p=$(basename "$src" .c)
        for o in 0 2; do
            local obj="$dir/$p.$tag.O$o.o" exe="$dir/$p.$tag.O$o" out="$dir/$p.$tag.O$o.out"
            if ! "$ANDOC" $tgt -O$o -c -o "$obj" "$src" 2> "$dir/err"; then
                echo "FAIL $tag $p: andoc -O$o failed"; cat "$dir/err"; fail=1; continue 2
            fi
            if ! $cc -o "$exe" "$obj" -lm 2> "$dir/err"; then
                echo "FAIL $tag $p: link failed"; cat "$dir/err"; fail=1; continue 2
            fi
            timeout 60 $run "$exe" > "$out" 2>&1
        done
        if cmp -s "$dir/$p.$tag.O0.out" "$dir/$p.$tag.O2.out"; then
            echo "ok   $tag $p"
        else
            echo "FAIL $tag $p: -O2 output differs from -O0"
            diff "$dir/$p.$tag.O0.out" "$dir/$p.$tag.O2.out" | head -10
            fail=1
        fi
    done
}

if [ "$arch" = all ] || [ "$arch" = x86_64 ]; then
    run_arch x86_64 "" cc ""
    if command -v gcc >/dev/null; then
        for src in $progs; do
            p=$(basename "$src" .c)
            if gcc -O0 -o "$dir/$p.gcc" "$src" -lm 2>/dev/null &&
               "$dir/$p.gcc" > "$dir/$p.gcc.out" 2>&1 &&
               cmp -s "$dir/$p.gcc.out" "$dir/$p.x86_64.O0.out"; then
                :
            else
                echo "FAIL gcc-reference $p: gcc output differs from andoc -O0"
                fail=1
            fi
        done
    fi
fi
if [ "$arch" = all ] || [ "$arch" = aarch64 ]; then
    if command -v aarch64-linux-gnu-gcc >/dev/null && command -v qemu-aarch64 >/dev/null; then
        run_arch aarch64 "--target=aarch64-linux-gnu" aarch64-linux-gnu-gcc "qemu-aarch64 -L /usr/aarch64-linux-gnu"
    else
        echo "skip aarch64: aarch64-linux-gnu-gcc or qemu-aarch64 not installed"
    fi
fi

# Attributes: f1, f2 and f4 stay calls (noinline / noipa); big is always inlined.
tmpo=${TMPDIR:-/tmp}/andoc_inline_attrs.$$.o
if "$ANDOC" -O2 -x c -c "$ROOT/tests/ir/inline/attrs.c.in" -o "$tmpo" 2>/dev/null; then
    calls=$(objdump -dr "$tmpo" | grep -cE 'R_X86_64_PLT32[[:space:]]+(f1|f2|f4|big)')
    bigcalls=$(objdump -dr "$tmpo" | grep -cE 'R_X86_64_PLT32[[:space:]]+big')
    nb=$(objdump -t "$tmpo" | grep -c ' big$')
    if [ "$calls" -eq 3 ] && [ "$bigcalls" -eq 0 ]; then
        echo "ok   attrs (noinline calls kept, always_inline inlined)"
    else
        echo "FAIL attrs: expected 3 calls to f1/f2/f4 and none to big, got $calls/$bigcalls (big symbols: $nb)"
        fail=1
    fi
else
    echo "FAIL attrs: compile failed"; fail=1
fi
rm -f "$tmpo"

if [ $fail -eq 0 ]; then
    echo "inline_check: all passed"
else
    echo "inline_check: FAILURES"
fi
exit $fail
