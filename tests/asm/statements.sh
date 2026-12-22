#!/bin/sh
# asm statements in functions: errors, and what the optimizer makes of them.
# (tests/c/asm_*.c run them; run_c_tests.sh.)
#
#   tests/asm/statements.sh [number of random programs per architecture]
#
# The random programs (statements.py) are compared with the host's compilers.
# Environment: ANDOC, the compiler (default: <repo>/andoc).
set -u
ROOT=$(cd "$(dirname "$0")/../.." && pwd)
HERE=$ROOT/tests/asm
ANDOC=${ANDOC:-$ROOT/andoc}
ANDOC_RESOURCE_DIR=${ANDOC_RESOURCE_DIR:-$ROOT}
export ANDOC_RESOURCE_DIR
programs=${1:-6}
TMP=$(mktemp -d) || exit 2
trap 'rm -rf "$TMP"' EXIT
pass=0
fail=0
ok() { pass=$((pass + 1)); }
bad() { fail=$((fail + 1)); echo "FAIL $*"; }

# --- Errors: the message, at every optimization level ---
grep -v '^#' "$HERE/statement_errors.txt" > "$TMP/errors"
while IFS='|' read -r arch want body; do
  for a in x86_64 aarch64; do
    case "$arch$a" in xaarch64|ax86_64) continue ;; esac
    {
      if [ $a = x86_64 ]; then echo '#define PICK(x, a) x'; else echo '#define PICK(x, a) a'; fi
      printf 'void f(int x, int *p, double d) {\n%s\n}\n' "$body"
    } > "$TMP/e.c"
    for o in 0 2; do
      "$ANDOC" --target=$a-linux-gnu -O$o -c -o "$TMP/e.o" "$TMP/e.c" > "$TMP/e.err" 2>&1
      st=$?
      if [ $st -eq 1 ] && grep -qF -- "$want" "$TMP/e.err"; then ok
      else bad "$a -O$o: want \"$want\" for: $body"; head -3 "$TMP/e.err"; fi
    done
  done
done < "$TMP/errors"
# The long double of Android does not fit an x87 register.
echo 'long double f(long double x) { asm("fsqrt" : "+t"(x)); return x; }' > "$TMP/e.c"
for o in 0 2; do
  if "$ANDOC" --target=x86_64-linux-android30 -O$o -c -o "$TMP/e.o" "$TMP/e.c" 2> "$TMP/e.err" ||
     ! grep -qF "impossible constraint" "$TMP/e.err"; then bad "x87 register for a binary128, -O$o"; else ok; fi
done

# --- Statements of the optimizer ---
cat > "$TMP/q.c" <<'EOC'
extern int *shared;
int plain(int *p, int x) { *p = x; return *p + x; }
int barrier(int *p, int x) { *p = x; asm volatile("" : : : "memory"); return x; }
int no_barrier(int *p, int x) { *p = x; return x; }
int hide(int x) { asm("" : "+r"(x)); return x + 1; }
int no_hide(int x) { return x + 1; }
int drop(int x) { int y; asm("nop" : "=r"(y) : "0"(x)); return x; }
int no_drop(int x) { return x; }
static inline int const_only(int n) { int r = 0; asm("" : "+r"(r) : "i"(n * 2)); return r; }
int call_const(void) { return const_only(21); }
static inline int leave(void) { asm goto("" : : : : out); return 1; out: return 2; }
int use_leave(int x) { if (0) asm("" : : "i"(x)); return leave(); }
EOC
for a in x86_64 aarch64; do
  "$ANDOC" --target=$a-linux-gnu -O2 -fdump-ir -c -o "$TMP/q.o" "$TMP/q.c" > "$TMP/q.ir" 2>&1 || bad "$a: optimizer cases"
  if grep -q "direct backend" "$TMP/q.ir"; then bad "$a: not in the IR"; else ok; fi
  case $a in x86_64) dump=objdump ;; *) dump=aarch64-linux-gnu-objdump ;; esac
  command -v $dump > /dev/null 2>&1 || continue
  for f in barrier hide drop; do
    for g in $f no_$f; do
      $dump -d --no-show-raw-insn --disassemble=$g "$TMP/q.o" | sed -n "/<$g>:/,/ret/p" | sed '1d; s/^[^:]*:[[:space:]]*//' > "$TMP/$g.s"
    done
    if [ -s "$TMP/$f.s" ] && cmp -s "$TMP/$f.s" "$TMP/no_$f.s"; then ok; else bad "$a: $f costs something"; fi
  done
done

# --- Random programs ---
command -v python3 > /dev/null 2>&1 || programs=0
for a in x86_64 aarch64; do
  case $a in
    x86_64) cc=gcc; run= ;;
    *) cc=aarch64-linux-gnu-gcc; run="qemu-aarch64 -L /usr/aarch64-linux-gnu" ;;
  esac
  [ "$(uname -m)" = $a ] && run=
  command -v $cc > /dev/null 2>&1 || continue
  i=1
  while [ $i -le "$programs" ]; do
    python3 "$HERE/statements.py" $i $a > "$TMP/r.c"
    $cc -w -O1 -fwrapv -ffp-contract=off -o "$TMP/ref" "$TMP/r.c" && $run "$TMP/ref" > "$TMP/want" || bad "$a program $i: $cc"
    for o in 0 1 2; do
      "$ANDOC" --target=$a-linux-gnu -w -O$o -c -o "$TMP/r.o" "$TMP/r.c" && $cc -o "$TMP/r" "$TMP/r.o" &&
        $run "$TMP/r" > "$TMP/got"
      if cmp -s "$TMP/want" "$TMP/got"; then ok; else bad "$a program $i at -O$o"; fi
      rm -f "$TMP/got"
    done
    i=$((i + 1))
  done
done
echo "asm statements: $pass passed, $fail failed"
[ $fail -eq 0 ]
