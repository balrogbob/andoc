#!/bin/bash
# Differential fuzzer for andoc's optimizing backend.
#
# Usage: tests/fuzz/run.sh [COUNT] [SEED]
#   COUNT  number of programs (default 500)
#   SEED   seed of the first program; program i uses seed SEED+i (default 1)
#
# Environment:
#   ANDOC           compiler to test (default: <repo>/andoc)
#   PYTHON          python3 interpreter (default: python3)
#   REF_CC          reference compiler (default: clang if installed, else gcc).
#                   gcc -O0 folds `0.0 - x` into `-x` (wrong for x == +0.0,
#                   the sign of zero), so clang is preferred as the reference.
#   NO_AARCH64=1    skip the aarch64 configuration even when qemu is present
#   KEEP_WORK=1     keep the scratch directory
#
# Each generated program (tests/fuzz/gen.py) is compiled with the reference
# compiler at -O0 (clang or gcc, see REF_CC) and with andoc -O0, -O1 and -O2 on x86_64, and andoc -O2 for
# aarch64 run under qemu-aarch64 when available. Outputs are compared with
# the reference. A mismatch (or a compile or run failure) saves the program
# to tests/out/fuzz/ (gitignored) and prints the configuration.
set -u

HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$HERE/../.." && pwd)"
COUNT="${1:-500}"
SEED="${2:-1}"
ANDOC="${ANDOC:-$ROOT/andoc}"
PYTHON="${PYTHON:-python3}"
OUTDIR="$ROOT/tests/out/fuzz"
AARCH64_SYSROOT=/usr/aarch64-linux-gnu
if [ -z "${REF_CC:-}" ]; then
  if command -v clang >/dev/null 2>&1; then REF_CC=clang; else REF_CC=gcc; fi
fi

if [ ! -x "$ANDOC" ]; then
  echo "error: andoc not found at $ANDOC (run make first)" >&2
  exit 2
fi

WORK="$(mktemp -d "${TMPDIR:-/tmp}/andoc-fuzz.XXXXXX")"
cleanup() {
  if [ "${KEEP_WORK:-0}" != 1 ]; then rm -rf "$WORK"; else echo "work dir kept: $WORK"; fi
}
trap cleanup EXIT

RUN_AARCH64=0
if [ "${NO_AARCH64:-0}" != 1 ] && command -v qemu-aarch64 >/dev/null 2>&1 &&
   [ -d "$AARCH64_SYSROOT" ]; then
  RUN_AARCH64=1
fi

declare -A runs fails
CONFIGS=(x86_O0 x86_O1 x86_O2)
[ "$RUN_AARCH64" = 1 ] && CONFIGS+=(arm64_O2)
for c in "${CONFIGS[@]}"; do runs[$c]=0; fails[$c]=0; done
ngen=0
nskip=0
nmismatch=0

# run_bin BIN OUT: runs BIN (through qemu for aarch64) with a timeout.
run_bin() {
  local bin="$1" out="$2" cfg="$3"
  if [ "$cfg" = arm64_O2 ]; then
    timeout 20 qemu-aarch64 -L "$AARCH64_SYSROOT" "$bin" >"$out" 2>/dev/null
  else
    timeout 20 "$bin" >"$out" 2>/dev/null
  fi
}

# check CFG CMD...: compiles with CMD (which must produce $WORK/bin_CFG) and
# compares the run output with the reference.
check() {
  local cfg="$1" seed="$2" src="$3"
  shift 3
  local bin="$WORK/bin_$cfg" got="$WORK/out_$cfg" label
  runs[$cfg]=$((runs[$cfg] + 1))
  rm -f "$bin"
  if ! "$@" >"$WORK/cc_$cfg.log" 2>&1 || [ ! -f "$bin" ]; then
    label="compile-failed"
  else
    run_bin "$bin" "$got" "$cfg"
    local rc=$?
    if [ $rc -ne 0 ]; then
      label="run-failed(rc=$rc)"
    elif ! cmp -s "$WORK/ref.out" "$got"; then
      label="output-mismatch"
    else
      return 0
    fi
  fi
  fails[$cfg]=$((fails[$cfg] + 1))
  nmismatch=$((nmismatch + 1))
  mkdir -p "$OUTDIR"
  local keep="$OUTDIR/seed$seed-$cfg-$label.c"
  cp "$src" "$keep"
  echo "MISMATCH seed=$seed config=$cfg: $label -> $keep"
  if [ "$label" = output-mismatch ]; then
    diff "$WORK/ref.out" "$got" | head -4 | sed 's/^/    /'
  elif [ "$label" = compile-failed ]; then
    head -3 "$WORK/cc_$cfg.log" | sed 's/^/    /'
  fi
  return 1
}

for ((i = 0; i < COUNT; i++)); do
  seed=$((SEED + i))
  src="$WORK/prog.c"
  if ! "$PYTHON" "$HERE/gen.py" "$seed" >"$src"; then
    echo "generator failed for seed $seed" >&2
    exit 2
  fi
  ngen=$((ngen + 1))
  # Reference: -O0, with excess precision and FMA contraction disabled so
  # that floating-point results are the IEEE ones on every target.
  if ! "$REF_CC" -std=c11 -w -ffp-contract=off -O0 -o "$WORK/ref" "$src" 2>"$WORK/ref.log"; then
    echo "seed $seed: reference does not compile (generator bug)" >&2
    nskip=$((nskip + 1))
    continue
  fi
  if ! run_bin "$WORK/ref" "$WORK/ref.out" ref; then
    echo "seed $seed: reference run failed (generator bug)" >&2
    nskip=$((nskip + 1))
    continue
  fi
  check x86_O0 "$seed" "$src" "$ANDOC" -O0 -o "$WORK/bin_x86_O0" "$src"
  check x86_O1 "$seed" "$src" "$ANDOC" -O1 -o "$WORK/bin_x86_O1" "$src"
  check x86_O2 "$seed" "$src" "$ANDOC" -O2 -o "$WORK/bin_x86_O2" "$src"
  if [ "$RUN_AARCH64" = 1 ]; then
    check arm64_O2 "$seed" "$src" "$ANDOC" --target=aarch64-linux-gnu -O2 -o "$WORK/bin_arm64_O2" "$src"
  fi
done

echo
echo "reference compiler: $REF_CC"
echo "generated: $ngen programs, seeds $SEED..$((SEED + COUNT - 1)); skipped (generator bugs): $nskip"
for c in "${CONFIGS[@]}"; do
  echo "  $c: ${runs[$c]} runs, ${fails[$c]} failures"
done
[ "$RUN_AARCH64" = 1 ] || echo "  (aarch64 configuration skipped: qemu-aarch64 or $AARCH64_SYSROOT missing)"
echo "mismatching files saved under $OUTDIR"
[ "$nmismatch" -eq 0 ]
