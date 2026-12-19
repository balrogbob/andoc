#!/usr/bin/env bash
# Differential test of the binary128 soft-float runtime (runtime/*.c).
#
#   tests/rt/run.sh [--isolate] [OP...]
#
# 1. rt_test.c is built with the host gcc (aarch64-linux-gnu-gcc), so the
#    reference results come from libgcc's binary128 helpers.
# 2. rt_test.c is built with andoc, which links lib/aarch64/libandoc_rt.a (the
#    driver does this when ANDOC_RESOURCE_DIR points at the repo root).
# 3. --isolate also builds runtime/*.c with gcc and links that into a gcc
#    test and an andoc test, so a mismatch can be pinned on the runtime source
#    or on andoc.
# All programs run under qemu-aarch64. Each reports one hash per operation;
# when hashes differ, the per-case output (with inputs) is diffed to show the
# first mismatches. Exit status is non-zero on any mismatch or build failure.
# Then an end-to-end check builds a shared object using long double with andoc
# and compares its output with the gcc build.
#
# Environment: ANDOC overrides the compiler (default <repo>/andoc);
#   RT_CASES sets pseudo-random cases per operation (default 300000);
#   OUT_BASE overrides the output directory (default <repo>/tests/out).
set -u

ROOT=$(cd "$(dirname "$0")/../.." && pwd)
SRC="$ROOT/tests/rt"
OUT="${OUT_BASE:-$ROOT/tests/out}/rt"
ANDOC=${ANDOC:-$ROOT/andoc}
GCC=${GCC:-aarch64-linux-gnu-gcc}
SYSROOT=${SYSROOT:-/usr/aarch64-linux-gnu}
CASES=${RT_CASES:-300000}
export ANDOC_RESOURCE_DIR=${ANDOC_RESOURCE_DIR:-$ROOT}

isolate=0
ops=()
for a in "$@"; do
    case "$a" in
        --isolate) isolate=1 ;;
        -h|--help) sed -n '2,22p' "$0" | sed 's/^# \{0,1\}//'; exit 0 ;;
        *) ops+=("$a") ;;
    esac
done

if [ ! -f "$ROOT/lib/aarch64/libandoc_rt.a" ]; then
    echo "rt: lib/aarch64/libandoc_rt.a missing; run 'make rt' first" >&2
    exit 2
fi

mkdir -p "$OUT"
fail=0

build() { # build <name> <command...>
    local name=$1; shift
    if ! "$@" >"$OUT/$name.build.log" 2>&1; then
        echo "rt: build of $name failed:" >&2
        cat "$OUT/$name.build.log" >&2
        exit 2
    fi
}

run() { # run <binary> <args...>
    local bin=$1; shift
    qemu-aarch64 -L "$SYSROOT" "$bin" "$@"
}

# Reference: gcc-built test, libgcc helpers.
build ref "$GCC" -O1 -o "$OUT/ref" "$SRC/rt_test.c"
# andoc-built test linked against the andoc-built runtime archive.
build andoc "$ANDOC" --target=aarch64-linux-gnu -O1 -o "$OUT/andoc" "$SRC/rt_test.c"

variants=(andoc)
if [ "$isolate" = 1 ]; then
    build rt-gcc "$GCC" -std=c11 -O1 -Wall -c "$ROOT/runtime/softfp_tf.c" -o "$OUT/softfp_tf.gcc.o"
    build gcc-runtime "$GCC" -O1 -o "$OUT/gcc-runtime" "$SRC/rt_test.c" "$OUT/softfp_tf.gcc.o"
    build andoc-test-gcc-rt "$ANDOC" --target=aarch64-linux-gnu -O1 \
        -o "$OUT/andoc-test-gcc-rt" "$SRC/rt_test.c" "$OUT/softfp_tf.gcc.o"
    variants+=(gcc-runtime andoc-test-gcc-rt)
fi

for v in ref "${variants[@]}"; do
    if ! run "$OUT/$v" -n "$CASES" "${ops[@]}" >"$OUT/$v.sum" 2>"$OUT/$v.err"; then
        echo "rt: $v exited non-zero:" >&2
        cat "$OUT/$v.err" "$OUT/$v.sum" >&2
        fail=1
    fi
done

echo "operation    cases    result (vs libgcc reference)"
ref_ops=$(cut -d' ' -f1 "$OUT/ref.sum")
for op in $ref_ops; do
    refline=$(grep "^$op " "$OUT/ref.sum")
    status=ok
    for v in "${variants[@]}"; do
        if [ "$(grep "^$op " "$OUT/$v.sum")" != "$refline" ]; then
            status="MISMATCH($v)"
            fail=1
        fi
    done
    printf '%-12s %-8s %s\n' "$op" "$(echo "$refline" | cut -d' ' -f2)" "$status"
done

for v in "${variants[@]}"; do
    for op in $ref_ops; do
        if [ "$(grep "^$op " "$OUT/$v.sum")" != "$(grep "^$op " "$OUT/ref.sum")" ]; then
            run "$OUT/ref" -v -n "$CASES" "$op" >"$OUT/ref.$op.v"
            run "$OUT/$v" -v -n "$CASES" "$op" >"$OUT/$v.$op.v"
            echo "--- $v: first mismatches for $op"
            echo "    lines: op idx a0 a1 b0 b1 r0 r1 (< reference, > $v)"
            diff "$OUT/ref.$op.v" "$OUT/$v.$op.v" | grep '^[<>]' | head -20
            echo "    mismatching cases: $(diff "$OUT/ref.$op.v" "$OUT/$v.$op.v" | grep -c '^<')"
        fi
    done
done

if [ $fail -ne 0 ]; then
    echo "rt: FAILED"
    exit 1
fi
echo "rt: all operations match the libgcc reference"

# End-to-end: a shared object using long double, built and run with andoc.
E2E="$OUT/e2e"
mkdir -p "$E2E"
build e2e-ref-lib "$GCC" -O1 -fPIC -shared -o "$E2E/libe2e.so" "$SRC/e2e_lib.c"
build e2e-ref-main "$GCC" -O1 -o "$E2E/main_ref" "$SRC/e2e_main.c" "$E2E/libe2e.so"
mkdir -p "$E2E/andoc"
build e2e-andoc-lib "$ANDOC" --target=aarch64-linux-gnu -fPIC -shared -o "$E2E/andoc/libe2e.so" "$SRC/e2e_lib.c"
build e2e-andoc-main "$ANDOC" --target=aarch64-linux-gnu -o "$E2E/andoc/main" "$SRC/e2e_main.c" "$E2E/andoc/libe2e.so"
run "$E2E/main_ref" >"$E2E/ref.out" 2>&1
if ! qemu-aarch64 -L "$SYSROOT" -E LD_LIBRARY_PATH="$E2E/andoc" "$E2E/andoc/main" >"$E2E/andoc.out" 2>&1; then
    echo "rt: e2e program failed:"; cat "$E2E/andoc.out"; exit 1
fi
if diff "$E2E/ref.out" "$E2E/andoc.out" >/dev/null; then
    echo "rt: e2e shared object with long double matches gcc ($(wc -l <"$E2E/andoc.out") lines)"
else
    echo "rt: e2e MISMATCH:"; diff "$E2E/ref.out" "$E2E/andoc.out"; exit 1
fi
