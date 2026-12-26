#!/usr/bin/env bash
# Atomic operations and thread-local variables in the IR (src/ir.h, IR_ALOAD..).
#
#   tests/ir/atomic_check.sh
#
# 1. Functions that use them are built in the IR at -O1 and -O2, on x86_64,
#    arm64 and Windows, and those that must still fall back do.
# 2. The code has the forms that the emitters promise (x86_64: flags of the
#    locked instruction; arm64: nothing but registers between ldaxr and stlxr).
# 3. No operation is lost, repeated or moved out of a loop.
# 4. Thread-local variables of a program and of a shared library, defined in
#    either, linked by the system's linker and by andoc.
#
# Environment: ANDOC overrides the compiler binary (default: <repo>/andoc).
set -u

ROOT=$(cd "$(dirname "$0")/../.." && pwd)
ANDOC=${ANDOC:-$ROOT/andoc}
export ANDOC_RESOURCE_DIR=${ANDOC_RESOURCE_DIR:-$ROOT}
unset ANDOC_OPT_LEVEL
dir=$(mktemp -d "${TMPDIR:-/tmp}/ir-atomic-check.XXXXXX")
trap 'rm -rf "$dir"' EXIT
pass=0 fail=0
ok() { # ok name command...
  local name=$1
  shift
  if "$@"; then pass=$((pass + 1)); else echo "FAIL $name"; fail=$((fail + 1)); fi
}

# --- 1. no fallback ----------------------------------------------------------
for f in atomic_ops tls_opt; do
  for t in x86_64-linux-gnu aarch64-linux-gnu; do
    for o in 1 2; do
      timeout 60 "$ANDOC" --target=$t -O$o -fdump-ir -I"$ROOT/tests/c" -c "$ROOT/tests/c/$f.c" -o "$dir/o.o" 2>"$dir/dump"
      ok "$f $t -O$o compiles" [ -s "$dir/dump" ]
      # Reading an _Atomic object without an operation is not in the IR.
      ok "$f $t -O$o in the IR" [ "$(grep 'direct backend' "$dir/dump" | grep -vc '^; t_c11:')" = 0 ]
    done
  done
done

cat >"$dir/a.c" <<'EOF'
_Thread_local int t;
extern _Thread_local int e;
int tls(void) { return t + e; }
int *tls_addr(void) { return &t; }
int load(int *p) { return __atomic_load_n(p, 5); }
void store(int *p, int v) { __atomic_store_n(p, v, 5); }
int add(int *p) { return __atomic_fetch_add(p, 1, 5); }
int cas(int *p, int *o, int v) { return __atomic_compare_exchange_n(p, o, v, 0, 5, 5); }
void fence(void) { __atomic_thread_fence(5); }
_Atomic int a;
int plus(void) { return a += 2; }
int mul(void) { return a *= 2; }
EOF
for t in x86_64-linux-gnu aarch64-linux-gnu x86_64-w64-mingw32; do
  timeout 60 "$ANDOC" --target=$t -O1 -fdump-ir -c "$dir/a.c" -o "$dir/o.o" 2>"$dir/dump"
  ok "$t in the IR" [ "$(grep -c '^function' "$dir/dump")/$(grep -c 'direct backend' "$dir/dump")" = 9/0 ]
done
echo '_Atomic int a; int f(void) { return a; } void g(int v) { a = v; }' >"$dir/b.c"
"$ANDOC" --target=x86_64-linux-gnu -O1 -fdump-ir -c "$dir/b.c" -o "$dir/o.o" 2>"$dir/dump"
ok "plain accesses fall back" [ "$(grep -c 'direct backend (plain access to an _Atomic object)' "$dir/dump")" = 2 ]

# --- 2. the code -------------------------------------------------------------
cat >"$dir/c.c" <<'EOF'
struct R { long pad; int n; };
void inc(struct R *r) { __atomic_fetch_add(&r->n, 1, 5); }
void sub9(struct R *r, long i) { __atomic_fetch_sub(&r[i].n, 9, 5); }
void sub128(long *p) { __atomic_fetch_add(p, 128, 5); }
void or1(unsigned char *p) { __atomic_fetch_or(p, 1, 5); }
void drop(struct R *r, void (*f)(struct R *)) { if (__atomic_sub_fetch(&r->n, 1, 4) == 0) f(r); }
void drop2(struct R *r, void (*f)(struct R *)) { if (__atomic_fetch_add(&r->n, -1, 4) == 1) f(r); }
int old(int *p, int v) { return __atomic_fetch_add(p, v, 5); }
int taken(int *p) { int e = 0; return __atomic_compare_exchange_n(p, &e, 1, 0, 5, 5) ? 7 : 9; }
int guard(char *p) { if (__atomic_load_n(p, 2)) return 1; return 2; }
EOF
"$ANDOC" --target=x86_64-linux-gnu -O2 -c "$dir/c.c" -o "$dir/c.o"
objdump -d --no-show-raw-insn "$dir/c.o" >"$dir/c.s"
code() { sed -n "/<$1>:/,/^\$/p" "$dir/c.s"; }
has() { code "$1" | grep -qE "$2"; }
hasnt() { ! has "$1" "$2"; }
ok "inc" has inc 'lock incl +0x8\(%rdi\)'
ok "index" has sub9 'lock (sub|add)l +\$0xf*[79],'
ok "128" has sub128 'lock subq +\$0xffffffffffffff80,\(%rdi\)'
ok "or" has or1 'lock orb +\$0x1,\(%rdi\)'
ok "drop" has drop 'lock decl'
ok "drop: flags" hasnt drop 'test|cmp|xadd'
ok "drop2: flags" hasnt drop2 'test|cmp|xadd'
ok "xadd" has old 'lock xadd'
ok "cas: flags" hasnt taken 'test|cmp '
ok "guard: compare in memory" has guard 'cmpb +\$0x0,\(%rdi\)'
if command -v aarch64-linux-gnu-objdump >/dev/null; then
  "$ANDOC" --target=aarch64-linux-gnu -O2 -I"$ROOT/tests/c" -c "$ROOT/tests/c/atomic_ops.c" -o "$dir/c.o"
  aarch64-linux-gnu-objdump -d --no-show-raw-insn "$dir/c.o" >"$dir/c.s"
  ok "arm64: loops" grep -q ldaxr "$dir/c.s"
  # Other accesses, calls and barriers from an ldaxr to its stlxr.
  awk '/\tldaxr/ { in_loop = 1; next } /\tstlxr/ { in_loop = 0; next }
       in_loop && /\t(ld|st|b |bl|ret|dmb)/ { print; bad = 1 }
       END { exit bad }' "$dir/c.s"
  ok "arm64: only registers in the loops" [ $? = 0 ]
fi

# --- 3. one for one ----------------------------------------------------------
cat >"$dir/d.c" <<'EOF'
int g;
int loads(int *p, int n) {
  int s = 0;
  for (int i = 0; i < n; i++) { s += __atomic_load_n(p, 0); s -= __atomic_load_n(p, 0); }
  return s;
}
int unused(int *p) { __atomic_load_n(p, 0); __atomic_load_n(p, 0); return 0; }
void stores(int *p) { __atomic_store_n(p, 1, 0); __atomic_store_n(p, 1, 0); }
int over(int *f) { g = 1; __atomic_store_n(f, 1, 3); g = 2; int a = g; __atomic_load_n(f, 2); return a + g; }
EOF
"$ANDOC" --target=x86_64-linux-gnu -O2 -fdump-ir -c "$dir/d.c" -o "$dir/d.o" 2>"$dir/dump"
count() { sed -n "/^function $1 /,/^function/p" "$dir/dump" | grep -c "$2"; }
ok "loads in a loop" [ "$(count loads ' aload')" = 2 ]
ok "unused loads" [ "$(count unused 'aload')" = 2 ]
ok "equal stores" [ "$(count stores 'astore')" = 2 ]
ok "stores around" [ "$(count over ' store')/$(count over ' load')" = 2/1 ]

# --- 4. thread-local variables over libraries --------------------------------
cat >"$dir/lib.c" <<'EOF'
_Thread_local int in_lib = 5;
static _Thread_local long hidden[2] = {1, 2};
extern _Thread_local int in_main;
int lib(int n) { for (int i = 0; i < n; i++) { in_lib++; hidden[i & 1] += in_main; } return hidden[0] * 100 + hidden[1]; }
int *lib_addr(void) { return &in_lib; }
EOF
cat >"$dir/main.c" <<'EOF'
#include <pthread.h>
#include <stdio.h>
extern _Thread_local int in_lib;
_Thread_local int in_main = 3;
int lib(int);
int *lib_addr(void);
static void *run(void *a) {
  in_main += (long)a;
  int r = lib(4);
  printf("%d %d %d %d\n", r, in_lib, in_main, lib_addr() == &in_lib);
  return 0;
}
int main(void) {
  pthread_t t;
  run((void *)1);
  pthread_create(&t, 0, run, (void *)2);
  pthread_join(t, 0);
  run(0);
  return 0;
}
EOF
want="910 9 4 1
1112 9 5 1
1718 13 4 1"
shared() { # shared name target compiler-that-links run...
  local name=$1 t=$2 cc=$3
  shift 3
  timeout 60 "$ANDOC" --target=$t -O2 -fPIC -c "$dir/lib.c" -o "$dir/lib.o" &&
    timeout 60 "$ANDOC" --target=$t -O2 -c "$dir/main.c" -o "$dir/main.o" &&
    $cc -shared "$dir/lib.o" -o "$dir/libt.so" -Wl,-soname,libt.so &&
    $cc "$dir/main.o" -o "$dir/main" -L"$dir" -lt -lpthread
  ok "$name" [ "$(LD_LIBRARY_PATH=$dir timeout 20 "$@" "$dir/main" 2>&1)" = "$want" ]
}
[ "$(uname -m)" = x86_64 ] && shared "x86_64, system linker" x86_64-linux-gnu cc env
[ "$(uname -m)" = x86_64 ] && shared "x86_64, andoc's linker" x86_64-linux-gnu "$ANDOC" env
if command -v aarch64-linux-gnu-gcc >/dev/null && command -v qemu-aarch64 >/dev/null; then
  shared "arm64, system linker" aarch64-linux-gnu aarch64-linux-gnu-gcc \
    qemu-aarch64 -L /usr/aarch64-linux-gnu -E "LD_LIBRARY_PATH=$dir:/usr/aarch64-linux-gnu/lib"
  shared "arm64, andoc's linker" aarch64-linux-gnu "$ANDOC --target=aarch64-linux-gnu" \
    qemu-aarch64 -L /usr/aarch64-linux-gnu -E "LD_LIBRARY_PATH=$dir:/usr/aarch64-linux-gnu/lib"
fi

echo "atomic_check: $pass passed, $fail failed"
[ $fail = 0 ]
