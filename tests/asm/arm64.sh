#!/bin/sh
# Tests of the assembler for aarch64. Usage: tests/asm/arm64.sh [andoc]
#
# Expected bytes are checked in, so that no other assembler is needed. Where
# aarch64-linux-gnu-as is there, it confirms them; where qemu-aarch64 and the
# cross compiler's C library are there, a program runs as well.
set -u
ROOT=$(cd "$(dirname "$0")/../.." && pwd)
ANDOC=${1:-$ROOT/andoc}
ANDOC_RESOURCE_DIR=${ANDOC_RESOURCE_DIR:-$ROOT}
export ANDOC_RESOURCE_DIR
HERE=$ROOT/tests/asm
DIR=$(mktemp -d "${TMPDIR:-/tmp}/andoc-asm-arm64-XXXXXX") || exit 1
trap 'rm -rf "$DIR"' EXIT
fail=0
check() { # check NAME COMMAND...
  name=$1
  shift
  if "$@" >"$DIR/log" 2>&1; then
    echo "ok: $name"
  else
    echo "FAIL: $name"
    head -40 "$DIR/log"
    fail=1
  fi
}
have() { command -v "$1" >/dev/null 2>&1; }

(cd "$ROOT" && make libandoc.a) >"$DIR/log" 2>&1 || { cat "$DIR/log"; exit 1; }
${CC:-cc} -std=c11 -I"$ROOT/src" -o "$DIR/t" "$HERE/arm64_test.c" "$ROOT/libandoc.a" -lm || exit 1

check "instructions" "$DIR/t" insns "$HERE/arm64_insns.txt"
check "messages" "$DIR/t" errors "$HERE/arm64_errors.txt"
check "data: assemble" "$ANDOC" --target=aarch64-linux-gnu -c "$HERE/arm64_data.s" -o "$DIR/data.o"
"$DIR/t" dump "$DIR/data.o" >"$DIR/data.txt"
check "data" diff "$HERE/arm64_data.expect" "$DIR/data.txt"

AS=aarch64-linux-gnu-as
if have $AS && have aarch64-linux-gnu-objcopy; then
  # Extensions that this version of as does not know are left out.
  march=armv8-a
  for x in crc crypto fp16 lse rdma dotprod sha3 sm4 fp16fml rcpc rcpc2 rcpc3 jscvt compnum flagm pauth memtag \
    rng ssbs sb predres predres2 profile bf16 i8mm ls64 mops cssc tme lse128 xs wfxt gcs the ras ite chk sve sve2 sme d128; do
    if echo nop | $AS -march=$march+$x -o "$DIR/x.o" - 2>/dev/null; then march=$march+$x; fi
  done
  for v in armv8.9-a armv9.4-a; do
    if echo nop | $AS -march=$v+${march#*+} -o "$DIR/x.o" - 2>/dev/null; then march=$v+${march#*+}; fi
  done
  cut -c10- "$HERE/arm64_insns.txt" >"$DIR/insns.s"
  $AS -W -march=$march -o "$DIR/gas.o" "$DIR/insns.s" 2>"$DIR/err"
  if [ -s "$DIR/err" ]; then
    # An older as: only the lines that it accepts are compared.
    sed -n 's/^[^:]*:\([0-9]*\): Error.*/\1d/p' "$DIR/err" >"$DIR/del"
    sed -f "$DIR/del" "$HERE/arm64_insns.txt" >"$DIR/insns.txt"
    echo "note: $(wc -l <"$DIR/del") instructions are unknown to $AS"
    cut -c10- "$DIR/insns.txt" >"$DIR/insns.s"
    $AS -W -march=$march -o "$DIR/gas.o" "$DIR/insns.s"
  else
    cp "$HERE/arm64_insns.txt" "$DIR/insns.txt"
  fi
  aarch64-linux-gnu-objcopy -O binary -j .text "$DIR/gas.o" "$DIR/gas.bin"
  od -An -v -tx1 -w4 "$DIR/gas.bin" | sed 's/ \(..\) \(..\) \(..\) \(..\)/\4\3\2\1/' >"$DIR/gas.hex"
  cut -c1-8 "$DIR/insns.txt" >"$DIR/our.hex"
  check "instructions as $AS" diff "$DIR/our.hex" "$DIR/gas.hex"
  $AS -o "$DIR/gas.o" "$HERE/arm64_data.s" && "$DIR/t" dump "$DIR/gas.o" >"$DIR/gas.txt"
  check "data as $AS" diff "$HERE/arm64_data.expect" "$DIR/gas.txt"
else
  echo "skip: no $AS to compare with"
fi

if have qemu-aarch64 && [ -d /usr/aarch64-linux-gnu/lib ]; then
  for o in -O0 -O2; do
    check "run $o: link" "$ANDOC" --target=aarch64-linux-gnu $o "$HERE/arm64_run.c" "$HERE/arm64_run.s" -o "$DIR/run"
    check "run $o" qemu-aarch64 -L /usr/aarch64-linux-gnu "$DIR/run"
  done
  if have aarch64-linux-gnu-gcc; then
    "$ANDOC" --target=aarch64-linux-gnu -c "$HERE/arm64_run.s" -o "$DIR/run.o"
    check "run: link with gcc" aarch64-linux-gnu-gcc "$HERE/arm64_run.c" "$DIR/run.o" -o "$DIR/run"
    check "run, linked with gcc" qemu-aarch64 -L /usr/aarch64-linux-gnu "$DIR/run"
  fi
else
  echo "skip: nothing to run aarch64 programs with"
fi
exit $fail
