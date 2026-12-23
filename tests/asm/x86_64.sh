#!/bin/sh
# Tests of the assembler: what all targets share, and x86_64.
# Usage: tests/asm/x86_64.sh [andoc]
#
# Expected bytes are checked in, so that no other assembler is needed. Where GNU
# as for x86_64 is there (AS=...), it confirms them.
set -u
ROOT=$(cd "$(dirname "$0")/../.." && pwd)
ANDOC=${1:-$ROOT/andoc}
ANDOC_RESOURCE_DIR=${ANDOC_RESOURCE_DIR:-$ROOT}
export ANDOC_RESOURCE_DIR
HERE=$ROOT/tests/asm
TARGET=--target=x86_64-linux-gnu
DIR=$(mktemp -d "${TMPDIR:-/tmp}/andoc-asm-x86-XXXXXX") || exit 1
trap 'rm -rf "$DIR"' EXIT
fail=0
ok() { echo "ok: $1"; }
bad() {
  echo "FAIL: $1"
  head -20 "$2"
  fail=1
}
same() { # same NAME EXPECTED GOT
  if diff "$2" "$3" >"$DIR/diff" 2>&1; then ok "$1"; else bad "$1" "$DIR/diff"; fi
}

${CC:-cc} -o "$DIR/dump" "$HERE/x86_64_dump.c" || exit 1

gas=
if [ -z "${AS:-}" ]; then
  if [ "$(uname -m)" = x86_64 ]; then AS=as; else AS=x86_64-linux-gnu-as; fi
fi
if echo 'vaddph %zmm0, %zmm1, %zmm2' | $AS -o "$DIR/x.o" - 2>/dev/null; then
  gas=$AS
else
  echo "skip: no GNU as for x86_64 with all instructions to compare with"
fi
# How a gap of 24 bytes is filled depends on the version of as: andoc writes 11 +
# 11 + 2 bytes like 2.42, newer ones put the 2 bytes first.
old_padding=no
if [ -n "$gas" ] && printf '.rept 8\nret\n.endr\n.p2align 5\nret\n' | $gas -o "$DIR/p.o" -; then
  "$DIR/dump" "$DIR/p.o" | tr -d ' \n' | grep -q c3c366662e0f && old_padding=yes
fi

# Instructions: "BYTES<tab>TEXT", in pieces of 32 bytes.
for syntax in att intel; do
  list=$HERE/x86_64_$syntax.txt
  { echo ".${syntax}_syntax $([ $syntax = intel ] && echo noprefix)"
    awk -F '\t' '{ printf ".org %d\n%s\n", (NR - 1) * 32, $2 } END { print ".org " NR * 32 }' "$list"; } >"$DIR/i.s"
  if "$ANDOC" $TARGET -w -c "$DIR/i.s" -o "$DIR/i.o" 2>"$DIR/err"; then
    "$DIR/dump" -r 32 "$DIR/i.o" >"$DIR/hex"
    cut -f 2 "$list" | paste "$DIR/hex" - >"$DIR/got"
    same "instructions, $syntax syntax" "$list" "$DIR/got"
  else
    bad "instructions, $syntax syntax" "$DIR/err"
  fi
  if [ -n "$gas" ]; then
    # An as of another version may not know all of them.
    if $gas -W -o "$DIR/g.o" "$DIR/i.s" 2>"$DIR/err"; then
      "$DIR/dump" -r 32 "$DIR/g.o" >"$DIR/hex"
      cut -f 2 "$list" | paste "$DIR/hex" - >"$DIR/got"
      same "instructions, $syntax syntax, as $gas" "$list" "$DIR/got"
    else
      echo "skip: $gas does not know $(grep -c Error "$DIR/err") of the instructions"
    fi
  fi
done

# Whole objects
for t in core symbols operands jumps; do
  if "$ANDOC" $TARGET -w -c "$HERE/x86_64_$t.s" -o "$DIR/o.o" 2>"$DIR/err"; then
    "$DIR/dump" "$DIR/o.o" >"$DIR/got"
    same "object $t" "$HERE/x86_64_$t.expect" "$DIR/got"
  else
    bad "object $t" "$DIR/err"
  fi
  if [ -n "$gas" ] && $gas -W -o "$DIR/g.o" "$HERE/x86_64_$t.s"; then
    "$DIR/dump" "$DIR/g.o" >"$DIR/got"
    if [ $t = jumps ] && [ $old_padding = no ]; then
      echo "skip: object $t, as $gas: this version pads code with other instructions"
    else
      same "object $t, as $gas" "$HERE/x86_64_$t.expect" "$DIR/got"
    fi
  fi
done

# Messages
tab=$(printf '\t')
n=0
while IFS= read -r line; do
  case $line in '#'*) continue ;; esac
  text=${line%%"$tab"*}
  want=${line#*"$tab"}
  printf "$(printf '%s' "$text" | sed 's/%/%%/g')\n" >"$DIR/e.s"
  n=$((n + 1))
  if "$ANDOC" $TARGET -c "$DIR/e.s" -o "$DIR/e.o" 2>"$DIR/err"; then
    echo "no error for: $text" >"$DIR/log"
    bad "message $n" "$DIR/log"
  elif ! grep -qF -- "$want" "$DIR/err"; then
    { echo "in: $text"; echo "expected: $want"; cat "$DIR/err"; } >"$DIR/log"
    bad "message $n" "$DIR/log"
  fi
done <"$HERE/x86_64_errors.txt"
ok "$n messages looked at"

# A program: .S, .s, top-level asm and C together
if [ "$(uname -m)" = x86_64 ] && [ "$(uname -s)" = Linux ]; then
  for o in -O0 -O2; do
    if "$ANDOC" $o "$HERE/x86_64_run.c" "$HERE/x86_64_run.S" -o "$DIR/run" 2>"$DIR/err" && "$DIR/run" >"$DIR/err" 2>&1; then
      ok "program $o"
    else
      bad "program $o" "$DIR/err"
    fi
  done
fi
exit $fail
