#!/usr/bin/env bash
# Differential test for the IR optimizer (src/ir_opt.c).
#
#   tests/ir/opt_check.sh [--arch x86_64|aarch64|all]
#
# Compiles the programs below with andoc at -O0 (the reference: the original
# backend's semantics, no IR passes) and at -O2 (IR passes on), for x86_64 and
# aarch64 (run under qemu-aarch64), and fails if any output differs. The
# programs cover promoted locals reassigned on some paths, copies and address
# facts killed on one path, constants merging through branches, shifts and
# division edge cases (INT_MIN, unsigned wrap), narrow signed and unsigned
# arithmetic, float and double folding, compare/branch fusion and switches.
#
# Environment: ANDOC overrides the compiler binary (default: <repo>/andoc).
set -u

ROOT=$(cd "$(dirname "$0")/../.." && pwd)
ANDOC=${ANDOC:-$ROOT/andoc}
export ANDOC_RESOURCE_DIR=${ANDOC_RESOURCE_DIR:-$ROOT}
arch=all
[ "${1:-}" = "--arch" ] && arch=${2:-all}

if [ ! -x "$ANDOC" ]; then
    echo "error: andoc binary not found at $ANDOC (run make first)" >&2
    exit 2
fi

dir=$(mktemp -d "${TMPDIR:-/tmp}/ir-opt-check.XXXXXX")
trap 'rm -rf "$dir"' EXIT

cat > "$dir/s1.c" <<'EOF_OPT'
#include <stdio.h>
#include <limits.h>
#include <stdint.h>

static int g_counter;
static int sink(int v) { g_counter += v; return v; }

/* promoted locals reassigned in branches, constants merging */
static int merge_consts(int n) {
  int x = 0, y = 5, z = 0;
  for (int i = 0; i < n; i++) {
    if (i % 3 == 0) x = 7; else if (i % 3 == 1) x = 9;
    if (i & 1) y = x + 1; else y = 2;
    z = x * 4 + y;
    if (z > 100) { x = 1; z = -z; }
  }
  return x * 1000 + y * 10 + (z & 0xff);
}

static unsigned merge_unsigned(unsigned a, int n) {
  unsigned acc = 1u;
  for (int i = 0; i < n; i++) {
    unsigned k = (i < 2) ? 3u : 0x80000000u;
    acc = acc * 31u + k;
    acc ^= acc >> 7;
    acc = acc / 2u + (acc % 8u);
    a = a - 1u;   /* wraps */
  }
  return acc + a;
}

/* shifts / division edges with both constant and variable operands */
static void edges(int v) {
  int i32min = INT_MIN;
  long long l = LLONG_MIN;
  unsigned u = 0xffffffffu;
  printf("%d %d\n", i32min / 2, i32min % 7);
  printf("%d\n", (v << 0) + (v >> 0));
  printf("%d %d\n", v * 1024, v * 2147483647);
  printf("%u %u\n", u / 4u, u % 16u);
  printf("%u %u\n", u / 1u, u % 1u);
  printf("%d %d\n", (int)(u >> 31), (int)((unsigned)v >> 3));
  printf("%d\n", (i32min >> 31) + (i32min >> 1));
  printf("%lld %lld\n", l / 8, l >> 62);
  printf("%lld\n", (long long)(u * 3ull) + (long long)(v % 16));
  printf("%d %d\n", -7 / 2, -7 % 2);
  printf("%u\n", (unsigned)(-7) / 2u);
  printf("%d\n", v / 8 + v % 8);
  printf("%u %u\n", (unsigned)v / 16u, (unsigned)v % 32u);
  printf("%d\n", (v * 3) / 3);
  printf("%d\n", 1 << 31 >> 31);
  printf("%d\n", ((-1) & 0xff) | (v & 0));
  printf("%d %d\n", v ^ v, v - v);
  printf("%d\n", (v | 0) + (v & -1));
}

static unsigned long long wrap64(unsigned long long a) {
  unsigned long long b = a * 0x9e3779b97f4a7c15ull;
  b = b ^ (b >> 29);
  b = b + (~0ull);
  return b % 1000003ull;
}

static int cmp_chain(int a, int b) {
  int r = 0;
  if (a < 10) r += 1;
  if (!a) r += 2;
  if (a == 0) r += 4;
  if (a != 0) r += 8;
  if (a > b) r += 16;
  if ((unsigned)a > (unsigned)b) r += 32;
  if (a < 0 == b < 0) r += 64;
  int t = a < b;
  if (t) r += 128;
  if (t == 0) r += 256;
  if (!t) r += 512;
  return r;
}

static int switchy(int k) {
  int r = 0;
  switch (k & 7) {
  case 0: r = 1; break;
  case 1: case 2: r = 2 * k; break;
  case 3: { int q = k * 3; r = q - 1; } /* fallthrough */
  case 4: r += 10; break;
  case 5 ... 6: r = -k; break;
  default: r = 99;
  }
  return r;
}

int main(void) {
  int acc = 0;
  for (int i = -3; i < 40; i++) acc += merge_consts(i & 15) + switchy(i);
  printf("merge %d\n", acc);
  printf("unsigned %u\n", merge_unsigned(12345u, 50));
  for (int v = -2; v <= 2; v++) edges(v * 1000 + 7);
  printf("wrap %llu\n", wrap64(0x12345678ull));
  for (int a = -2; a < 3; a++)
    for (int b = -2; b < 3; b++) printf("cmp %d %d %d\n", a, b, cmp_chain(a, b));
  int s = 0;
  for (int k = 0; k < 30; k++) s += sink(k) + switchy(k);
  printf("sink %d %d\n", s, g_counter);
  return 0;
}
EOF_OPT
cat > "$dir/s2.c" <<'EOF_OPT'
#include <stdio.h>
#include <stdint.h>
signed char sc_table[8] = {-128, 127, -1, 0, 1, 50, -50, 100};
unsigned char uc_table[8] = {0, 255, 128, 1, 64, 200, 17, 99};
short ss[4] = {-32768, 32767, -300, 300};
unsigned short us[4] = {65535, 0, 300, 40000};

static int chars(int i) {
  signed char a = sc_table[i & 7];
  unsigned char b = uc_table[i & 7];
  signed char c = a + 100;        /* narrowing wrap */
  unsigned char d = b * 3;        /* narrowing wrap */
  short e = (short)(a * 300);
  unsigned short f = (unsigned short)(b << 9);
  int r = a + b + c + d + e + f;
  r += (unsigned char)(a) + (signed char)(b);
  r += (a & 0x7f) * (b | 1);
  r += ((int)(signed char)0x80) + (int)(unsigned char)0x180;
  return r;
}

static long long shorts(int i) {
  short s = ss[i & 3];
  unsigned short u = us[i & 3];
  long long r = (long long)s * 2 + u;
  r += (short)(s + 1) + (unsigned short)(u + 1);
  r ^= (s >> 1);
  r += (int)(short)(u << 1);
  return r;
}

static int zext_chain(unsigned char x) {
  int a = x;
  int b = (int)(unsigned char)(a);
  int c = (int)(signed char)(b);
  int d = (int)(unsigned short)(c);
  int e = (short)d;
  return a + b + c + d + e + (x & 0xff) + ((x & 0x0f) << 4);
}

static int mask_chain(int v) {
  int m = v & 0xff;
  int n = (m & 0xffff);
  int o = (signed char)m;
  return m + n + o + (short)(v & 0x7fff);
}

int main(void) {
  for (int i = 0; i < 12; i++) printf("c %d\n", chars(i));
  for (int i = 0; i < 12; i++) printf("s %lld\n", shorts(i));
  for (int i = 0; i < 256; i += 17) printf("z %d\n", zext_chain((unsigned char)i));
  for (int v = -300; v < 300; v += 37) printf("m %d\n", mask_chain(v));
  return 0;
}
EOF_OPT
cat > "$dir/s3.c" <<'EOF_OPT'
#include <stdio.h>
#include <math.h>
#include <stdint.h>

static float fcalc(float a, int n) {
  float acc = 1.5f;
  for (int i = 0; i < n; i++) {
    acc = acc * 1.1f + a / 3.0f;
    acc = acc - 0.25f;
    if (acc > 100.0f) acc = acc / 7.0f;
  }
  return acc;
}

static double dcalc(double a, int n) {
  double acc = 1.5;
  for (int i = 0; i < n; i++) {
    acc = acc * 1.1 + a / 3.0;
    if (acc < 0.0) acc = -acc;
    acc = (double)(float)acc;   /* round-trip through float */
  }
  return acc;
}

static double folded(void) {
  float f = 1.0f / 3.0f;          /* folded in float */
  double d = 1.0 / 3.0;
  float g = (float)d * 3.0f;
  double h = (double)f + 1e-3;
  int i = 16777217;
  float fi = (float)i;             /* rounds to 16777216 */
  double dd = (double)i;
  int back = (int)(fi - 16777216.0f);
  return f + d + g + h + fi + dd + back + (double)(-f);
}

static int fcmp(double a, double b) {
  int r = 0;
  if (a < b) r |= 1;
  if (a <= b) r |= 2;
  if (a > b) r |= 4;
  if (a >= b) r |= 8;
  if (a == b) r |= 16;
  if (a != b) r |= 32;
  return r;
}

static long long conv(double x) {
  long long a = (long long)x;
  unsigned long long b = (unsigned long long)(x < 0 ? -x : x);
  int c = (int)(x * 0.5);
  unsigned d = (unsigned)(x < 0 ? 0.0 : x);
  return a + (long long)b + c + d;
}

int main(void) {
  printf("%.9g\n", fcalc(2.0f, 5));
  printf("%.9g\n", fcalc(-7.5f, 40));
  printf("%.17g\n", dcalc(2.0, 10));
  printf("%.17g\n", folded());
  double nan = 0.0 / 0.0, inf = 1.0 / 0.0;
  printf("%d %d %d %d %d %d\n", fcmp(1, 2), fcmp(2, 1), fcmp(3, 3), fcmp(nan, 1), fcmp(inf, 1e308), fcmp(-0.0, 0.0));
  printf("%d %d\n", fcmp(1.0, 2.0), fcmp(nan, nan));
  printf("%lld %lld %lld\n", conv(3.7), conv(-12.25), conv(1000.9));
  float f32a = 16777216.0f + 1.0f;
  printf("%.1f %.1f\n", f32a, 16777216.0 + 1.0);
  return 0;
}
EOF_OPT
cat > "$dir/s4.c" <<'EOF_OPT'
#include <stdio.h>
/* addresses, arrays, structs, globals, slots */
struct P { int x; int y; short z; char c[3]; long long w; };
static int arr[16];
int gl[8] = {1,2,3,4,5,6,7,8};

static int addr_fold(int n) {
  struct P p;
  p.x = n; p.y = n * 2; p.z = (short)(n * 3); p.c[0] = 'a'; p.c[1] = 'b'; p.c[2] = 'c'; p.w = n * 100LL;
  int *q = &arr[3];
  for (int i = 0; i < 16; i++) arr[i] = i * n;
  q[2] = q[1] + q[-1] + *(q + 4);
  int s = p.x + p.y + p.z + p.c[1] + (int)p.w;
  for (int i = 0; i < 8; i++) s += gl[i] * (i + 1);
  struct P *pp = &p;
  pp->y += pp->x;
  s += pp->y;
  return s + arr[5];
}

static int loop_sum(int *v, int n) {
  int s = 0;
  for (int i = 0; i < n; i++) {
    int *e = v + i;
    s += *e;
    *e = s;
  }
  return s;
}

static int scoped(int k) {
  int total = 0;
  for (int i = 0; i < k; i++) {
    int local[4];
    for (int j = 0; j < 4; j++) local[j] = i * 4 + j;
    total += local[(i + k) & 3];
  }
  return total;
}

int main(void) {
  int acc = 0;
  for (int n = -2; n < 5; n++) acc += addr_fold(n);
  printf("addr %d\n", acc);
  int v[10];
  for (int i = 0; i < 10; i++) v[i] = i * i - 4;
  printf("loop %d %d\n", loop_sum(v, 10), v[9]);
  printf("scoped %d\n", scoped(9));
  volatile int vv = 3;
  int w = vv * 2;
  int u = vv + 1;
  printf("vol %d %d\n", w, u);
  return 0;
}
EOF_OPT
cat > "$dir/s5.c" <<'EOF_OPT'
#include <stdio.h>
static int arr[32];
static int other[4] = {100, 200, 300, 400};

static int kill_copy(int c, int x) {
  int a, b = x, r;
  a = b;               /* a is a copy of b */
  if (c) b = 5;        /* kills the copy on one path */
  r = a * 10 + b;
  b = b + 1;
  a = a + b;           /* copy source redefined on the next statement */
  return r * 1000 + a;
}

static int kill_addr(int c, int n) {
  int *p = &arr[2];
  int s = 0;
  for (int i = 0; i < n; i++) {
    int *q = p + 1;    /* address fact of p */
    if (c && i == 1) p = other;   /* p redefined on one path */
    s += *q + *p;
    p = p + 1;         /* induction on the pointer */
    s += q[0];
  }
  return s;
}

static int merge_const(int c) {
  int x;
  if (c) x = 3; else x = 3;   /* same constant on both paths */
  int y = x + 1;
  if (c > 5) x = 9;
  int z = x * y;              /* x is 3 or 9 */
  return z + (c ? 1 : 2);
}

static int loop_mix(int n) {
  int a = 0, b = 1, c = 2, t;
  for (int i = 0; i < n; i++) {
    t = a;
    a = b;
    b = c;
    c = t + b;               /* copies through a temporary */
    if (i % 4 == 3) { t = c; c = a; a = t; }
  }
  return a * 10000 + b * 100 + c;
}

static int cbr_fuse(int x, int y) {
  int r = 0;
  int t = x < y;
  if (t) r += 1;
  int u = !(x == y);
  if (u) r += 2;
  if (x & 1) r += 4;
  while (x > 0 && y < 3) { x--; y++; r += 8; }
  return r;
}

static int self_assign(int x) {
  x = x;
  x = x + 0;
  x = x * 1;
  x = x - x + x;
  return x;
}

static unsigned narrow_loop(unsigned char seed, int n) {
  unsigned char c = seed;
  unsigned sum = 0;
  for (int i = 0; i < n; i++) {
    c = c * 7 + 3;           /* narrowing every iteration */
    sum += (unsigned)(c & 0xff) + (unsigned)c;
    if (c > 200) c -= 100;
  }
  return sum;
}

static int sw(int x) {
  int r = 0;
  switch (x) {
  case 1: r += 1;
  case 2: r += 2; break;
  case -4: r = 40; break;
  default: r = -1;
  }
  return r;
}

int main(void) {
  for (int c = 0; c < 2; c++) for (int x = -1; x < 2; x++) printf("kc %d\n", kill_copy(c, x));
  for (int c = 0; c < 2; c++) for (int n = 0; n < 5; n++) printf("ka %d\n", kill_addr(c, n));
  for (int c = 0; c < 9; c += 2) printf("mc %d\n", merge_const(c));
  for (int n = 0; n < 12; n++) printf("lm %d\n", loop_mix(n));
  for (int x = -2; x < 4; x++) for (int y = -1; y < 4; y++) printf("cf %d\n", cbr_fuse(x, y));
  for (int x = -3; x < 3; x++) printf("sa %d\n", self_assign(x));
  printf("nl %u\n", narrow_loop(17, 40));
  for (int x = -5; x < 6; x++) printf("sw %d\n", sw(x));
  return 0;
}
EOF_OPT

progs="s1 s2 s3 s4 s5"
fail=0
run_arch() {
    local tag=$1 tgt=$2 cc=$3 run=$4
    for p in $progs; do
        for o in 0 2; do
            local obj="$dir/$p.$tag.O$o.o" exe="$dir/$p.$tag.O$o" out="$dir/$p.$tag.O$o.out"
            if ! "$ANDOC" $tgt -O$o -c -o "$obj" "$dir/$p.c" 2> "$dir/err"; then
                echo "FAIL $tag $p: andoc -O$o failed"; cat "$dir/err"; fail=1; continue
            fi
            if ! $cc -o "$exe" "$obj" -lm 2> "$dir/err"; then
                echo "FAIL $tag $p: link failed"; cat "$dir/err"; fail=1; continue
            fi
            timeout 20 $run "$exe" > "$out" 2>&1
        done
        if cmp -s "$dir/$p.$tag.O0.out" "$dir/$p.$tag.O2.out"; then
            echo "ok   $tag $p"
        else
            echo "FAIL $tag $p: -O2 output differs from -O0"
            diff "$dir/$p.$tag.O0.out" "$dir/$p.$tag.O2.out" | head -10
            fail=1
        fi
    done
}

if [ "$arch" = all ] || [ "$arch" = x86_64 ]; then
    run_arch x86_64 "" cc ""
fi
if [ "$arch" = all ] || [ "$arch" = aarch64 ]; then
    if command -v aarch64-linux-gnu-gcc >/dev/null && command -v qemu-aarch64 >/dev/null; then
        run_arch aarch64 "--target=aarch64-linux-gnu" aarch64-linux-gnu-gcc "qemu-aarch64 -L /usr/aarch64-linux-gnu"
    else
        echo "skip aarch64: aarch64-linux-gnu-gcc or qemu-aarch64 not installed"
    fi
fi

if [ $fail -eq 0 ]; then
    echo "opt_check: OK"
else
    echo "opt_check: FAILED"
fi
exit $fail
