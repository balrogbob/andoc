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
#   NO_AARCH64=1    skip the aarch64 configurations even when qemu is present
#   KEEP_WORK=1     keep the scratch directory
#   FUZZ_MODE       plain | stress | both (default both), see below
#   STRESS_CC       x86_64 reference for stress programs (default: gcc if
#                   installed, else REF_CC)
#   AARCH64_CC      aarch64 reference for stress programs (default:
#                   aarch64-linux-gnu-gcc if installed; else the x86_64
#                   reference output is used, the programs are portable)
#
# Two kinds of program are generated for every seed:
#
#   plain   tests/fuzz/gen.py: many small functions of random expressions,
#           control flow and calls.
#   stress  tests/fuzz/gen_stress.py: register allocation and frame layout.
#           Functions keep 20..40 long/int values (and a few doubles) live
#           across calls inside loops, so most vregs spill, next to local
#           arrays of a few hundred bytes up to tens of KiB, so spill slots and
#           array addresses land at large frame offsets (outside the immediate
#           load/store forms). In there: p[idx] = value / value = p[idx]
#           with the pointer, the index and the value all live, with
#           char/short/int/long/float/double elements; calls with 10..19
#           arguments, struct-by-value arguments and results, variadic calls
#           and function-pointer calls; compares against 0x80000000, INT64_MIN
#           and the addresses of globals and statics. No undefined behaviour,
#           no unspecified evaluation order (see the header of gen_stress.py).
#           It found nothing in the 4x1000 plain runs that passed while the
#           arm64 emitter clobbered x17 for a spilled store index; it finds
#           that bug within a few hundred programs.
#
# Each program is compiled with a reference compiler at -O0 (plain: clang or
# gcc, see REF_CC; stress: gcc, or aarch64-linux-gnu-gcc for the aarch64
# configurations) and with andoc -O0, -O1 and -O2 on x86_64, and andoc -O1 and
# -O2 for aarch64 run under qemu-aarch64 when available. Outputs are compared
# with the reference. A mismatch (or a compile or run failure) saves the
# program to tests/out/fuzz/ (gitignored) and prints the configuration.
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
FUZZ_MODE="${FUZZ_MODE:-both}"
STRESS_CC="${STRESS_CC:-}"
if [ -z "$STRESS_CC" ]; then
  if command -v gcc >/dev/null 2>&1; then STRESS_CC=gcc; else STRESS_CC="$REF_CC"; fi
fi
AARCH64_CC="${AARCH64_CC:-}"
if [ -z "$AARCH64_CC" ] && command -v aarch64-linux-gnu-gcc >/dev/null 2>&1; then
  AARCH64_CC=aarch64-linux-gnu-gcc
fi
CONFIGS=(x86_O0 x86_O1 x86_O2)
[ "$RUN_AARCH64" = 1 ] && CONFIGS+=(arm64_O1 arm64_O2)
for c in "${CONFIGS[@]}"; do runs[$c]=0; fails[$c]=0; done
ngen=0
ngen_stress=0
nskip=0
nmismatch=0

# run_bin BIN OUT: runs BIN (through qemu for aarch64) with a timeout.
run_bin() {
  local bin="$1" out="$2" cfg="$3"
  if [ "$cfg" = arm64_O1 ] || [ "$cfg" = arm64_O2 ]; then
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
  local bin="$WORK/bin_$cfg" got="$WORK/out_$cfg" label ref="$WORK/ref.out"
  case "$cfg" in arm64*) ref="$WORK/ref_a64.out" ;; esac
  runs[$cfg]=$((runs[$cfg] + 1))
  rm -f "$bin"
  if ! "$@" >"$WORK/cc_$cfg.log" 2>&1 || [ ! -f "$bin" ]; then
    label="compile-failed"
  else
    run_bin "$bin" "$got" "$cfg"
    local rc=$?
    if [ $rc -ne 0 ]; then
      label="run-failed(rc=$rc)"
    elif ! cmp -s "$ref" "$got"; then
      label="output-mismatch"
    else
      return 0
    fi
  fi
  fails[$cfg]=$((fails[$cfg] + 1))
  nmismatch=$((nmismatch + 1))
  mkdir -p "$OUTDIR"
  local keep="$OUTDIR/$KIND$seed-$cfg-$label.c"
  cp "$src" "$keep"
  echo "MISMATCH $KIND seed=$seed config=$cfg: $label -> $keep"
  if [ "$label" = output-mismatch ]; then
    diff "$ref" "$got" | head -4 | sed 's/^/    /'
  elif [ "$label" = compile-failed ]; then
    head -3 "$WORK/cc_$cfg.log" | sed 's/^/    /'
  fi
  return 1
}

# fuzz_one KIND GENERATOR SEED: one program of the given kind.
fuzz_one() {
  KIND="$1"
  local gen="$2" seed="$3" refcc="$REF_CC" a64cc=""
  local src="$WORK/prog.c"
  if ! "$PYTHON" "$HERE/$gen" "$seed" >"$src"; then
    echo "generator $gen failed for seed $seed" >&2
    exit 2
  fi
  [ "$KIND" = stress ] && refcc="$STRESS_CC"
  # Reference: -O0, with excess precision and FMA contraction disabled so
  # that floating-point results are the IEEE ones on every target.
  if ! "$refcc" -std=c11 -w -ffp-contract=off -O0 -o "$WORK/ref" "$src" 2>"$WORK/ref.log"; then
    echo "$KIND seed $seed: reference does not compile (generator bug)" >&2
    nskip=$((nskip + 1))
    return
  fi
  if ! run_bin "$WORK/ref" "$WORK/ref.out" ref; then
    echo "$KIND seed $seed: reference run failed (generator bug)" >&2
    nskip=$((nskip + 1))
    return
  fi
  # aarch64 reference: aarch64 gcc under qemu for stress programs when
  # available, else the x86_64 output (the programs are portable).
  cp "$WORK/ref.out" "$WORK/ref_a64.out"
  if [ "$RUN_AARCH64" = 1 ] && [ "$KIND" = stress ] && [ -n "$AARCH64_CC" ]; then
    if "$AARCH64_CC" -std=c11 -w -ffp-contract=off -O0 -o "$WORK/ref_a64" "$src" 2>"$WORK/ref.log" &&
       run_bin "$WORK/ref_a64" "$WORK/ref_a64.out" arm64_O2; then
      cmp -s "$WORK/ref.out" "$WORK/ref_a64.out" ||
        echo "$KIND seed $seed: aarch64 and x86_64 references differ (generator bug)" >&2
    else
      echo "$KIND seed $seed: aarch64 reference failed (generator bug)" >&2
      nskip=$((nskip + 1))
      return
    fi
  fi
  check x86_O0 "$seed" "$src" "$ANDOC" -O0 -o "$WORK/bin_x86_O0" "$src"
  check x86_O1 "$seed" "$src" "$ANDOC" -O1 -o "$WORK/bin_x86_O1" "$src"
  check x86_O2 "$seed" "$src" "$ANDOC" -O2 -ffp-contract=off -o "$WORK/bin_x86_O2" "$src"
  if [ "$RUN_AARCH64" = 1 ]; then
    check arm64_O1 "$seed" "$src" "$ANDOC" --target=aarch64-linux-gnu -O1 -o "$WORK/bin_arm64_O1" "$src"
    check arm64_O2 "$seed" "$src" "$ANDOC" --target=aarch64-linux-gnu -O2 -ffp-contract=off -o "$WORK/bin_arm64_O2" "$src"
  fi
}

for ((i = 0; i < COUNT; i++)); do
  seed=$((SEED + i))
  if [ "$FUZZ_MODE" != stress ]; then
    fuzz_one plain gen.py "$seed"
    ngen=$((ngen + 1))
  fi
  if [ "$FUZZ_MODE" != plain ]; then
    fuzz_one stress gen_stress.py "$seed"
    ngen_stress=$((ngen_stress + 1))
  fi
done

echo
echo "reference compiler: $REF_CC"
echo "generated: $ngen plain + $ngen_stress stress programs, seeds $SEED..$((SEED + COUNT - 1)); skipped (generator bugs): $nskip"
for c in "${CONFIGS[@]}"; do
  echo "  $c: ${runs[$c]} runs, ${fails[$c]} failures"
done
[ "$RUN_AARCH64" = 1 ] || echo "  (aarch64 configuration skipped: qemu-aarch64 or $AARCH64_SYSROOT missing)"
echo "mismatching files saved under $OUTDIR"
[ "$nmismatch" -eq 0 ]
