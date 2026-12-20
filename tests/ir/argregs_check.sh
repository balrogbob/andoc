#!/usr/bin/env bash
# Differential test for call setup with argument registers (src/ir_emit_x86_64.c).
#
#   tests/ir/argregs_check.sh
#
# In a function that makes calls, the register allocator may put a value in
# rdi, rsi, r8 or r9, and call setup must then move the arguments as a
# parallel move. The programs below make calls whose arguments are the
# parameters in permuted order: swapped pairs, rotations of 3 to 6 arguments,
# struct-return calls (hidden pointer in rdi), indirect calls through a
# function pointer held in a parameter (also in an argument register), variadic
# calls with many arguments (al is set), and struct arguments split across
# registers (INTEGER, SSE, mixed and partial eightbytes). The callees live in
# a separate file (not inlined), so every call is a real call.
#
# Each program runs compiled by andoc at -O0 (the original backend, no IR) and
# at -O2 (IR, argument registers allocatable); the outputs must be equal, and
# must also equal gcc's output.
#
# Environment: ANDOC overrides the compiler binary (default: <repo>/andoc).
set -u

ROOT=$(cd "$(dirname "$0")/../.." && pwd)
ANDOC=${ANDOC:-$ROOT/andoc}
export ANDOC_RESOURCE_DIR=${ANDOC_RESOURCE_DIR:-$ROOT}

if [ ! -x "$ANDOC" ]; then
    echo "error: andoc binary not found at $ANDOC (run make first)" >&2
    exit 2
fi

dir=$(mktemp -d "${TMPDIR:-/tmp}/ir-argregs-check.XXXXXX")
trap 'rm -rf "$dir"' EXIT

cat > "$dir/helpers.c" <<'EOF_HELP'
#include <stdarg.h>
#include <stdio.h>
struct P { long a, b; };
struct S2 { long x, y; };
struct B3 { long a, b, c; };
struct Q3 { char c[3]; };
struct R { double d; long l; };

long h2(long a, long b) { return a * 1000 + b; }
long h3(long a, long b, long c) { return a * 100 + b * 10 + c; }
long h4(long a, long b, long c, long d) { return a * 1000 + b * 100 + c * 10 + d; }
long h5(long a, long b, long c, long d, long e) { return a + 3 * b + 7 * c + 15 * d + 31 * e; }
long h6(long a, long b, long c, long d, long e, long f) {
  return a + 3 * b + 7 * c + 15 * d + 31 * e + 63 * f;
}
long h7(long a, long b, long c, long d, long e, long f, long g) {
  return h6(a, b, c, d, e, f) * 2 + g;
}
struct S2 mk2(long a, long b) { struct S2 s = {a, b}; return s; }
struct B3 mk3(long a, long b, long c) { struct B3 s = {a, b, c}; return s; }
long sump(struct P p, long k) { return p.a * 10 + p.b + k * 100; }
long sumq(struct Q3 q, long k) { return q.c[0] * 1 + q.c[1] * 7 + q.c[2] * 49 + k; }
long sumr(struct R r, long k) { return (long)(r.d * 4.0) + r.l * 10 + k; }
double mixr(double x, struct R r, long k) { return x + r.d * 2 + r.l + k; }
int vsum(int n, ...) {
  va_list ap;
  va_start(ap, n);
  long s = 0;
  for (int i = 0; i < n; i++)
    s = s * 3 + va_arg(ap, long);
  va_end(ap);
  return (int)s;
}
EOF_HELP

cat > "$dir/argregs.c" <<'EOF_PROG'
#include <stdio.h>
/* Not inlined: each call is a real call with the setup under test. */
#define NI __attribute__((noinline))
struct P { long a, b; };
struct S2 { long x, y; };
struct B3 { long a, b, c; };
struct Q3 { char c[3]; };
struct R { double d; long l; };

long h2(long, long);
long h3(long, long, long);
long h4(long, long, long, long);
long h5(long, long, long, long, long);
long h6(long, long, long, long, long, long);
long h7(long, long, long, long, long, long, long);
struct S2 mk2(long, long);
struct B3 mk3(long, long, long);
long sump(struct P, long);
long sumq(struct Q3, long);
long sumr(struct R, long);
double mixr(double, struct R, long);
int vsum(int, ...);

/* Swapped pair: the callee's arguments are the caller's, reversed. */
NI long swap2(long a, long b) { return h2(b, a); }
NI long swap2b(long a, long b) { long r = h2(a, b); return r + h2(b, a); }

/* Rotations and permutations of 3 to 7 arguments. */
NI long rot3(long a, long b, long c) { return h3(b, c, a); }
NI long rot3b(long a, long b, long c) { return h3(c, a, b); }
NI long rot4(long a, long b, long c, long d) { return h4(d, a, b, c); }
NI long rot5(long a, long b, long c, long d, long e) { return h5(e, a, b, c, d); }
NI long rot6(long a, long b, long c, long d, long e, long f) { return h6(f, a, b, c, d, e); }
NI long rev6(long a, long b, long c, long d, long e, long f) { return h6(f, e, d, c, b, a); }
NI long perm4(long a, long b, long c, long d) { return h4(c, d, b, a); }
NI long perm7(long a, long b, long c, long d, long e, long f, long g) {
  return h7(g, f, e, d, c, b, a);
}
NI long pair_twice(long a, long b, long c) {
  long x = h2(b, a);
  long y = h3(c, b, a);
  return x * 3 + y + h2(a, c);
}

/* Struct return: the hidden pointer goes in rdi, the values in the registers. */
NI struct S2 ret2(long a, long b) { return mk2(b, a); }
NI struct B3 ret3(long a, long b) { return mk3(b, a, a + b); }
NI long use_ret(long a, long b) {
  struct S2 s = mk2(b, a);
  struct B3 t = mk3(a, b, s.x);
  return s.x * 7 + s.y + t.a + t.b * 2 + t.c * 3;
}

/* Indirect calls: the target is a parameter (rdi, or r8 for the fifth one). */
NI long apply2(long (*f)(long, long), long a, long b) { return f(b, a); }
NI long apply4(long (*f)(long, long, long, long), long a, long b, long c, long d) {
  return f(d, c, b, a);
}
NI long apply6(long (*f)(long, long, long, long, long, long), long a, long b, long c,
            long d, long e, long g) {
  return f(g, e, d, c, b, a);
}
NI long apply5r8(long a, long b, long c, long d, long (*f)(long, long, long, long, long)) {
  return f(d, c, b, a, a + b) + f(a, b, c, d, 1);
}

/* The target comes from a volatile global, so it is loaded just before the call and
   the allocator may give it r8 or r9 (the target is then saved before the setup). */
long (*volatile gfp5)(long, long, long, long, long);
NI long ind_glob1(long a, long b) {
  long (*f)(long, long, long, long, long) = gfp5;
  return f(b, a, a, b, 7);
}
NI long ind_glob2(long a) { return gfp5(a, a + 1, 2, 3, a); }

/* Variadic: al is set; the arguments are permuted, and many of them go on the stack. */
NI void pv(long a, long b, long c, long d, long e, long f, long g) {
  printf("%ld %ld %ld %ld %ld %ld %ld\n", g, f, e, d, c, b, a);
}
NI void pmix(double x, long a, double y, long b) {
  printf("%f %ld %f %ld %d\n", y, b, x, a, vsum(4, b, a, b, a));
}

/* Aggregates by value: parameters arrive in registers and are passed on. */
NI long passp(struct P p, long a) { return sump(p, a); }
NI long passp2(long a, struct P p) { return sump(p, a) + sump((struct P){p.b, p.a}, a); }
NI long passq(struct Q3 q, long k) { return sumq(q, k) + sumq(q, k + 1); }
NI long passr(struct R r, long k) { return sumr(r, k) + sumr((struct R){r.d * 2, r.l}, k); }
NI double mixrp(double x, struct R r, long k) { return mixr(r.d, (struct R){x, k}, r.l); }
NI long swapagg(long a, long b) {
  struct P p = {b, a};
  return sump(p, a) + sump((struct P){a, b}, b);
}

/* Values alive across calls in argument registers' neighbours. */
NI long chain(long a, long b, long c, long d) {
  long s = 0;
  for (int i = 0; i < 40; i++) {
    s = s * 3 + h4(d, c, b, a) + h2(a, s);
    a ^= s;
    b += c;
    c = c * 5 + i;
    d -= a;
  }
  return s + a + b + c + d;
}

/* Unused parameters: they get no register and no entry move, so they cannot
   clobber the incoming register of a later parameter (r8 for p4 here, or a
   function pointer passed on the stack); dp_leaf is the leaf-function case. */
__attribute__((noinline)) long dp_g(long a, long b, long c) { return a * 100 + b * 10 + c; }
__attribute__((noinline)) long dp_f(long p0, long p1, long p2, long p3, long p4) {
  long v = p0 * 7 + 6, w = p4 * 7 + 2;
  return dp_g(v, w, p4);
}
__attribute__((noinline)) long dp_s(long p0, long p1, long p2, long p3, long p4, long p5,
                                    long (*fp)(long, long, long, long, long, long)) {
  return fp(p0, p0, p0, p0, p0, p0) + dp_g(p3, p1, p5);
}
__attribute__((noinline)) long dp_leaf(long p0, long p1, long p2, long p3, long p4, long p5) {
  long t1 = p4 - p1, t2 = p0 | p0, t4 = t2 ^ 2;
  (void)t1; (void)t4;
  return t2 + p5;
}

/* Indirect calls (the target is called through its own location, no r11 copy). */
long sub2(long a, long b) { return a - b; }
long (*gtab[4])(long, long);

/* (a) The target is a parameter, live across calls with many values alive. */
NI long ind_press(long (*f)(long, long), long a, long b, long c, long d) {
  long x1 = a * 3, x2 = b * 5, x3 = c * 7, x4 = d * 9, x5 = a + b, x6 = c + d;
  long x7 = a ^ c, x8 = b ^ d;
  long r = f(x1, x2);
  r += f(x3 + x4 * 0, x5);
  return r + x6 + x7 + x8 + x1 + x2 + x3 + x4;
}

/* (b) The target is loaded from a global function-pointer table. */
NI long ind_table(long i, long a, long b) { return gtab[i & 3](a, b); }

/* (c) The target is spilled: more than 11 longs are live across the call. */
NI long ind_spill(long (*f)(long, long, long), long a, long b, long c, long d, long e,
                  long g, long h, long i, long j, long k, long l, long m) {
  long s0 = a * 2, s1 = b * 3, s2 = c * 5, s3 = d * 7, s4 = e * 11, s5 = g * 13;
  long s6 = h * 17, s7 = i * 19, s8 = j * 23, s9 = k * 29, s10 = l * 31, s11 = m * 37;
  long r = f(s0 + s11, s1, s2 + s10);
  return r + s0 + s1 + s2 + s3 + s4 + s5 + s6 + s7 + s8 + s9 + s10 + s11 + f(s3, s4, s5);
}

/* (d) A variadic indirect call: the target is held in a local. */
NI long ind_var(long a, long b, long c, long d, long e, long g) {
  int (*vf)(int, ...) = vsum;
  return vf(6, a, b, c, d, e, g) + vf(2, c, a);
}

/* (e) An indirect call with stack arguments (7 integer arguments). */
NI long ind_stack(long (*f)(long, long, long, long, long, long, long), long a, long b) {
  return f(a, b, a + b, a - b, a * 2, b * 3, a ^ b) + f(b, a, 1, 2, 3, 4, 5);
}

/* (f) An indirect call returning a struct in registers (16 bytes) and in memory (24 bytes). */
typedef struct S2 (*f2t)(long, long);
typedef struct B3 (*f3t)(long, long, long);
NI long ind_struct(f2t p2, f3t p3, long a, long b) {
  struct S2 s = p2(a, b);
  struct B3 t = p3(b, a, s.x);
  return s.x + s.y * 3 + t.a * 5 + t.b * 7 + t.c * 11;
}

int main(void) {
  long v[12];
  for (int i = 0; i < 12; i++)
    v[i] = 3 * i * i - 7 * i + 1;
  long acc = 0;
  gfp5 = h5;
  gtab[0] = h2;
  gtab[1] = sub2;
  gtab[2] = sub2;
  gtab[3] = h2;
  for (int i = 0; i < 12; i++) {
    long a = v[i], b = v[(i + 5) % 12], c = v[(i + 7) % 12], d = v[(i + 3) % 12];
    long e = v[(i + 9) % 12], f = v[(i + 1) % 12], g = v[(i + 11) % 12];
    acc = acc * 31 + swap2(a, b) + swap2b(a, b);
    acc = acc * 31 + rot3(a, b, c) + rot3b(a, b, c);
    acc = acc * 31 + rot4(a, b, c, d) + perm4(a, b, c, d);
    acc = acc * 31 + rot5(a, b, c, d, e);
    acc = acc * 31 + rot6(a, b, c, d, e, f) + rev6(a, b, c, d, e, f);
    acc = acc * 31 + perm7(a, b, c, d, e, f, g);
    acc = acc * 31 + pair_twice(a, b, c);
    acc = acc * 31 + use_ret(a, b) + ret2(a, b).x + ret3(b, a).c;
    acc = acc * 31 + apply2(h2, a, b) + apply4(h4, a, b, c, d);
    acc = acc * 31 + apply6(h6, a, b, c, d, e, f) + apply5r8(a, b, c, d, h5);
    acc = acc * 31 + passp((struct P){a, b}, c) + passp2(d, (struct P){e, f});
    acc = acc * 31 + passq((struct Q3){{(char)a, (char)b, (char)c}}, d);
    acc = acc * 31 + passr((struct R){a * 0.5, b}, c);
    acc = acc * 31 + (long)mixrp(a * 0.25, (struct R){b * 0.5, c}, d);
    acc = acc * 31 + ind_glob1(a, b) + ind_glob2(c);
    acc = acc * 31 + swapagg(a, b) + chain(a, b, c, d);
    acc = acc * 31 + (long)mixr(a * 0.5, (struct R){b, c}, d);
    acc = acc * 31 + ind_press(h2, a, b, c, d) + ind_press(sub2, b, c, d, a);
    acc = acc * 31 + ind_table(i, a, b) + ind_table(i + 1, c, d);
    acc = acc * 31 + ind_spill(h3, a, b, c, d, e, f, g, v[i], v[(i + 2) % 12], v[(i + 4) % 12],
                               v[(i + 6) % 12], v[(i + 8) % 12]);
    acc = acc * 31 + ind_var(a, b, c, d, e, g);
    acc = acc * 31 + ind_stack(h7, a, b) + ind_stack(h7, c, d);
    acc = acc * 31 + ind_struct(mk2, mk3, a, b) + ind_struct(mk2, mk3, c, d);
  }
  printf("%ld\n", acc);
  printf("%ld %ld %ld %ld\n", ind_press(h2, 3, 4, 5, 6), ind_table(1, 9, 2), ind_var(1, 2, 3, 4, 5, 6),
         ind_struct(mk2, mk3, 7, 8));
  printf("%ld %ld\n", ind_spill(h3, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12), ind_stack(h7, 4, 9));
  printf("%ld %ld %ld\n", h7(1, 2, 3, 4, 5, 6, 7), sumr((struct R){2.5, 9}, 4), sumq((struct Q3){{1, 2, 3}}, 1));
  pv(1, 2, 3, 4, 5, 6, 7);
  pmix(1.5, 42, -2.25, 7);
  printf("%d\n", vsum(3, 1L, 2L, 3L));
  printf("%ld %ld %ld\n", dp_f(373, 823, 192, 543, 868), dp_s(1, 2, 3, 4, 5, 6, h6), dp_leaf(660, 672, 202, 617, 351, 169));
  return 0;
}
EOF_PROG

ref_out="$dir/ref.out"
if ! cc -w -o "$dir/ref" "$dir/argregs.c" "$dir/helpers.c" 2> "$dir/err"; then
    echo "FAIL: reference build with gcc failed"; cat "$dir/err"; exit 1
fi
"$dir/ref" > "$ref_out" 2>&1

fail=0
for o in 0 2; do
    exe="$dir/argregs.O$o"
    if ! "$ANDOC" -O$o -c -o "$dir/argregs.O$o.o" "$dir/argregs.c" 2> "$dir/err"; then
        echo "FAIL -O$o: andoc failed"; cat "$dir/err"; fail=1; continue
    fi
    if ! "$ANDOC" -O0 -c -o "$dir/helpers.o" "$dir/helpers.c" 2> "$dir/err"; then
        echo "FAIL: andoc could not compile the helpers"; cat "$dir/err"; exit 1
    fi
    if ! cc -o "$exe" "$dir/argregs.O$o.o" "$dir/helpers.o" 2> "$dir/err"; then
        echo "FAIL -O$o: link failed"; cat "$dir/err"; fail=1; continue
    fi
    timeout 20 "$exe" > "$dir/argregs.O$o.out" 2>&1
    if cmp -s "$ref_out" "$dir/argregs.O$o.out"; then
        echo "ok   -O$o matches gcc"
    else
        echo "FAIL -O$o: output differs from gcc"
        diff "$ref_out" "$dir/argregs.O$o.out" | head -10
        fail=1
    fi
done

if [ $fail -eq 0 ]; then
    echo "argregs_check: OK"
else
    echo "argregs_check: FAILED"
fi
exit $fail
