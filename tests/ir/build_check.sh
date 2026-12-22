#!/usr/bin/env bash
# Smoke test for the IR builder (src/ir_build.c).
#
#   tests/ir/build_check.sh [--verbose]
#
# Compiles every tests/c/*.c at -O2 with -fdump-ir, for the default target and
# for aarch64, and fails if the compiler crashes or reports an invalid IR.
# Prints how many functions were built through the IR and why the others fell
# back to the direct backend.
#
# Environment: ANDOC overrides the compiler binary (default: <repo>/andoc).
set -u

ROOT=$(cd "$(dirname "$0")/../.." && pwd)
ANDOC=${ANDOC:-$ROOT/andoc}
export ANDOC_RESOURCE_DIR=${ANDOC_RESOURCE_DIR:-$ROOT}
verbose=0
[ "${1:-}" = "--verbose" ] && verbose=1

if [ ! -x "$ANDOC" ]; then
    echo "error: andoc binary not found at $ANDOC (run make first)" >&2
    exit 2
fi

out=$(mktemp -d "${TMPDIR:-/tmp}/ir-build-check.XXXXXX")
trap 'rm -rf "$out"' EXIT

fail=0
for tgt in "" "--target=aarch64-linux-gnu"; do
    tag=${tgt:+aarch64}
    tag=${tag:-x86_64}
    for src in "$ROOT"/tests/c/*.c; do
        name=$(basename "$src" .c)
        err="$out/$name.$tag.err"
        case $name in c23_*) std=-std=gnu23 ;; *) std= ;; esac
        "$ANDOC" -O2 $tgt $std -fdump-ir -c "$src" -o "$out/$name.$tag.o" 2> "$err"
        rc=$?
        if [ $rc -ne 0 ]; then
            echo "FAIL $tag $name: exit status $rc"
            [ $verbose -eq 1 ] && tail -5 "$err"
            fail=1
        fi
        if grep -q "IR verification failed" "$err"; then
            echo "FAIL $tag $name: invalid IR"
            grep "IR verification failed" "$err" | head -3
            fail=1
        fi
    done
done

cat "$out"/*.err > "$out/all.txt"
built=$(grep -c '^function ' "$out/all.txt")
fallback=$(grep -c 'direct backend (' "$out/all.txt")
echo "functions built through the IR: $built"
echo "functions on the direct backend: $fallback"
if [ "$fallback" -gt 0 ]; then
    echo "fallback reasons:"
    sed -n 's/.*direct backend (\(.*\))$/  \1/p' "$out/all.txt" | sort | uniq -c | sort -rn
fi
if [ $verbose -eq 1 ]; then
    grep 'direct backend (' "$out/all.txt" | sed 's/^; //'
fi

if [ $fail -eq 0 ]; then
    echo "build_check: OK"
else
    echo "build_check: FAILED"
fi
exit $fail
