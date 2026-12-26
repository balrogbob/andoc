#!/usr/bin/env bash
# Cross-compiler calling convention test.
#
#   tests/abi/run.sh [--arch aarch64|x86_64|all] [CASE...]
#
# Each case is tests/abi/cases/<name>.c. It is built in two halves from the
# same source: the caller half (with main) and the callee half (compiled with
# -DABI_CALLEE, no main). Each half is built by andoc and by the host gcc, and
# every pairing (caller compiler, callee compiler) is linked and run. The
# output of every pairing must equal the output of the all-gcc build; the exit
# status must be 0 for all of them.
#
# A case whose first line is "// arch: aarch64" runs only for that arch.
# A line "// requires: _BitInt" builds the gcc halves with the first of gcc and
# gcc-14 that has the type, and skips the case if neither has it.
# A line "// gcc-opt: -O2" builds the gcc halves with that option, not -O0,
# "// opt: -O2" all halves. "// flags: -mavx" is for all halves too, and a case
# with "// cpu: avx" is skipped if the processor has not that feature.
#
# aarch64: andoc --target=aarch64-linux-gnu, gcc is aarch64-linux-gnu-gcc, and
# binaries run under qemu-aarch64. x86_64: andoc --target=x86_64-linux-gnu,
# gcc is cc, and binaries run natively (only on an x86_64 host).
#
# Environment: ANDOC overrides the compiler (default <repo>/andoc);
#   AARCH64_CC (default aarch64-linux-gnu-gcc); X86_CC (default cc);
#   OUT_BASE sets the output directory (default <repo>/tests/out/abi).
set -u

ROOT=$(cd "$(dirname "$0")/../.." && pwd)
SRC="$ROOT/tests/abi"
OUT_BASE="${OUT_BASE:-$ROOT/tests/out/abi}"
ANDOC=${ANDOC:-$ROOT/andoc}
AARCH64_CC=${AARCH64_CC:-aarch64-linux-gnu-gcc}
X86_CC=${X86_CC:-cc}
export ANDOC_RESOURCE_DIR=${ANDOC_RESOURCE_DIR:-$ROOT}

arch_req=all
names=()
while [ $# -gt 0 ]; do
    case "$1" in
        --arch) arch_req=${2:?--arch needs a value}; shift 2 ;;
        --arch=*) arch_req=${1#--arch=}; shift ;;
        -h|--help) sed -n '2,20p' "$0" | sed 's/^# \{0,1\}//'; exit 0 ;;
        --*) echo "unknown option: $1" >&2; exit 2 ;;
        *) names+=("${1%.c}"); shift ;;
    esac
done

if [ ${#names[@]} -eq 0 ]; then
    for f in "$SRC"/cases/*.c; do names+=("$(basename "$f" .c)"); done
fi

host_arch=$(uname -m)
arches=()
case "$arch_req" in
    aarch64) arches=(aarch64) ;;
    x86_64) arches=(x86_64) ;;
    all) arches=(aarch64); [ "$host_arch" = x86_64 ] && arches+=(x86_64) ;;
    *) echo "unknown arch: $arch_req" >&2; exit 2 ;;
esac

if [ ! -x "$ANDOC" ]; then
    echo "error: andoc binary not found at $ANDOC (set ANDOC=...)" >&2
    exit 2
fi

fail=0
total=0

# run_arch ARCH: builds and checks every case for one architecture.
run_arch() {
    local arch=$1 cc run=""
    local tgt="$arch-linux-gnu"
    if [ "$arch" = aarch64 ]; then
        cc=$AARCH64_CC
        if [ "$host_arch" != aarch64 ] && [ "$host_arch" != arm64 ]; then
            run="qemu-aarch64 -L /usr/aarch64-linux-gnu"
        fi
    else
        cc=$X86_CC
    fi
    local outdir="$OUT_BASE/$arch"
    mkdir -p "$outdir"
    echo "== arch $arch (gcc: $cc${run:+, run via qemu}, andoc: $tgt)"

    local name who half
    for name in "${names[@]}"; do
        local src="$SRC/cases/$name.c"
        if [ ! -f "$src" ]; then
            echo "[$arch/$name] no such case: $src"
            fail=$((fail + 1))
            continue
        fi
        # A case may restrict the architectures it applies to: "// arch: aarch64".
        local only
        only=$(sed -n 's%^// arch: *%%p' "$src" | head -1)
        if [ -n "$only" ] && [ "${only#*$arch}" = "$only" ]; then
            echo "[$arch/$name] skipped (arch: $only)"
            continue
        fi
        local cpu flags opt
        cpu=$(sed -n 's%^// cpu: *%%p' "$src" | head -1)
        if [ -n "$cpu" ] && ! grep -qw "$cpu" /proc/cpuinfo; then
            echo "[$arch/$name] skipped (the processor has no $cpu)"
            continue
        fi
        flags=$(sed -n 's%^// flags: *%%p' "$src" | head -1)
        opt=$(sed -n 's%^// opt: *%%p' "$src" | head -1)
        local gcc=$cc gcc_opt
        gcc_opt=$(sed -n 's%^// gcc-opt: *%%p' "$src" | head -1)
        gcc_opt=${gcc_opt:-${opt:--O0}}
        if grep -q '^// requires: _BitInt' "$src"; then
            gcc=
            local c
            for c in "$cc" "$([ "$arch" = aarch64 ] && echo aarch64-linux-gnu-)gcc-14"; do
                if echo '_BitInt(9) x;' | "$c" -w -x c -fsyntax-only - 2> /dev/null; then
                    gcc=$c; break
                fi
            done
            if [ -z "$gcc" ]; then
                echo "[$arch/$name] skipped (no gcc with _BitInt)"
                continue
            fi
        fi
        total=$((total + 1))
        local base="$outdir/$name"
        local build_ok=1

        # Build the four objects: {andoc,gcc} x {caller,callee}.
        for who in andoc gcc; do
            for half in caller callee; do
                local obj="$base.$who.$half.o" defs=()
                [ "$half" = callee ] && defs=(-DABI_CALLEE)
                if [ "$who" = andoc ]; then
                    "$ANDOC" --target="$tgt" -c ${opt:--O0} $flags "${defs[@]}" "$src" -o "$obj" \
                        > "$base.$who.$half.log" 2>&1 || build_ok=0
                else
                    "$gcc" -std=gnu11 -w $gcc_opt $flags "${defs[@]}" -c "$src" -o "$obj" \
                        > "$base.$who.$half.log" 2>&1 || build_ok=0
                fi
                if [ $build_ok = 0 ]; then
                    echo "[$arch/$name] $who $half build FAILED:"
                    head -c 800 "$base.$who.$half.log"
                    fail=$((fail + 1))
                    continue 3
                fi
            done
        done

        # Reference: all-gcc. Then every mixed pairing against it.
        # andoc's _BitInt code may call its runtime library.
        local rt="$ROOT/lib/$arch/libandoc_rt.a" ref="$base.ref.exe"
        [ -f "$rt" ] || rt=
        if ! "$cc" -o "$ref" "$base.gcc.caller.o" "$base.gcc.callee.o" -lm -lpthread \
                > "$base.ref.link.log" 2>&1; then
            echo "[$arch/$name] reference link FAILED:"; head -c 800 "$base.ref.link.log"
            fail=$((fail + 1)); continue
        fi
        timeout 60 $run "$ref" > "$base.ref.out" 2>&1; echo "exit $?" >> "$base.ref.out"

        local ok=1 pair caller_who callee_who
        for pair in andoc:andoc andoc:gcc gcc:andoc; do
            caller_who=${pair%%:*}
            callee_who=${pair##*:}
            local exe="$base.$caller_who-$callee_who.exe"
            local out="$base.$caller_who-$callee_who.out"
            if ! "$cc" -o "$exe" "$base.$caller_who.caller.o" "$base.$callee_who.callee.o" \
                    $rt -lm -lpthread > "$base.$caller_who-$callee_who.link.log" 2>&1; then
                echo "[$arch/$name] caller=$caller_who callee=$callee_who LINK FAILED:"
                head -c 800 "$base.$caller_who-$callee_who.link.log"
                ok=0; continue
            fi
            timeout 60 $run "$exe" > "$out" 2>&1; echo "exit $?" >> "$out"
            if ! cmp -s "$base.ref.out" "$out"; then
                echo "[$arch/$name] caller=$caller_who callee=$callee_who MISMATCH vs all-gcc:"
                diff "$base.ref.out" "$out" | head -20
                ok=0
            fi
        done

        if [ $ok = 1 ]; then
            # The all-gcc build must also be deterministic: report it passes.
            if grep -q '^exit 0$' "$base.ref.out"; then
                echo "[$arch/$name] OK ($(($(wc -l < "$base.ref.out") - 1)) lines)"
            else
                echo "[$arch/$name] reference exited non-zero:"; tail -3 "$base.ref.out"
                ok=0
            fi
        fi
        [ $ok = 1 ] || fail=$((fail + 1))
    done
}

for a in "${arches[@]}"; do
    run_arch "$a"
done

echo "abi: $((total - fail))/$total cases passed"
[ $fail -eq 0 ]
