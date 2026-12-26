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
# The induction-variable pass (s10): one shared widened counter for many
# arrays, several loops in one function, i32 counters near INT_MAX, zero-trip
# loops, unsigned counters that must not be widened, and counters used after
# the loop.
# Algebraic rules and multiplies (s11, s12): (x ^ c) < 0 and >= 0 for c of
# both signs, (x != 0) & (x < 0), b * c for a 0/1 value b, extensions of 0/1
# values, wide constants in loops, repeated compares with zero, and products
# by 3, 5, 7, 9, 15 (lea forms) for negative and extreme inputs.
# Flags across stores (s14): a decrement stored to memory, then a branch on it,
# reuses the sub's flags (x86_64 asm check on the Py_DECREF shape).
# Folded static const pointers (s15): loads of `static T *const p = &target`
# become the target's address (fold in src/ir_build.c load_value), including a
# struct target, an addend into an array and a function pointer; negative
# cases (mutable pointer to const, external, zero-initialised, volatile) keep
# their loads. Output is also compared against gcc, and an objdump check
# confirms the folded accesses reference the target, not the pointer.
# The truncation aliasing in the register allocator (s20): (int) of a 64-bit
# value that stays live, a multi-def source, negative values, an index,
# call arguments, and enough pressure to evict the source.
#
# Rematerialization (s50..s53): constants and symbol or frame-slot addresses that
# get no register are recomputed at their uses instead of spilled: compares
# against many symbol addresses, call arguments (permuted from the incoming
# registers), store values, address bases, ALU constants and 32-bit constants,
# under register pressure and across calls, with and without -fPIC.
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

cat > "$dir/s6.c" <<'EOF_OPT'
#include <stdio.h>
#include <stdint.h>
#include <limits.h>

#define N 7
static double ma[N][N], mb[N][N], mc[N][N];

static void matmul(void) {
  for (int i = 0; i < N; i++)
    for (int j = 0; j < N; j++) {
      double s = 0.0;
      for (int k = 0; k < N; k++)
        s += ma[i][k] * mb[k][j];
      mc[i][j] = s;
    }
}

static int reassigned(int n) {
  int base = 3, acc = 0;
  for (int i = 0; i < n; i++) {
    acc += base * i;
    if (i % 4 == 3) base += 2;
  }
  return acc + base;
}

static int guarded_div(int n, int d) {
  int r = 0;
  for (int i = 0; i < n; i++) {
    if (d != 0) r += 100 / d + i;
    else r -= i;
  }
  return r;
}

static int tab[64];
static long ltab[64];
static unsigned char ctab[64];
static short stab[64];

static int int_index(int n) {
  int s = 0;
  for (int i = -10; i < n; i++) {
    tab[i + 16] = i * 3;
    s += tab[i + 16];
  }
  return s;
}

static long long long_index(long n) {
  long long s = 0;
  for (long i = 0; i < n; i++) {
    ltab[i] = i * i;
    s += ltab[i] - ltab[n - 1 - i];
  }
  return s;
}

static unsigned unsigned_index(unsigned n) {
  unsigned s = 0;
  for (unsigned i = 0; i < n; i++) {
    ctab[i & 63] = (unsigned char)(i * 7);
    s += ctab[i & 63] + stab[(i * 5) & 63];
    stab[(i * 5) & 63] = (short)s;
  }
  return s;
}

static int char_index(int n) {
  int s = 0;
  for (int i = 0; i < n; i++) {
    char c = (char)(i - 5);
    s += tab[(int)(c & 63)];
    tab[(int)(c & 63)] += i;
  }
  return s;
}

struct soa { int xs[16]; double ys[16]; int n; };
static struct soa S;

static double soa_sum(int rows) {
  double t = 0;
  for (int r = 0; r < rows; r++)
    for (int c = 0; c < 4; c++) {
      S.xs[(r * 4 + c) & 15] += r * c;
      S.ys[(r + c) & 15] += S.xs[(r * 4 + c) & 15] * 0.5;
      t += S.ys[(r + c) & 15];
    }
  return t;
}

static int grid[5][6];

static int grid_walk(void) {
  int s = 0;
  for (int i = 0; i < 5; i++)
    for (int j = 0; j < 6; j++) {
      grid[i][j] = i * 10 + j;
      s += grid[(i + 1) % 5][j] - grid[i][(j + 5) % 6];
    }
  return s;
}

static int pointer_walk(int *p, int n) {
  int s = 0;
  int *q = p + 2;
  for (int i = 0; i < n; i++) {
    s += q[i & 3] + p[i];
    q = p + (i & 1);
  }
  return s + (int)(q - p);
}

static void ovf(int a, int b) {
  int r;
  long lr;
  printf("%d ", __builtin_add_overflow(INT_MAX, 1, &r));
  printf("%d ", __builtin_sub_overflow(INT_MIN, 1, &r));
  printf("%d ", __builtin_mul_overflow(46341, 46341, &r));
  printf("%d ", __builtin_mul_overflow(46340, 46340, &r));
  printf("%d ", __builtin_add_overflow(a, b, &r));
  printf("%d ", __builtin_mul_overflow(a, b, &lr));
  int o = __builtin_sub_overflow(a, b, &r);
  printf("%d\n", o + r);
}

int main(void) {
  for (int i = 0; i < N; i++)
    for (int j = 0; j < N; j++) {
      ma[i][j] = i + 0.5 * j;
      mb[i][j] = (i * j) % 5 - 1.25;
    }
  matmul();
  double tr = 0;
  for (int i = 0; i < N; i++) tr += mc[i][i];
  printf("trace %.3f\n", tr);
  printf("reassigned %d\n", reassigned(20));
  printf("guarded %d %d\n", guarded_div(10, 0), guarded_div(10, 7));
  printf("int_index %d\n", int_index(20));
  printf("long_index %lld\n", long_index(30));
  printf("unsigned_index %u\n", unsigned_index(50));
  printf("char_index %d\n", char_index(12));
  printf("soa %.3f\n", soa_sum(6));
  printf("grid %d\n", grid_walk());
  int arr[8] = {1, 2, 3, 4, 5, 6, 7, 8};
  printf("ptr %d\n", pointer_walk(arr, 8));
  ovf(7, -3);
  ovf(INT_MAX, 2);
  return 0;
}
EOF_OPT

cat > "$dir/s7.c" <<'EOF_OPT'
#include <stdio.h>
#include <stdint.h>
static uint64_t rs = 88172645463325252ull;
static uint64_t nx(void) { rs ^= rs << 13; rs ^= rs >> 7; rs ^= rs << 17; return rs; }
static int sd0(int n) { return n / (3); } static int sr0(int n) { return n % (3); }
static unsigned ud0(unsigned n) { return n / 3u; } static unsigned ur0(unsigned n) { return n % 3u; }
static int sd1(int n) { return n / (5); } static int sr1(int n) { return n % (5); }
static unsigned ud1(unsigned n) { return n / 5u; } static unsigned ur1(unsigned n) { return n % 5u; }
static int sd2(int n) { return n / (6); } static int sr2(int n) { return n % (6); }
static unsigned ud2(unsigned n) { return n / 6u; } static unsigned ur2(unsigned n) { return n % 6u; }
static int sd3(int n) { return n / (7); } static int sr3(int n) { return n % (7); }
static unsigned ud3(unsigned n) { return n / 7u; } static unsigned ur3(unsigned n) { return n % 7u; }
static int sd4(int n) { return n / (9); } static int sr4(int n) { return n % (9); }
static unsigned ud4(unsigned n) { return n / 9u; } static unsigned ur4(unsigned n) { return n % 9u; }
static int sd5(int n) { return n / (10); } static int sr5(int n) { return n % (10); }
static unsigned ud5(unsigned n) { return n / 10u; } static unsigned ur5(unsigned n) { return n % 10u; }
static int sd6(int n) { return n / (12); } static int sr6(int n) { return n % (12); }
static unsigned ud6(unsigned n) { return n / 12u; } static unsigned ur6(unsigned n) { return n % 12u; }
static int sd7(int n) { return n / (25); } static int sr7(int n) { return n % (25); }
static unsigned ud7(unsigned n) { return n / 25u; } static unsigned ur7(unsigned n) { return n % 25u; }
static int sd8(int n) { return n / (100); } static int sr8(int n) { return n % (100); }
static unsigned ud8(unsigned n) { return n / 100u; } static unsigned ur8(unsigned n) { return n % 100u; }
static int sd9(int n) { return n / (125); } static int sr9(int n) { return n % (125); }
static unsigned ud9(unsigned n) { return n / 125u; } static unsigned ur9(unsigned n) { return n % 125u; }
static int sd10(int n) { return n / (641); } static int sr10(int n) { return n % (641); }
static unsigned ud10(unsigned n) { return n / 641u; } static unsigned ur10(unsigned n) { return n % 641u; }
static int sd11(int n) { return n / (1000); } static int sr11(int n) { return n % (1000); }
static unsigned ud11(unsigned n) { return n / 1000u; } static unsigned ur11(unsigned n) { return n % 1000u; }
static int sd12(int n) { return n / (7919); } static int sr12(int n) { return n % (7919); }
static unsigned ud12(unsigned n) { return n / 7919u; } static unsigned ur12(unsigned n) { return n % 7919u; }
static int sd13(int n) { return n / (65537); } static int sr13(int n) { return n % (65537); }
static unsigned ud13(unsigned n) { return n / 65537u; } static unsigned ur13(unsigned n) { return n % 65537u; }
static int sd14(int n) { return n / (1000000007); } static int sr14(int n) { return n % (1000000007); }
static unsigned ud14(unsigned n) { return n / 1000000007u; } static unsigned ur14(unsigned n) { return n % 1000000007u; }
static int sd15(int n) { return n / (2147483647); } static int sr15(int n) { return n % (2147483647); }
static unsigned ud15(unsigned n) { return n / 2147483647u; } static unsigned ur15(unsigned n) { return n % 2147483647u; }
static int sd16(int n) { return n / (-2); } static int sr16(int n) { return n % (-2); }
static unsigned ud16(unsigned n) { return n / -2u; } static unsigned ur16(unsigned n) { return n % -2u; }
static int sd17(int n) { return n / (-3); } static int sr17(int n) { return n % (-3); }
static unsigned ud17(unsigned n) { return n / -3u; } static unsigned ur17(unsigned n) { return n % -3u; }
static int sd18(int n) { return n / (-5); } static int sr18(int n) { return n % (-5); }
static unsigned ud18(unsigned n) { return n / -5u; } static unsigned ur18(unsigned n) { return n % -5u; }
static int sd19(int n) { return n / (-7); } static int sr19(int n) { return n % (-7); }
static unsigned ud19(unsigned n) { return n / -7u; } static unsigned ur19(unsigned n) { return n % -7u; }
static int sd20(int n) { return n / (-100); } static int sr20(int n) { return n % (-100); }
static unsigned ud20(unsigned n) { return n / -100u; } static unsigned ur20(unsigned n) { return n % -100u; }
static int sd21(int n) { return n / (-7919); } static int sr21(int n) { return n % (-7919); }
static unsigned ud21(unsigned n) { return n / -7919u; } static unsigned ur21(unsigned n) { return n % -7919u; }
static int sd22(int n) { return n / (-2147483647); } static int sr22(int n) { return n % (-2147483647); }
static unsigned ud22(unsigned n) { return n / -2147483647u; } static unsigned ur22(unsigned n) { return n % -2147483647u; }
static int sd23(int n) { return n / (-2147483648); } static int sr23(int n) { return n % (-2147483648); }
static unsigned ud23(unsigned n) { return n / -2147483648u; } static unsigned ur23(unsigned n) { return n % -2147483648u; }
static int sd24(int n) { return n / (4); } static int sr24(int n) { return n % (4); }
static unsigned ud24(unsigned n) { return n / 4u; } static unsigned ur24(unsigned n) { return n % 4u; }
static int sd25(int n) { return n / (8); } static int sr25(int n) { return n % (8); }
static unsigned ud25(unsigned n) { return n / 8u; } static unsigned ur25(unsigned n) { return n % 8u; }
static int sd26(int n) { return n / (1024); } static int sr26(int n) { return n % (1024); }
static unsigned ud26(unsigned n) { return n / 1024u; } static unsigned ur26(unsigned n) { return n % 1024u; }
static int sd27(int n) { return n / (1073741825); } static int sr27(int n) { return n % (1073741825); }
static unsigned ud27(unsigned n) { return n / 1073741825u; } static unsigned ur27(unsigned n) { return n % 1073741825u; }
static int sd28(int n) { return n / (1073741823); } static int sr28(int n) { return n % (1073741823); }
static unsigned ud28(unsigned n) { return n / 1073741823u; } static unsigned ur28(unsigned n) { return n % 1073741823u; }
static long long sdl0(long long n) { return n / (3LL); } static long long srl0(long long n) { return n % (3LL); }
static long long sdl1(long long n) { return n / (5LL); } static long long srl1(long long n) { return n % (5LL); }
static long long sdl2(long long n) { return n / (6LL); } static long long srl2(long long n) { return n % (6LL); }
static long long sdl3(long long n) { return n / (7LL); } static long long srl3(long long n) { return n % (7LL); }
static long long sdl4(long long n) { return n / (9LL); } static long long srl4(long long n) { return n % (9LL); }
static long long sdl5(long long n) { return n / (10LL); } static long long srl5(long long n) { return n % (10LL); }
static long long sdl6(long long n) { return n / (12LL); } static long long srl6(long long n) { return n % (12LL); }
static long long sdl7(long long n) { return n / (25LL); } static long long srl7(long long n) { return n % (25LL); }
static long long sdl8(long long n) { return n / (100LL); } static long long srl8(long long n) { return n % (100LL); }
static long long sdl9(long long n) { return n / (1000000007LL); } static long long srl9(long long n) { return n % (1000000007LL); }
static long long sdl10(long long n) { return n / (4294967297LL); } static long long srl10(long long n) { return n % (4294967297LL); }
static long long sdl11(long long n) { return n / (9223372036854775807LL); } static long long srl11(long long n) { return n % (9223372036854775807LL); }
static long long sdl12(long long n) { return n / (-3LL); } static long long srl12(long long n) { return n % (-3LL); }
static long long sdl13(long long n) { return n / (-7LL); } static long long srl13(long long n) { return n % (-7LL); }
static long long sdl14(long long n) { return n / (-100LL); } static long long srl14(long long n) { return n % (-100LL); }
static long long sdl15(long long n) { return n / (-9223372036854775807LL); } static long long srl15(long long n) { return n % (-9223372036854775807LL); }
static long long sdl16(long long n) { return n / (-9223372036854775807LL-1LL); } static long long srl16(long long n) { return n % (-9223372036854775807LL-1LL); }
static long long sdl17(long long n) { return n / (6700417LL); } static long long srl17(long long n) { return n % (6700417LL); }
static long long sdl18(long long n) { return n / (281474976710657LL); } static long long srl18(long long n) { return n % (281474976710657LL); }
static long long sdl19(long long n) { return n / (1099511627776LL); } static long long srl19(long long n) { return n % (1099511627776LL); }
static unsigned long long udl0(unsigned long long n) { return n / 3ull; } static unsigned long long url0(unsigned long long n) { return n % 3ull; }
static unsigned long long udl1(unsigned long long n) { return n / 5ull; } static unsigned long long url1(unsigned long long n) { return n % 5ull; }
static unsigned long long udl2(unsigned long long n) { return n / 7ull; } static unsigned long long url2(unsigned long long n) { return n % 7ull; }
static unsigned long long udl3(unsigned long long n) { return n / 10ull; } static unsigned long long url3(unsigned long long n) { return n % 10ull; }
static unsigned long long udl4(unsigned long long n) { return n / 100ull; } static unsigned long long url4(unsigned long long n) { return n % 100ull; }
static unsigned long long udl5(unsigned long long n) { return n / 1000000007ull; } static unsigned long long url5(unsigned long long n) { return n % 1000000007ull; }
static unsigned long long udl6(unsigned long long n) { return n / 4294967297ull; } static unsigned long long url6(unsigned long long n) { return n % 4294967297ull; }
static unsigned long long udl7(unsigned long long n) { return n / 18446744073709551615ull; } static unsigned long long url7(unsigned long long n) { return n % 18446744073709551615ull; }
static unsigned long long udl8(unsigned long long n) { return n / 9223372036854775809ull; } static unsigned long long url8(unsigned long long n) { return n % 9223372036854775809ull; }
static unsigned long long udl9(unsigned long long n) { return n / 1099511627775ull; } static unsigned long long url9(unsigned long long n) { return n % 1099511627775ull; }
static int edges32[] = {0, 1, -1, 2, -2, 7, -7, 100, 2147483647, (int)-2147483647 - 1, 46341, -46341, 123456789, -123456789};
int main(void) { unsigned long long h = 0; long k;
 for (k = 0; k < 200000; k++) { int n = (k < 14) ? edges32[k] : (int)nx(); unsigned un = (unsigned)n; long long ln = (long long)(((unsigned long long)n << 32) ^ nx()); unsigned long long ul = nx() ^ (unsigned long long)k;
  h = h * 31 + (unsigned)sd0(n) + (unsigned)sr0(n) * 3 + ud0(un) * 5 + ur0(un) * 7;
  h = h * 31 + (unsigned)sd1(n) + (unsigned)sr1(n) * 3 + ud1(un) * 5 + ur1(un) * 7;
  h = h * 31 + (unsigned)sd2(n) + (unsigned)sr2(n) * 3 + ud2(un) * 5 + ur2(un) * 7;
  h = h * 31 + (unsigned)sd3(n) + (unsigned)sr3(n) * 3 + ud3(un) * 5 + ur3(un) * 7;
  h = h * 31 + (unsigned)sd4(n) + (unsigned)sr4(n) * 3 + ud4(un) * 5 + ur4(un) * 7;
  h = h * 31 + (unsigned)sd5(n) + (unsigned)sr5(n) * 3 + ud5(un) * 5 + ur5(un) * 7;
  h = h * 31 + (unsigned)sd6(n) + (unsigned)sr6(n) * 3 + ud6(un) * 5 + ur6(un) * 7;
  h = h * 31 + (unsigned)sd7(n) + (unsigned)sr7(n) * 3 + ud7(un) * 5 + ur7(un) * 7;
  h = h * 31 + (unsigned)sd8(n) + (unsigned)sr8(n) * 3 + ud8(un) * 5 + ur8(un) * 7;
  h = h * 31 + (unsigned)sd9(n) + (unsigned)sr9(n) * 3 + ud9(un) * 5 + ur9(un) * 7;
  h = h * 31 + (unsigned)sd10(n) + (unsigned)sr10(n) * 3 + ud10(un) * 5 + ur10(un) * 7;
  h = h * 31 + (unsigned)sd11(n) + (unsigned)sr11(n) * 3 + ud11(un) * 5 + ur11(un) * 7;
  h = h * 31 + (unsigned)sd12(n) + (unsigned)sr12(n) * 3 + ud12(un) * 5 + ur12(un) * 7;
  h = h * 31 + (unsigned)sd13(n) + (unsigned)sr13(n) * 3 + ud13(un) * 5 + ur13(un) * 7;
  h = h * 31 + (unsigned)sd14(n) + (unsigned)sr14(n) * 3 + ud14(un) * 5 + ur14(un) * 7;
  h = h * 31 + (unsigned)sd15(n) + (unsigned)sr15(n) * 3 + ud15(un) * 5 + ur15(un) * 7;
  h = h * 31 + (unsigned)sd16(n) + (unsigned)sr16(n) * 3 + ud16(un) * 5 + ur16(un) * 7;
  h = h * 31 + (unsigned)sd17(n) + (unsigned)sr17(n) * 3 + ud17(un) * 5 + ur17(un) * 7;
  h = h * 31 + (unsigned)sd18(n) + (unsigned)sr18(n) * 3 + ud18(un) * 5 + ur18(un) * 7;
  h = h * 31 + (unsigned)sd19(n) + (unsigned)sr19(n) * 3 + ud19(un) * 5 + ur19(un) * 7;
  h = h * 31 + (unsigned)sd20(n) + (unsigned)sr20(n) * 3 + ud20(un) * 5 + ur20(un) * 7;
  h = h * 31 + (unsigned)sd21(n) + (unsigned)sr21(n) * 3 + ud21(un) * 5 + ur21(un) * 7;
  h = h * 31 + (unsigned)sd22(n) + (unsigned)sr22(n) * 3 + ud22(un) * 5 + ur22(un) * 7;
  h = h * 31 + (unsigned)sd23(n) + (unsigned)sr23(n) * 3 + ud23(un) * 5 + ur23(un) * 7;
  h = h * 31 + (unsigned)sd24(n) + (unsigned)sr24(n) * 3 + ud24(un) * 5 + ur24(un) * 7;
  h = h * 31 + (unsigned)sd25(n) + (unsigned)sr25(n) * 3 + ud25(un) * 5 + ur25(un) * 7;
  h = h * 31 + (unsigned)sd26(n) + (unsigned)sr26(n) * 3 + ud26(un) * 5 + ur26(un) * 7;
  h = h * 31 + (unsigned)sd27(n) + (unsigned)sr27(n) * 3 + ud27(un) * 5 + ur27(un) * 7;
  h = h * 31 + (unsigned)sd28(n) + (unsigned)sr28(n) * 3 + ud28(un) * 5 + ur28(un) * 7;
  h = h * 31 + (unsigned long long)sdl0(ln) + (unsigned long long)srl0(ln) * 3;
  h = h * 31 + (unsigned long long)sdl1(ln) + (unsigned long long)srl1(ln) * 3;
  h = h * 31 + (unsigned long long)sdl2(ln) + (unsigned long long)srl2(ln) * 3;
  h = h * 31 + (unsigned long long)sdl3(ln) + (unsigned long long)srl3(ln) * 3;
  h = h * 31 + (unsigned long long)sdl4(ln) + (unsigned long long)srl4(ln) * 3;
  h = h * 31 + (unsigned long long)sdl5(ln) + (unsigned long long)srl5(ln) * 3;
  h = h * 31 + (unsigned long long)sdl6(ln) + (unsigned long long)srl6(ln) * 3;
  h = h * 31 + (unsigned long long)sdl7(ln) + (unsigned long long)srl7(ln) * 3;
  h = h * 31 + (unsigned long long)sdl8(ln) + (unsigned long long)srl8(ln) * 3;
  h = h * 31 + (unsigned long long)sdl9(ln) + (unsigned long long)srl9(ln) * 3;
  h = h * 31 + (unsigned long long)sdl10(ln) + (unsigned long long)srl10(ln) * 3;
  h = h * 31 + (unsigned long long)sdl11(ln) + (unsigned long long)srl11(ln) * 3;
  h = h * 31 + (unsigned long long)sdl12(ln) + (unsigned long long)srl12(ln) * 3;
  h = h * 31 + (unsigned long long)sdl13(ln) + (unsigned long long)srl13(ln) * 3;
  h = h * 31 + (unsigned long long)sdl14(ln) + (unsigned long long)srl14(ln) * 3;
  h = h * 31 + (unsigned long long)sdl15(ln) + (unsigned long long)srl15(ln) * 3;
  h = h * 31 + (unsigned long long)sdl16(ln) + (unsigned long long)srl16(ln) * 3;
  h = h * 31 + (unsigned long long)sdl17(ln) + (unsigned long long)srl17(ln) * 3;
  h = h * 31 + (unsigned long long)sdl18(ln) + (unsigned long long)srl18(ln) * 3;
  h = h * 31 + (unsigned long long)sdl19(ln) + (unsigned long long)srl19(ln) * 3;
  h = h * 31 + udl0(ul) + url0(ul) * 3;
  h = h * 31 + udl1(ul) + url1(ul) * 3;
  h = h * 31 + udl2(ul) + url2(ul) * 3;
  h = h * 31 + udl3(ul) + url3(ul) * 3;
  h = h * 31 + udl4(ul) + url4(ul) * 3;
  h = h * 31 + udl5(ul) + url5(ul) * 3;
  h = h * 31 + udl6(ul) + url6(ul) * 3;
  h = h * 31 + udl7(ul) + url7(ul) * 3;
  h = h * 31 + udl8(ul) + url8(ul) * 3;
  h = h * 31 + udl9(ul) + url9(ul) * 3;
 }
 printf("div checksum %llu\n", h); printf("%d %d %u\n", sd0(-100), sr2(-100), ud1(4000000000u)); return 0; }
EOF_OPT

cat > "$dir/s8.c" <<'EOF_OPT'
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <limits.h>
#include <stdint.h>

/* Strength reduction of signed indexes (sext of i32 affine values) and
   loop rotation. All signed arithmetic stays within int range. */

static double matmul_small(int n, const double *a, const double *b, double *c) {
  double tr = 0;
  for (int i = 0; i < n; i++)
    for (int j = 0; j < n; j++) {
      double s = 0;
      for (int k = 0; k < n; k++) s += a[i * n + k] * b[k * n + j];
      c[i * n + j] = s;
      if (i == j) tr += s;
    }
  return tr;
}

/* zero-trip loops and a body that runs once */
static long zero_trip(int n, int *out) {
  long s = 0;
  for (int i = 0; i < n; i++) { out[i] = i * 3 - 1; s += out[i]; }
  for (int i = 5; i < n; i += 2) s += (long)i * 7;
  for (int i = n; i > 0; i--) s = s * 3 + i;
  return s;
}

/* IV updated in a conditional, the index derived from it */
static int cond_iv(const int *a, int n) {
  int sum = 0;
  int j = 0;
  for (int i = 0; i < n; i++) {
    if (a[i] & 1) j += 2;
    else j += 1;
    sum += a[j % n] + (int)((long)j * 4 % 7);
  }
  return sum;
}

/* a pointer IV walking a list (no affine form) and an int-indexed array */
struct node { struct node *next; long v; };
static long walk(struct node *p, const long *arr, int n, int stride) {
  long s = 0;
  for (int i = 0; i < n; i += stride) {
    s += arr[i];
    if (!p) break;
    s += p->v;
    p = p->next;
  }
  return s;
}

/* loop with continue and two exits, index affine in i with an invariant */
static int multi_exit(int *a, int n, int base, int lim) {
  int acc = 0;
  for (int i = 0; i < n; i++) {
    if (i % 4 == 3) continue;
    if (a[base + i * 2] > lim) return acc + i;
    acc += a[base + i * 2 + 1];
  }
  return acc;
}

/* negative steps and a scaled index */
static long neg_steps(const short *s, int n) {
  long t = 0;
  for (int i = n - 1; i >= 0; i -= 3) t += (long)s[i] * (i + 1) + s[i - (i > 0)];
  for (int i = 0; i < n; i++) t ^= (long)s[n - 1 - i] << (i & 3);
  return t;
}

/* unsigned induction: must not be widened by sign */
static unsigned unsigned_iv(const unsigned *a, unsigned n) {
  unsigned s = 0;
  for (unsigned i = 0; i != n; i++) s = s * 31u + a[i] + (unsigned)(i * 7u);
  for (unsigned i = UINT_MAX - 3u; i != 2u; i++) s += i;
  return s;
}

/* two basic IVs in one loop; the second is a product */
static long two_ivs(int n, int m) {
  long t = 0;
  for (int i = 0, j = 100; i < n; i++, j -= 2) {
    t += (long)i * j + (long)(i * m);
  }
  return t;
}

/* a loop whose exit test and index use the same IV, and a nested
   invariant product i*n that is hoisted and then stepped */
static int tri(int *a, int n) {
  int s = 0;
  for (int i = 0; i < n; i++)
    for (int k = 0; k <= i; k++)
      s += a[i * n + k] ^ (k * n);
  return s;
}

/* index that is shifted and sign-extended from a wider expression */
static int shifted(int *a, int n) {
  int r = 0;
  for (int i = 1; i < n; i++) {
    int idx = 2 * i - 1;
    r += a[idx] - a[idx - 1];
    r += (int)(((long)i << 2) + a[(int)(i >> 1)]);
  }
  return r;
}

int main(void) {
  double a[16], b[16], c[16];
  for (int i = 0; i < 16; i++) { a[i] = i % 5 - 2; b[i] = (i * 3) % 7; }
  double tr = matmul_small(4, a, b, c);
  printf("%g %g\n", tr, c[10]);
  int buf[32];
  printf("%ld %ld\n", zero_trip(0, buf), zero_trip(9, buf));
  for (int i = 0; i < 9; i++) printf("%d ", buf[i]);
  printf("\n");
  int ca[20];
  for (int i = 0; i < 20; i++) ca[i] = i * 5 + 3;
  printf("%d %d\n", cond_iv(ca, 20), cond_iv(ca, 1));
  struct node nd[6];
  long arr[16];
  for (int i = 0; i < 6; i++) { nd[i].v = i * i; nd[i].next = i < 5 ? &nd[i + 1] : NULL; }
  for (int i = 0; i < 16; i++) arr[i] = 10 * i;
  printf("%ld %ld %ld\n", walk(nd, arr, 16, 1), walk(NULL, arr, 16, 3), walk(nd, arr, 0, 2));
  int ma[40];
  for (int i = 0; i < 40; i++) ma[i] = i * 13 % 17;
  printf("%d %d %d\n", multi_exit(ma, 10, 2, 100), multi_exit(ma, 10, 0, 9), multi_exit(ma, 0, 5, 3));
  short sh[12];
  for (int i = 0; i < 12; i++) sh[i] = (short)(i * 2741 - 9000);
  printf("%ld %ld\n", neg_steps(sh, 12), neg_steps(sh, 1));
  unsigned ua[5] = {1, 2, 3, 4, 0xffffffffu};
  printf("%u %u\n", unsigned_iv(ua, 5), unsigned_iv(ua, 0));
  printf("%ld %ld\n", two_ivs(7, 3), two_ivs(0, 9));
  int ta[64];
  for (int i = 0; i < 64; i++) ta[i] = i * 11 - 30;
  printf("%d %d\n", tri(ta, 8), tri(ta, 0));
  int sa[12];
  for (int i = 0; i < 12; i++) sa[i] = i * i - 7;
  printf("%d %d\n", shifted(sa, 6), shifted(sa, 1));
  return 0;
}
EOF_OPT

cat > "$dir/s9.c" <<'EOF_OPT'
#include <stdio.h>
#include <string.h>

/* Struct values through the optimizer: aggregate parameters, returns and
   calls. A store into a slot followed by an aggregate return of its address
   is live; the aggregate parameter has no destination and must not go. */
struct pt { int x; int y; long z; };
struct big { long a[5]; int tag; };

static struct pt mk(int x, int y) {
  struct pt p;
  p.x = x;
  p.y = y;
  p.z = (long)x * y;
  return p;
}

static int sum_pt(struct pt p, int k) {
  int s = 0;
  for (int i = 0; i < k; i++) {
    struct pt q = mk(p.x + i, p.y - i);
    s += q.x * 3 + q.y + (int)q.z;
  }
  return s + p.x;
}

static struct big fill(long base, int n) {
  struct big b;
  memset(&b, 0, sizeof b);
  for (int i = 0; i < 5; i++) b.a[i] = base + i * n;
  b.tag = n;
  return b;
}

static long consume(struct big b, struct pt p) {
  long t = b.tag;
  for (int i = 0; i < 5; i++) t += b.a[i] * (i + 1);
  return t + p.y + p.z;
}

static struct pt sel(int c, struct pt a, struct pt b) {
  if (c) return a;
  struct pt r = b;
  r.z += 1;
  return r;
}

int main(void) {
  struct pt p = mk(3, 4);
  printf("%d %d %ld\n", p.x, p.y, p.z);
  printf("%d %d\n", sum_pt(p, 6), sum_pt(mk(-2, 5), 0));
  struct big b = fill(100, 7);
  printf("%ld %d\n", b.a[4], b.tag);
  printf("%ld %ld\n", consume(b, p), consume(fill(-1, -2), mk(1, 1)));
  struct pt s1 = sel(1, p, mk(9, 9));
  struct pt s2 = sel(0, p, mk(9, 9));
  printf("%d %ld %d %ld\n", s1.x, s1.z, s2.x, s2.z);
  return 0;
}
EOF_OPT

cat > "$dir/s10.c" <<'EOF_OPT'
#include <stdio.h>
#include <limits.h>

/* Shared widened counter (ir_opt.c iv_widen): many arrays indexed by one
   signed counter in one loop, with the exit test on the counter. */
static long many_arrays(int *a, int *b, int *c, double *d, short *e, int n) {
  long s = 0;
  for (int i = 0; i < n; i++) {
    a[i] = i * 3;
    b[i] = a[i] - b[i];
    c[i] = b[i] ^ (a[i] >> 1);
    d[i] = d[i] * 0.5 + c[i];
    e[i] = (short)(c[i] + i);
    s += e[i] + c[i];
  }
  return s;
}

/* Several loops in one function, each with its own counter and bound. */
static long several_loops(int *x, int n, int m) {
  long acc = 0;
  for (int i = 0; i < n; i++) x[i] = i * i;
  for (int j = 0; j < m; j++) acc += x[j % n] * (long)j;
  for (int k = n - 1; k >= 0; k--) acc ^= (long)x[k] << (k & 7);
  for (int q = 2; q < n; q += 2) acc += x[q] - x[q - 2];
  return acc;
}

/* Bounds near INT_MAX: the counter reaches INT_MAX and stops there. */
static int near_max(int start) {
  int hits = 0;
  int arr[4] = {1, 2, 3, 4};
  for (int i = start; i < INT_MAX; i++) {
    if (i >= INT_MAX - 4) hits += arr[(i - (INT_MAX - 4)) & 3];
    if (i == INT_MAX - 1) hits += 1000;
  }
  return hits;
}

static long near_max_idx(int *x, int start, int end) {
  long s = 0;
  for (int i = start; i <= end; i++) {
    s += x[(i - start) & 7];   /* sext of the counter, in-loop */
    if (i == INT_MAX) break;   /* exit compare with a constant bound */
  }
  return s;
}

/* Zero-trip loops: the test fails on the first check. */
static long zero_trip(int *x, int n) {
  long s = 0;
  for (int i = 0; i < n; i++) s += x[i] + x[i + 1];
  for (int i = INT_MIN; i < n; i += 0) { s += 1; break; }
  for (int i = n; i < n; i++) s += x[i];
  return s;
}

/* Unsigned counters must not be widened through a sign-extension: the
   counter passes 2^31 (as an unsigned value) and the index wraps negative. */
static long unsigned_counter(int *x, unsigned start, unsigned count) {
  long s = 0;
  for (unsigned u = start; u != start + count; u++) s += x[(int)(u & 7u)] + (int)(u >> 28);
  for (unsigned v = 0x7ffffff8u; v < 0x80000008u; v++) s += (int)(v & 3u);
  return s;
}

/* The counter is used after the loop: it must keep its value. */
static int used_after(int *a, int n) {
  int i;
  for (i = 0; i < n; i++) a[i] = i + 1;
  return i * 7 + a[0];
}

/* Counters that are used by an inner loop or a compare with another bound. */
static long mixed_bounds(int *a, int n, int lim) {
  long s = 0;
  for (int i = 0; i < n; i++) {
    a[i] = i;
    if (i == lim) s += 1000;   /* second compare, different bound: no test replacement */
    s += a[i] * (long)i;
  }
  return s;
}

int main(void) {
  int a[64], b[64], c[64], x[64];
  double d[64];
  short e[64];
  for (int i = 0; i < 64; i++) { a[i] = i; b[i] = 64 - i; c[i] = 0; d[i] = i * 0.25; e[i] = 0; x[i] = 0; }
  printf("many %ld\n", many_arrays(a, b, c, d, e, 64));
  printf("many0 %ld\n", many_arrays(a, b, c, d, e, 0));
  printf("loops %ld %ld\n", several_loops(x, 40, 100), several_loops(x, 1, 3));
  printf("max %d %d\n", near_max(INT_MAX - 6), near_max(INT_MAX));
  printf("maxidx %ld\n", near_max_idx(x, INT_MAX - 3, INT_MAX));
  printf("zero %ld %ld\n", zero_trip(x, 0), zero_trip(x, INT_MIN));
  printf("zero2 %ld\n", zero_trip(x, 3));
  printf("unsigned %ld %ld\n", unsigned_counter(x, 0x7ffffff0u, 40u), unsigned_counter(x, 0u, 0u));
  printf("after %d %d\n", used_after(a, 10), used_after(a, 0));
  printf("mixed %ld %ld\n", mixed_bounds(a, 20, 7), mixed_bounds(a, 3, 9));
  for (int i = 0; i < 64; i++) printf("%d%c", a[i] + b[i] + c[i] + e[i], i == 63 ? '\n' : ' ');
  for (int i = 0; i < 64; i += 9) printf("%.3f ", d[i]);
  printf("\n");
  return 0;
}
EOF_OPT

cat > "$dir/s11.c" <<'EOF_OPT'
#include <limits.h>
#include <stdio.h>

/* Algebraic rules (ir_opt.c, B1-B4) and flag reuse (ir_emit_x86_64.c, D).
   The inputs come from arrays the optimizer cannot see into, so every rule
   runs on values, including the edge values 0, -1, the INT64/INT32 limits. */
static long long xs[] = {0, 1, -1, 2, -2, 6, -6, 7, -7, 8, -8, 15, -15,
                         1LL << 40, -(1LL << 40), LLONG_MAX, LLONG_MIN,
                         LLONG_MIN + 1, 0x123456789LL, -0x123456789LL};
static int xi[] = {0, 1, -1, 2, -2, 6, -6, 7, -7, 8, -8, 15, -15,
                   INT_MAX, INT_MIN, INT_MIN + 1, 1 << 30, -(1 << 30)};
static long long zs[] = {0, 3, -3, 4, -4, 5, -5};

int main(void) {
  int nx = (int)(sizeof xs / sizeof xs[0]);
  int ni = (int)(sizeof xi / sizeof xi[0]);
  int nz = (int)(sizeof zs / sizeof zs[0]);
  long long h = 0;
  for (int i = 0; i < nx; i++) {
    long long x = xs[i];
    int y = xi[i % ni];
    /* B1, 64-bit: (x ^ c) < 0 and >= 0 for c >= 0 and c < 0. */
    printf("b1a %d %d %d %d %d %d\n", (x ^ 5LL) < 0, (x ^ 5LL) >= 0,
           (x ^ -5LL) < 0, (x ^ -5LL) >= 0, (x ^ 0LL) < 0, (x ^ LLONG_MIN) >= 0);
    printf("b1b %d %d %d\n", (x ^ LLONG_MAX) < 0, (x ^ LLONG_MIN) < 0,
           (x ^ -1LL) >= 0);
    if ((x ^ 7LL) < 0)
      h += 1;
    if ((x ^ -7LL) >= 0)
      h += 2;
    /* B1, 32-bit. */
    printf("b1c %d %d %d %d %d\n", (y ^ 7) < 0, (y ^ 7) >= 0, (y ^ -7) < 0,
           (y ^ -7) >= 0, (y ^ INT_MIN) < 0);
    printf("b1d %d %d\n", (y ^ INT_MAX) < 0, (y ^ -1) >= 0);
    /* B2: (x != 0) & (x < 0) and the same with the operands swapped; with
       the xor of B1 in between. */
    printf("b2 %d %d %d %d\n", (x != 0) & (x < 0), (x < 0) & (x != 0),
           (x != 0) & ((x ^ 7LL) < 0), ((x ^ 7LL) < 0) & (x != 0));
    printf("b2i %d %d\n", (y != 0) & (y < 0), (y < 0) & (y != 0));
    h += (x != 0) & ((x ^ 7LL) < 0);
    /* B3: b * c for b in {0, 1}: a compare result, a zero or sign
       extension of one, and a non-0/1 control. */
    int b = x > 5;
    int bz = (x & 1) != 0;
    long long c1 = (long long)b * 7;
    long long c2 = (long long)(x != 0) * -3;
    int c3 = b * 100;
    int c4 = (int)(x == 3) * 5;
    unsigned int u1 = (unsigned int)(x > 0) * 9u;
    long long c5 = (long long)bz * 0x123456789LL;
    long long c6 = (long long)b * LLONG_MIN;
    int nb = (y != 0) * 6;      /* 0/1 times a non power of two */
    int ctl = (y & 3) * 7;      /* not 0/1: must stay a multiply */
    printf("b3 %lld %lld %d %d %u %lld %lld %d %d\n", c1, c2, c3, c4, u1, c5, c6,
           nb, ctl);
    /* B4: extensions of 0/1 values. */
    long long e1 = (long long)b;
    unsigned long long e2 = (unsigned long long)(x != 3);
    long long e3 = (long long)(int)(x < 0);
    int e4 = (int)(char)(x > 2);
    printf("b4 %lld %llu %lld %d\n", e1, e2, e3, e4);
    /* D: several compares of the same x with 0 in a row, and an ALU result
       between two of them. */
    int r = (x < 0) + 2 * (x != 0) + 4 * (x >= 0) + 8 * (x > 0);
    int ym = (y >> 2) - 1;   /* no overflow at the limits */
    int s = ym < 0;
    int t = (ym != 0) + 2 * (ym < 0);
    printf("d %d %d %d\n", r, s, t);
    if (x < 0 && x != 0)
      h += 3;
    if (y == 0 || y < 0)
      h += 4;
    h += r + s + t;
  }
  /* Multiplies by 0/1 values with loop-invariant wide constants (ir_opt.c A). */
  for (int i = 0; i < nz; i++) {
    long long z = zs[i];
    long long acc = 0;
    for (int k = 0; k < 9; k++) {
      long long bit = (z + k) > 2;
      acc += bit * 0x7fffffff7LL + ((z ^ k) < 0) * 0x123456789LL;
      acc ^= (z * 0x100000001LL) & 0xffffffffffLL;
    }
    printf("loop %lld\n", acc);
  }
  printf("h %lld\n", h);
  return 0;
}
EOF_OPT

cat > "$dir/s12.c" <<'EOF_OPT'
#include <limits.h>
#include <stdio.h>

/* Products wrap as unsigned, so they are defined at the limits. */
#define MUL(x, k) ((long long)((unsigned long long)(x) * (unsigned long long)(k)))

/* Multiplication by small constants (ir_emit_*.c, C): lea, sub and the
   arm64 shifted-operand forms, with negative and extreme inputs. */
static long long xs[] = {0, 1, -1, 2, -2, 3, -3, 5, -5, 7, -7, 9, -9, 15, -15,
                         1000003, -1000003, LLONG_MAX, LLONG_MIN, LLONG_MIN + 1,
                         0x123456789LL, -0x123456789LL};
static int xi[] = {0, 1, -1, 3, -3, 7, -7, 15, -15, INT_MAX, INT_MIN, 123457,
                   -123457, INT_MIN + 1};

int main(void) {
  int nx = (int)(sizeof xs / sizeof xs[0]);
  int ni = (int)(sizeof xi / sizeof xi[0]);
  for (int i = 0; i < nx; i++) {
    long long x = xs[i];
    printf("%lld %lld %lld %lld %lld %lld %lld %lld %lld %lld\n", MUL(x, 3), MUL(x, 5),
           MUL(x, 7), MUL(x, 9), MUL(x, 15), MUL(x, 17), MUL(x, 31), MUL(x, -3), MUL(x, 33), MUL(x, 2));
    unsigned long long ux = (unsigned long long)x;
    printf("u %llu %llu %llu %llu\n", ux * 3u, ux * 7u, ux * 9u, ux * 15u);
  }
  for (int i = 0; i < ni; i++) {
    int y = xi[i];
    printf("%d %d %d %d %d %d\n", (int)(unsigned)(y * 3u), (int)(unsigned)(y * 5u),
           (int)(unsigned)(y * 7u), (int)(unsigned)(y * 9u), (int)(unsigned)(y * 15u),
           (int)(unsigned)(y * -7u));
    unsigned int uy = (unsigned int)y;
    printf("w %u %u %u\n", uy * 3u, uy * 7u, uy * 15u);
  }
  /* A value multiplied in a loop, with the result feeding back. */
  long long acc = 1;
  for (int k = 0; k < 40; k++) {
    acc = MUL(acc, 7) ^ k;
    acc = MUL(acc, 9) ^ (acc >> 3);
  }
  printf("acc %lld\n", acc);
  return 0;
}
EOF_OPT

# s13: a compare whose result overwrites its own operand (x = x == 0) must not
# leave the flags recorded as describing x for the next branch on x.
cat > "$dir/s13.c" <<'EOF_OPT'
#include <stdio.h>
static int f(int x) {
  int r = 0;
  for (int i = 0; i < 3; i++) {
    x = (x == 0);
    if (x == 0) r += 1; else r += 10;
  }
  return r;
}
static int g(long x) {
  int r = 0;
  for (int i = 0; i < 5; i++) {
    x = (x != 0);
    if (x) r = r * 3 + 1; else r = r * 3 + 2;
    x = (x < 1);
    if (!x) r += 100;
  }
  return r;
}
int main(int argc, char **argv) {
  (void)argv;
  printf("%d %d %d\n", f(argc - 1), f(7), f(-3));
  printf("%d %d %d\n", g(argc - 1), g(5), g(-1));
  return 0;
}
EOF_OPT

# s14: a flag-setting decrement whose result is stored to memory before the
# branch on it. The store is a mov and keeps the flags record, so the branch
# reuses the flags of the decrement: the stored value is the compared vreg
# itself, another value is stored, an immediate 0 is stored, the conditions
# are ==, != and < 0 (which the ALU flags may not serve), and it runs in a loop.
cat > "$dir/s14.c" <<'EOF_OPT'
#include <stdio.h>
#include <limits.h>
static long dec_self(long *p) {
  long n = *p - 1;
  *p = n;                       /* the compared vreg itself is stored */
  if (n == 0) return 100;
  return n;
}
static long dec_other(long *p, long *q) {
  long n = *p - 1;
  *q = n + 7;                   /* a different value is stored */
  if (n == 0) return 1;
  if (n != 0) return 2;
  return 3;
}
static long dec_imm0(long *p) {
  long n = *p - 1;
  *p = 0;                       /* an immediate 0 is stored */
  if (n == 0) return 4;
  return n * 2;
}
static int dec_lt(long *p) {
  long n = *p - 1;
  *p = n;
  if (n < 0) return -1;         /* a condition other than ==/!= */
  if (n >= 0) return 1;
  return 0;
}
static int dec_i32(int *p) {
  int m = *p - 1;
  *p = m;
  if (m == 0) return 7;
  if (m < 0) return 8;
  return 9;
}
static long loop_dec(long *p, int k) {
  long hits = 0;
  for (int i = 0; i < k; i++) {
    long n = *p - 1;
    *p = n;
    if (n == 0) hits += 1;
    if (n < 0) hits += 10;
    if (n != 0) hits += 100;
    *p = n + 1;                 /* restore so the loop keeps counting down */
  }
  return hits;
}
int main(void) {
  /* each call is sequenced before the reads of the value it changes */
  long a = 3, b = 1, c = 0, d = LONG_MIN + 1, q = 0, z = 0, r;
  r = dec_self(&a);   printf("%ld %ld\n", r, a);
  r = dec_self(&b);   printf("%ld %ld\n", r, b);
  r = dec_self(&c);   printf("%ld %ld\n", r, c);
  r = dec_self(&d);   printf("%ld %ld\n", r, d);
  r = dec_other(&a, &q); printf("%ld %ld %ld\n", r, a, q);
  r = dec_other(&c, &q); printf("%ld %ld %ld\n", r, c, q);
  r = dec_imm0(&a);   printf("%ld %ld\n", r, a);
  r = dec_imm0(&b);   printf("%ld %ld\n", r, b);
  a = 3; c = 0; d = LONG_MIN + 1;
  printf("%d ", dec_lt(&a)); printf("%d ", dec_lt(&c)); printf("%d\n", dec_lt(&d));
  printf("%ld\n", z);
  int i1 = 2, i2 = 1, i3 = 0;
  printf("%d %d ", dec_i32(&i1), dec_i32(&i2)); printf("%d\n", dec_i32(&i3));
  long counter = 5;
  r = loop_dec(&counter, 9); printf("%ld %ld\n", r, counter);
  long lc = 0;
  r = loop_dec(&lc, 4); printf("%ld %ld\n", r, lc);
  return 0;
}
EOF_OPT

# s15: loads of static const pointers fold to their target's address.
cat > "$dir/s15.c" <<'EOF_OPT'
#include <stdio.h>
#include <stddef.h>

/* Folded: static T *const p = &target; the load of p becomes &target. */
struct S { int a; long b; int c[3]; };
static struct S st = {1, 2, {3, 4, 5}};
static struct S *const ps = &st;

static int arr[10] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9};
static int *const pa = &arr[3];          /* addend 12 */

static int f(int v) { return v * 3 + 1; }
static int (*const fp)(int) = f;         /* function target */

static long sum_fields(int n) {
  long s = 0;
  for (int i = 0; i < n; i++) {
    ps->a += i;
    ps->b ^= (long)i << 3;
    ps->c[i % 3] += ps->a;
    s += ps->a + ps->b + ps->c[(i + 1) % 3];
  }
  return s;
}

/* Not folded: pointee const, pointer mutable and reassigned at run time. */
static int x = 5, y = 9;
static const int *q = &x;
static void set_q(int which) { q = which ? &y : &x; }

/* Not folded: external (non-static) const pointer. */
int *const ext = &x;

/* Not folded: no initializer (zero), only compared with NULL. */
static int *const z;

/* Not folded: volatile const pointer. */
static int *const volatile vp = &x;

int main(void) {
  printf("sum %ld\n", sum_fields(7));
  printf("st %d %ld %d %d %d\n", st.a, st.b, st.c[0], st.c[1], st.c[2]);

  /* modify st directly: the folded access must see it */
  st.a = 100;
  st.c[2] = -4;
  printf("after direct %d %d\n", ps->a, ps->c[2]);
  ps->b = 77;
  printf("via direct %ld\n", st.b);

  /* addend != 0 and pointer arithmetic through the folded pointer */
  int total = 0;
  for (int i = -3; i < 4; i++) total += pa[i] * (i + 10);
  printf("pa %d %d %d\n", *pa, pa[-3], (int)(pa + 6 - pa));
  printf("total %d\n", total);
  pa[1] = 40;
  printf("arr %d %d\n", arr[4], pa[1]);

  printf("fp %d %d\n", fp(5), fp(-2));

  printf("q %d\n", *q);
  set_q(1);
  printf("q %d\n", *q);
  set_q(0);
  printf("q %d\n", *q);

  printf("ext %d\n", *ext);
  printf("z %d\n", z == NULL);
  printf("vp %d\n", *vp);
  return 0;
}
EOF_OPT

cat > "$dir/s20.c" <<'EOF_OPT'
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>

/* s20: (int) truncation of a 64-bit value whose register the result may share. */
#define NOINL __attribute__((noinline))
static int64_t sink64;
static int sink32;
static int arr[16] = {10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25};

NOINL static int take(int x, int y) { return x * 3 + y; }
NOINL static void dealloc(int64_t *o) { sink64 += *o; *o = 1000; }

typedef struct { int64_t refcnt; int64_t pad; } Obj;

/* Py_DECREF-like: immortal check, then decrement */
NOINL static int decref(Obj *o) {
  if ((int32_t)o->refcnt < 0) return -1;
  else if (--o->refcnt == 0) { dealloc(&o->pad); return 1; }
  return 0;
}

/* s used after d in 64-bit form */
NOINL static int64_t both(int64_t x) {
  int d = (int)x;
  int64_t r = x >> 3;
  return r + d + (d < 0) + (int64_t)(unsigned)d;
}

/* index: the sign extension must come from the 32-bit value */
NOINL static int idx(int64_t x) {
  int i = (int)x;
  return arr[(i & 7) + 4] + (i < 0 ? 100 : 0) + (int)((int64_t)i >> 33 == -1);
}

NOINL static int64_t sext_use(int64_t x) {
  int i = (int)x;
  return (int64_t)i * 2 + (int64_t)(unsigned)i;
}

/* s redefined each iteration while d (from an earlier iteration) lives on */
NOINL static int64_t redef(int64_t a, int n) {
  int64_t s = a;
  int d = 0;
  int64_t acc = 0;
  for (int i = 0; i < n; i++) {
    if (i % 3 == 0) d = (int)s;     /* d set only on some iterations */
    s = s * 6364136223846793005LL + 1442695040888963407LL;
    acc += d ^ (int)(s >> 40);
  }
  return acc + d;
}

/* multi-def source */
NOINL static int multi(int64_t x, int c) {
  int64_t s = x;
  int d = (int)s;
  if (c) s += 0x100000001LL;
  int e = (int)s;
  return d * 7 + e + (int)(s >> 32);
}

NOINL static int cmps(int64_t x) {
  int a = (int)x;
  unsigned u = (unsigned)x;
  int r = 0;
  if (a < 0) r |= 1;
  if (u > 0x7fffffffu) r |= 2;
  if (a == (int)0x80000000u) r |= 4;
  if ((int64_t)a == x) r |= 8;
  if (u < 5u) r |= 16;
  return r;
}

NOINL static int callarg(int64_t x) {
  int a = (int)x;
  return take(a, a >> 1) + take((int)(x >> 32), a);
}

NOINL static int retval(int64_t x) { return (int)(x * 5); }

NOINL static void stor(int *p, int64_t x) { p[0] = (int)x; p[1] = (int)(x >> 16); }

/* register pressure: many live 64-bit values, truncs of them live across calls */
NOINL static int64_t pressure(int64_t *v, int n) {
  int64_t a = v[0], b = v[1], c = v[2], d = v[3], e = v[4], f = v[5], g = v[6], h = v[7];
  int64_t i = v[8], j = v[9], k = v[10], l = v[11], m = v[12], o = v[13];
  int64_t t = 0;
  for (int q = 0; q < n; q++) {
    int ta = (int)a, tb = (int)b, tc = (int)c, td = (int)d, te = (int)e, tf = (int)f;
    a += b ^ q; b += c; c += d; d += e; e += f; f += g; g += h; h += i; i += j; j += k;
    k += l; l += m; m += o; o += a;
    t += ta + tb + tc + td + te + tf + (a >> 7) + (b >> 9) + (c >> 5) + (d >> 3) + (e >> 2) + (f >> 4)
       + (g >> 1) + (h >> 6) + (i >> 8) + (j >> 10) + (k >> 11) + (l >> 12) + (m >> 13) + (o >> 14);
    t += take(ta, tf);
  }
  return t + a + b + c + d + e + f + g + h + i + j + k + l + m + o;
}

int main(void) {
  int64_t xs[] = {0, 1, -1, 0x7fffffffLL, 0x80000000LL, 0xFFFFFFFF80000000LL, 0x1234567800000001LL,
                  (int64_t)0xFFFFFFFF80000000LL, 0x00000001FFFFFFFFLL, (int64_t)0x8000000000000000ULL,
                  0x123456789abcdef0LL, -12345678901234LL};
  int nx = sizeof xs / sizeof xs[0];
  printf("%d %d\n", (int)0xFFFFFFFF80000000L, (int)0x1234567800000001L);
  for (int i = 0; i < nx; i++) {
    int64_t x = xs[i];
    int st[2] = {0, 0};
    stor(st, x);
    printf("%d: %lld %d %lld %lld %d %d %d %d %d %d\n", i, (long long)both(x), idx(x),
           (long long)sext_use(x), (long long)redef(x, 20), multi(x, i & 1), cmps(x), callarg(x),
           retval(x), st[0], st[1]);
  }
  int64_t v[14];
  for (int i = 0; i < 14; i++) v[i] = xs[i % nx] + i * 0x100000001LL;
  printf("%lld\n", (long long)pressure(v, 7));
  Obj o1 = {1, 5}, o2 = {2, 0}, o3 = {0x80000000LL, 0}, o4 = {0x180000000LL, 0};
  int r1 = decref(&o1), r2 = decref(&o2), r3 = decref(&o3), r4 = decref(&o4);
  printf("%d %d %d %d %d %d %d\n", r1, r2, r3, r4, (int)o1.refcnt, (int)o2.refcnt, (int)sink64);
  return 0;
}
EOF_OPT

# s21: the aliased source is evicted by heavier values; every alias must be placed again.
cat > "$dir/s21.c" <<'EOF_OPT'
#include <stdio.h>
#include <stdint.h>
volatile int64_t in[64]; __attribute__((noinline)) int tk(int x){return x*3+1;}

__attribute__((noinline)) int64_t ev(int n) {
  int64_t s0 = in[0] * 3;
  int64_t s1 = in[1] * 4;
  int64_t s2 = in[2] * 5;
  int64_t s3 = in[3] * 6;
  int64_t s4 = in[4] * 7;
  int64_t s5 = in[5] * 8;
  int64_t s6 = in[6] * 9;
  int64_t s7 = in[7] * 10;
  int64_t s8 = in[8] * 11;
  int64_t s9 = in[9] * 12;
  int64_t s10 = in[10] * 13;
  int64_t s11 = in[11] * 14;
  int64_t s12 = in[12] * 15;
  int64_t s13 = in[13] * 16;
  int d0 = (int)s0;
  int d1 = (int)s1;
  int d2 = (int)s2;
  int d3 = (int)s3;
  int d4 = (int)s4;
  int d5 = (int)s5;
  int d6 = (int)s6;
  int d7 = (int)s7;
  int d8 = (int)s8;
  int d9 = (int)s9;
  int d10 = (int)s10;
  int d11 = (int)s11;
  int d12 = (int)s12;
  int d13 = (int)s13;
  int64_t h[12]; for (int i = 0; i < 12; i++) h[i] = in[20 + i];
  int64_t t = 0;
  for (int q = 0; q < n; q++) {
    h[0] += h[1] ^ q; h[1] += h[2] ^ q; h[2] += h[3] ^ q; h[3] += h[4] ^ q; h[4] += h[5] ^ q; h[5] += h[6] ^ q; h[6] += h[7] ^ q; h[7] += h[8] ^ q; h[8] += h[9] ^ q; h[9] += h[10] ^ q; h[10] += h[11] ^ q; h[11] += h[0] ^ q;
    t += (h[0] >> 1) + (h[1] >> 2) + (h[2] >> 3) + (h[3] >> 4) + (h[4] >> 5) + (h[5] >> 6) + (h[6] >> 7) + (h[7] >> 1) + (h[8] >> 2) + (h[9] >> 3) + (h[10] >> 4) + (h[11] >> 5);
  }
  int64_t r = t;
  r += (d0 < 0) + tk(d0) * 1;
  r += (d1 < 0) + tk(d1) * 2;
  r += (d2 < 0) + tk(d2) * 3;
  r += (d3 < 0) + tk(d3) * 4;
  r += (d4 < 0) + tk(d4) * 5;
  r += (d5 < 0) + tk(d5) * 6;
  r += (d6 < 0) + tk(d6) * 7;
  r += (d7 < 0) + tk(d7) * 8;
  r += (d8 < 0) + tk(d8) * 9;
  r += (d9 < 0) + tk(d9) * 10;
  r += (d10 < 0) + tk(d10) * 11;
  r += (d11 < 0) + tk(d11) * 12;
  r += (d12 < 0) + tk(d12) * 13;
  r += (d13 < 0) + tk(d13) * 14;
  r += (s0 >> 1);
  r += (s1 >> 2);
  r += (s2 >> 3);
  r += (s3 >> 4);
  r += (s4 >> 5);
  r += (s5 >> 1);
  r += (s6 >> 2);
  r += (s7 >> 3);
  r += (s8 >> 4);
  r += (s9 >> 5);
  r += (s10 >> 1);
  r += (s11 >> 2);
  r += (s12 >> 3);
  r += (s13 >> 4);
  return r;
}
int main(void){ for (int i=0;i<64;i++) in[i] = (i*0x9E3779B97F4A7C15ULL) ^ (i&1 ? 0xFFFFFFFF00000000ULL:0x12345678ULL);
 printf("%lld %lld\n",(long long)ev(5),(long long)ev(0)); return 0; }
EOF_OPT

cat > "$dir/s30.c" <<'EOF_OPT'
#include <stdio.h>
#include <stdlib.h>

/* Dominator-scoped value numbering and redundant-branch folding (s30). */
typedef struct { void *type; long size; } Obj;
static int T1, T2;
static void *TP1 = &T1, *TP2 = &T2;

/* duplicate pure expressions: straight line, dominated block, siblings */
__attribute__((noinline)) static long dup_straight(long a, long b) {
  long x = a * b + 3, y = b * a + 3, z = (a ^ b) + (b ^ a);
  return x * 1000 + y * 10 + z;
}
__attribute__((noinline)) static long dup_dominated(long a, long b, int c) {
  long t = a * 7 + b;
  long r = 0;
  if (c) {
    long u = a * 7 + b;      /* dominated duplicate */
    r = u + t;
    if (c > 5) { long v = (a * 7 + b) ^ 0x55; r += v; }
  }
  return r + t;
}
__attribute__((noinline)) static long siblings(long a, long b, int c) {
  long r;
  if (c) r = (a - b) * 3; else r = (a - b) * 5;   /* never merged across */
  return r + (a - b);
}
/* locals reassigned between the two computations */
__attribute__((noinline)) static long reassigned(long a, long b, int c) {
  long x = a;
  long p = x * b + 1;
  if (c) x = a + 100;
  long q = x * b + 1;      /* x differs when c: must not be merged with p */
  return p * 7 + q;
}
__attribute__((noinline)) static long reassigned2(long a, long b) {
  long s = 0, i = a;
  long first = i + b;
  i = i * 2;
  long second = i + b;
  s = first * 3 + second;
  i = i - 5;
  return s + (i + b);
}
/* a variable redefined each iteration, expression computed twice per iteration */
__attribute__((noinline)) static long loop_redef(long n, long k) {
  long s = 0, x = k;
  for (long i = 0; i < n; i++) {
    x = x * 3 + i;
    long a = x * 5 + k;
    s += a;
    long b = x * 5 + k;      /* same iteration, same x: equal to a */
    s ^= b;
    x ^= 0x1234;
    long c = x * 5 + k;      /* x changed: not equal to a */
    s += c;
  }
  return s;
}
__attribute__((noinline)) static long loop_invariant(long n, long a, long b) {
  long s = 0;
  for (long i = 0; i < n; i++) {
    long u = a * b + i, v = a * b + i;
    s += u ^ v;
    s += (u << 1) - v;
  }
  return s;
}
/* repeated type checks */
__attribute__((noinline)) static long then_check(Obj *x, int c) {
  long r = 0;
  if (x->type == TP1) {
    r += 1;
    if (x->type == TP1) r += 10;      /* folds */
    else r += 1000;
    if (c) { if (x->type != TP1) r += 100000; else r += 100; }
  } else {
    if (x->type == TP1) r += 7777;    /* dead: folds the other way */
    else r += 5;
  }
  return r;
}
__attribute__((noinline)) static long join_check(Obj *x, int c) {
  long r = 0;
  if (c) r += 1; else r += 2;
  if (x->type == TP1) r += 10;
  if (c > 3) { r *= 3; }
  if (x->type == TP1) r += 100;       /* join: not a dominated edge */
  return r;
}
__attribute__((noinline)) static long diamond_check(long a, long b, int c) {
  long r = 0;
  if (a < b) {
    r += 1;
    if (c) r += 2; else r += 4;
  } else {
    r += 8;
  }
  if (a < b) r += 16;                 /* join after both arms: stays */
  else r += 32;
  return r;
}
/* a check whose operand is reassigned between the two branches */
__attribute__((noinline)) static long reassigned_check(long a, long b, int c) {
  long x = a, r = 0;
  if (x < b) {
    r += 1;
    if (c) x = b + 10;
    if (x < b) r += 2; else r += 4;   /* x changed when c: must stay */
  }
  return r;
}
__attribute__((noinline)) static long loop_check(long n, long lim) {
  long r = 0, x = 0;
  for (long i = 0; i < n; i++) {
    if (x < lim) {
      x += 3;
      if (x < lim) r += 1; else r += 100;   /* x was redefined: must stay */
    } else {
      if (x < lim) r += 10000; else r += 2;
    }
  }
  return r;
}
/* x*x on a Python-like object: type pointer + size field, compact-int check */
__attribute__((noinline)) static long pymul(Obj *a, Obj *b) {
  if (a->type != TP1 || b->type != TP1) return -1;
  long sa = a->size, sb = b->size;
  if ((unsigned long)(sa + 4) > 8 || (unsigned long)(sb + 4) > 8) return -2;
  if (sa == 0 || sb == 0) return 0;
  long sign = (sa < 0) != (sb < 0);
  long ua = sa < 0 ? -sa : sa, ub = sb < 0 ? -sb : sb;
  long p = ua * ub;
  return sign ? -p : p;
}
__attribute__((noinline)) static long unsigned_signed(unsigned a, int b) {
  unsigned u = a * 3u; int s = (int)(a * 3u);
  return (long)(u / 7u) + s + (a < 5u) + ((int)a < 5) + (a * 3u < 100u);
}

int main(void) {
  Obj a = {&T1, 5}, b = {&T1, -3}, c = {&T2, 9}, z = {&T1, 0}, big = {&T1, 100};
  Obj *objs[5] = {&a, &b, &c, &z, &big};
  long h = 0;
  for (long i = -3; i < 4; i++)
    for (long j = -2; j < 5; j++) {
      printf("%ld %ld %ld %ld %ld %ld\n", dup_straight(i, j), dup_dominated(i, j, (int)(i + j)),
             siblings(i, j, (int)i), reassigned(i, j, (int)j), reassigned2(i, j), loop_redef(i + 4, j));
      printf("%ld %ld %ld %ld\n", loop_invariant(i + 4, i, j), diamond_check(i, j, (int)i),
             reassigned_check(i, j, (int)(i & 1)), loop_check(i + 5, j));
    }
  for (int i = 0; i < 5; i++) {
    printf("%ld %ld %ld %ld\n", then_check(objs[i], i & 1), join_check(objs[i], i), join_check(objs[i], 0),
           then_check(objs[i], 1));
    for (int j = 0; j < 5; j++) printf("%ld ", pymul(objs[i], objs[j]));
    printf("%ld\n", pymul(objs[i], objs[i]));
  }
  for (unsigned i = 0; i < 20; i += 3)
    printf("%ld ", unsigned_signed(i * 0x30000000u, (int)i - 4));
  printf("\n");
  return 0;
}
EOF_OPT

# s40..s45: a dereferenced pointer is non-null (IR-level null-check elimination).
cat > "$dir/s40.c" <<'EOF_OPT'
#include <stdio.h>
#include <stdlib.h>
struct o { long rc; long tag; struct o *next; };
typedef struct o *(*getter)(struct o **, long);
__attribute__((noinline)) static struct o *get(struct o **a, long i) { return a[i]; }
static struct o *(*volatile gp)(struct o **, long) = get;

/* deref then check, same block and dominated block */
__attribute__((noinline)) long same_block(struct o *p, long x) {
  p->rc++;
  if (p == 0) return -1;      /* folded: p was dereferenced */
  return p->rc + x;
}
__attribute__((noinline)) long dominated(struct o *p, long x) {
  long r = p->tag;
  if (x > 3) { if (!p) return -2; r += 100; }
  else { if (p != 0) r += 7; else r = -3; }
  return r + x;
}
/* deref in one branch only: the check after the join must stay */
__attribute__((noinline)) long join_check(struct o *p, int c) {
  long r = 0;
  if (c) r += p->rc;
  if (!p) return -1;
  return r + 1;
}
/* deref in a sibling branch proves nothing for the other */
__attribute__((noinline)) long sibling(struct o *p, int c) {
  if (c) return p->tag;
  if (p == 0) return -5;
  return 9;
}
/* p reassigned between deref and check */
__attribute__((noinline)) long reassigned(struct o *p, struct o *q) {
  long r = p->rc;
  p = q;
  if (!p) return r - 1000;
  return r + p->rc;
}
/* NULL set at the end of an iteration, checked at the top */
__attribute__((noinline)) long walk(struct o *p) {
  long s = 0;
  for (int i = 0; i < 10; i++) {
    if (!p) { s += 1000; break; }
    s += p->rc;
    p = p->next;                 /* may be NULL: the check at the top stays */
  }
  return s;
}
__attribute__((noinline)) long walk2(struct o *p) {
  long s = 0;
  while (p) { s += p->rc; p->tag++; if (p == 0) s += 77777; p = p->next; }
  return s;
}
/* volatile access is not a proof */
__attribute__((noinline)) long vol(struct o *p) {
  long r = *(volatile long *)p;
  if (p == 0) return -1;
  return r;
}
/* copies of the pointer */
__attribute__((noinline)) long copy_chk(struct o *p) {
  struct o *q = p;
  q->rc += 2;
  if (p == 0) return -7;
  if (q == 0) return -8;
  return p->rc;
}
/* Py_INCREF/Py_DECREF style */
#define INCREF(x) ((x)->rc++)
#define DECREF(x) do { if (--(x)->rc == 0) { dealloc_count++; } } while (0)
static long dealloc_count;
__attribute__((noinline)) long listloop(struct o **items, long n) {
  long s = 0;
  for (long i = 0; i < n; i++) {
    struct o *it = gp(items, i);
    INCREF(it);
    if (it == NULL) { s -= 5000; continue; }
    s += it->tag;
    DECREF(it);
  }
  return s;
}
int main(void) {
  struct o a = {1, 10, 0}, b = {2, 20, &a}, c = {3, 30, &b};
  struct o *arr[4] = {&a, &b, &c, &a};
  for (long x = 0; x < 6; x++) {
    long r1 = same_block(&a, x), r2 = dominated(&b, x), r3 = join_check(&c, (int)x & 1);
    printf("%ld %ld %ld\n", r1, r2, r3);
    r1 = join_check(0, 0); r2 = sibling(0, 0); r3 = sibling(&a, (int)x & 1);
    printf("%ld %ld %ld\n", r1, r2, r3);
    r1 = reassigned(&a, 0); r2 = reassigned(&b, &c); r3 = walk(&c);
    printf("%ld %ld %ld\n", r1, r2, r3);
    r1 = walk(0); r2 = walk2(&c); r3 = vol(&b); long r4 = copy_chk(&c);
    printf("%ld %ld %ld %ld\n", r1, r2, r3, r4);
  }
  long ll = listloop(arr, 4);
  printf("%ld %ld %ld\n", ll, a.rc, dealloc_count);
  return 0;
}
EOF_OPT

# s41: a base that is constant zero is never taken as a proof of non-null.
cat > "$dir/s41.c" <<'EOF_OPT'
#include <stdio.h>
__attribute__((noinline)) long const_base(long off) {
  long base = 0;
  long r = 0;
  if (off < 0) {                       /* never taken: avoids a real access */
    r = *(volatile char *)(base + off);
    if (base == 0) r += 5;             /* base is the constant 0 */
  }
  if (base == 0) r += 11;
  return r;
}
__attribute__((noinline)) long int_base(long x, long off) {
  long r = 0;
  if (off < 0) r = *(volatile char *)(x + off);
  if (x == 0) r += 13;
  return r;
}
int main(void) {
  printf("%ld %ld %ld\n", const_base(3), const_base(100), int_base(0, 4));
  printf("%ld\n", int_base(8, 1));
  return 0;
}
EOF_OPT

# s42: non-null through a join of per-path dereferences (a multi-definition
# pointer picked from one of two arrays), and the paths where it must not fold.
cat > "$dir/s42.c" <<'EOF_OPT'
#include <stdio.h>
struct o { long rc; long tag; };
__attribute__((noinline)) long pick(struct o **a, struct o **b, long i, int w) {
  struct o *it;
  if (w) { it = a[i]; it->rc++; } else { it = b[i]; it->rc += 2; }
  if (it == 0) return -1;            /* folded: both paths dereferenced it */
  return it->tag;
}
/* one path does not dereference: the check stays and must see the NULL */
__attribute__((noinline)) long pick1(struct o **a, struct o **b, long i, int w) {
  struct o *it;
  if (w) { it = a[i]; it->rc++; } else { it = b[i]; }
  if (it == 0) return -1;
  return it->tag;
}
/* loop-carried: the pointer is advanced after the check */
__attribute__((noinline)) long chain(struct o **a, long n) {
  long s = 0;
  struct o *it = a[0];
  for (long i = 0; i < n; i++) {
    if (it == 0) { s += 1000; it = a[i]; continue; }
    s += it->tag;
    it = a[i + 1];
  }
  return s;
}
int main(void) {
  struct o x = {1, 10}, y = {2, 20};
  struct o *A[4] = {&x, &y, 0, &x}, *B[4] = {&y, 0, &x, &y};
  long r;
  for (int w = 0; w < 2; w++)
    for (long i = 0; i < 4; i++) {
      struct o *e = (w ? A : B)[i];
      r = e ? pick(A, B, i, w) : -99;      /* pick dereferences on both paths */
      printf("%ld ", r);
      r = (w && !e) ? -98 : pick1(A, B, i, w);   /* pick1 may see a NULL on the w == 0 path */
      printf("%ld\n", r);
    }
  r = chain(A, 3);
  printf("%ld %ld %ld\n", r, x.rc, y.rc);
  return 0;
}
EOF_OPT

# s50, s52: rematerialization (src/ir_regalloc.c compute_remat). s51 and s53 are
# the same programs compiled with -fPIC. Also checked against gcc and, on x86_64,
# for the compare against a GOT entry and as a shared object loaded with dlopen.
cat > "$dir/s50.c" <<'EOF_OPT'
#include <stdio.h>
#include <stdint.h>
#include <string.h>

/* s50: rematerialization. Loop-invariant constants and symbol addresses
   (extern-binding: through the GOT; static: pc-relative; frame slots) that
   are live across calls and loops under register pressure, read as compare
   operands, call arguments (also in a permuted parallel move), store values,
   address bases and ALU operands. */
#define NOINL __attribute__((noinline))

long g0, g1, g2, g3, g4, g5, g6, g7, g8, g9, g10, g11;
long garr[16];
static long sl0, sl1, sl2, sl3, sl4, sl5;
static long sarr[16];
static volatile long vsink;

/* Maps the address of a known symbol to a small id (output must not depend on
   where the symbols live); other values pass through. */
NOINL long red(long v) {
  long *k[] = {&g0, &g1, &g2, &g3, &g4, &g5, &g6, &g7, &g8, &g9, &g10, &g11, &sl0, &sl1, &sl2,
               &sl3, &sl4, &sl5, &garr[3], &garr[2], &garr[7], &sarr[5], &sarr[1], &sarr[9]};
  for (int i = 0; i < 24; i++)
    if (v == (long)k[i]) return -1000 - i;
  return v;
}
NOINL long note(long v) { v = red(v); vsink += v; return v; }
NOINL long add3(long a, long b, long c) { a = red(a); b = red(b); c = red(c); return a * 3 + b * 5 + c * 7; }
NOINL long add6(long a, long b, long c, long d, long e, long f) {
  a = red(a); b = red(b); c = red(c); d = red(d); e = red(e); f = red(f);
  return a + 2 * b + 3 * c + 5 * d + 7 * e + 11 * f;
}
NOINL long add8(long a, long b, long c, long d, long e, long f, long g, long h) {
  a = red(a); b = red(b); c = red(c); d = red(d); e = red(e); f = red(f); g = red(g); h = red(h);
  return a + 2 * b + 3 * c + 5 * d + 7 * e + 11 * f + 13 * g + 17 * h;
}
NOINL long ptr_val(void *p) { return (long)(p != 0) + (red((long)p) & 1); }

static long *tbl[24];

/* pointer compares against many symbol addresses, with a call in the loop */
NOINL long match_many(int n) {
  long s = 0;
  for (int i = 0; i < n; i++) {
    long *q = tbl[i % 24];
    if (q == &g0) s += 1;
    else if (q == &g1) s += 2;
    else if (q == &g2) s += 3;
    else if (q == &g3) s += 4;
    else if (q == &g4) s += 5;
    else if (q == &g5) s += 6;
    else if (q == &sl0) s += 7;
    else if (q == &sl1) s += 8;
    else if (q == &sl2) s += 9;
    else if (q == &g6) s += 10;
    else if (q == &g7) s += 11;
    else if (q == &g8) s += 12;
    else if (q == &sl3) s += 13;
    else if (q == &g9) s += 14;
    else if (q == &g10) s += 15;
    else if (q == &sl4) s += 16;
    else if (q == &g11) s += 17;
    else if (q == &sl5) s += 18;
    else s += 100;
    s += note(s & 3);
  }
  return s;
}

/* constants and addresses as arguments of calls, some permuted: the
   incoming arguments sit in argument registers that the setup overwrites */
NOINL long args_perm(long a, long b, long c, long d, long e, long f, int n) {
  long s = 0;
  for (int i = 0; i < n; i++) {
    s += add6(f, e, d, c, b, a);
    s += add6((long)&g1, 0x123456789abcdefL, (long)&sl1, a, (long)&g2, b);
    s += add6(1000003, f, (long)&garr[3], 77, e, (long)&sarr[5]);
    s += add8(a, (long)&g3, c, 99, e, (long)&sl2, 0x7fffffffffffL, i);
    s += note(s);
    a += 3; b ^= i; c -= 2; d += s & 7; e += 1; f ^= 5;
  }
  return s;
}

/* store values and address bases */
NOINL long store_many(int n) {
  long s = 0;
  long loc[8];
  for (int i = 0; i < n; i++) {
    tbl[0] = &g0; tbl[1] = &g1; tbl[2] = &g2; tbl[3] = &sl0; tbl[4] = &sl1; tbl[5] = &sl2;
    tbl[6] = &garr[7]; tbl[7] = &sarr[9]; tbl[8] = (long *)0x1234567890L; tbl[9] = (long *)77;
    loc[0] = 0x1111111111L; loc[1] = i; loc[2] = (long)&loc[5]; loc[3] = 31337;
    loc[4] = (long)&g4; loc[5] = (long)&sl3; loc[6] = -5; loc[7] = 0x7fffffff;
    for (int k = 0; k < 10; k++) s += (long)tbl[k] != 0;
    for (int k = 0; k < 8; k++)
      if (k != 2 && k != 4 && k != 5) s ^= loc[k] + k;
    s += (loc[2] == (long)&loc[5]) + 2 * (loc[4] == (long)&g4) + 4 * (loc[5] == (long)&sl3);
    s += note(s & 1);
    garr[i & 15] = 5; sarr[(i + 3) & 15] = 0x99999999999L; g5 = i;
  }
  return s + g5 + garr[1] + sarr[2];
}

/* constants in ALU ops: k - x, x - k, x + k, and/or/xor, big and small */
NOINL long alu_many(long x0, int n) {
  uint64_t x = x0, s = 0;
  for (int i = 0; i < n; i++) {
    uint64_t y = x + i;
    s += 1000 - y;
    s += 0x123456789UL - y;
    s ^= y + 0x7fffffffUL;
    s += y & 0xff00ff;
    s |= (y ^ 0x5555555555UL) & 0xf0f0f;
    s -= 12345 - (y >> 1);
    s += note((long)s) & 1;
    x = x * 3 + 1;
  }
  return (long)s;
}

NOINL int alu32(int x0, int n) {
  uint32_t x = x0, s = 0;
  for (int i = 0; i < n; i++) {
    uint32_t y = x + i;
    s += 100 - y;
    s ^= y + 0x12345;
    s += -7 - ((int)y >> 1);
    s += (uint32_t)note((int)s) & 1;
    x = x * 5 + 3;
  }
  return (int)s;
}

/* high pressure: 14 invariants live across the loop and a call */
NOINL long pressure(long *a, int n) {
  uint64_t k0 = 0x100000001UL, k1 = 3, k2 = 0x7fffffffffffUL, k3 = -9, k4 = 0x55aa55aa55UL, k5 = 17;
  long p0 = (long)&g0, p1 = (long)&g1, p2 = (long)&sl0, p3 = (long)&garr[2], p4 = (long)&sarr[1];
  uint64_t s = 0, t = 1, u = 2;
  for (int i = 0; i < n; i++) {
    uint64_t v = (uint64_t)red(a[i]);
    s += v * k1 + k0 - k3;
    t ^= (v ^ k4) + k5;
    u += (uint64_t)(a[i] == p0) + (a[i] == p1) + (a[i] == p2) + (a[i] == p3) + (a[i] == p4);
    u += k2 & v;
    s += note((long)(t & 7)) + ptr_val((void *)p3) + ptr_val((void *)p4);
    if (v > k2) s -= k0;
  }
  return (long)(s + t * 3 + u);
}

/* frame-slot addresses: a local used as the base of several accesses */
NOINL long frame_addr(int n) {
  long buf[6];
  long s = 0;
  memset(buf, 0, sizeof buf);
  for (int i = 0; i < n; i++) {
    long *p = buf;
    p[0] += i; p[1] += 2 * i; p[2] ^= i; p[5] = p[0] + p[1];
    s += note(p[5] & 3) + add3((long)p == (long)buf, p[2], p[5]);
    s += ptr_val(p) + (p[1] > 0);
  }
  return s + buf[0] + buf[1] + buf[2] + buf[5];
}

/* function addresses */
typedef long (*fn1)(long);
NOINL long fn_ptrs(int n) {
  fn1 f = note;
  long s = 0;
  for (int i = 0; i < n; i++) {
    fn1 g = i & 1 ? note : (fn1)ptr_val;
    s += f(i) + g(i) + (f == note) + (g == (fn1)ptr_val);
  }
  return s;
}

int main(void) {
  long *all[] = {&g0, &g1, &g2, &g3, &g4, &g5, &sl0, &sl1, &sl2, &g6, &g7, &g8,
                 &sl3, &g9, &g10, &sl4, &g11, &sl5, 0, 0, 0, 0, 0, 0};
  for (int i = 0; i < 24; i++) tbl[i] = all[i];
  printf("%ld\n", match_many(200));
  printf("%ld\n", args_perm(1, 2, 3, 4, 5, 6, 40));
  printf("%ld\n", store_many(30));
  printf("%ld %ld\n", alu_many(3, 50), alu_many(-100000, 60));
  printf("%d %d\n", alu32(7, 60), alu32(-2000000000, 40));
  long a[40];
  for (int i = 0; i < 40; i++) a[i] = (i % 7 == 0) ? (long)&g0 : (i % 5 == 0) ? (long)&sl0 : i * 1234567L - 20;
  a[3] = 0x7fffffffffffL + 5;
  a[4] = (long)&garr[2];
  a[6] = (long)&sarr[1];
  a[8] = (long)&g1;
  printf("%d\n", (int)pressure(a, 40));
  printf("%ld\n", frame_addr(25));
  printf("%ld\n", fn_ptrs(11));
  return 0;
}
EOF_OPT
cat > "$dir/s52.c" <<'EOF_OPT'
#include <stdio.h>
#include <stdint.h>

/* s52: rematerialized 32-bit and negative constants and address copies:
   conditional copies, narrow compares, mixed-width call arguments that are
   permuted from the incoming argument registers, stores of constants. */
#define NOINL __attribute__((noinline))
static volatile long vsink;
long ga[8], gb[8];
static int sa[8];
static unsigned char sc[16];

NOINL long note(long v) { vsink += v; return v; }
NOINL int mix6(int a, long b, int c, long d, int e, long f) {
  return a * 3 + (int)(b * 5) + c * 7 + (int)(d * 11) + e * 13 + (int)(f * 17);
}
NOINL long mix8(long a, int b, long c, int d, long e, int f, long g, int h) {
  return a + 2L * b + 3 * c + 5L * d + 7 * e + 11L * f + 13 * g + 17L * h;
}
NOINL long where(const void *p) {
  if (p == (void *)&ga[2]) return 1;
  if (p == (void *)&gb[3]) return 2;
  if (p == (void *)&sa[1]) return 3;
  if (p == (void *)&sc[5]) return 4;
  return 0;
}

/* the incoming registers are the arguments in another order, plus constants */
NOINL long permute(int a, long b, int c, long d, int e, long f, int n) {
  long s = 0;
  const int K1 = -123456, K2 = 0x7ffffff0, K3 = 41;
  const long L1 = -0x123456789abL, L2 = 5000000000L;
  for (int i = 0; i < n; i++) {
    s += mix6(e, f, a, b, c, d);
    s += mix6(K1, L1, e, d, K2, b);
    s += mix6(c, L2, K3, f, a, d);
    s += mix8(L1, K3, f, e, L2, a, d, K1);
    s += mix8(b, K2, L2, K1, a, c, L1, i);
    s += note(s) & 3;
    a += K3; b -= i; c ^= K2; d += a; e -= 1; f += c;
  }
  return s;
}

/* conditional copies of constants and addresses (multiple definitions) */
NOINL long cond_copy(int n) {
  long s = 0;
  long *p = &ga[0];
  int k = 7;
  for (int i = 0; i < n; i++) {
    if (i % 3 == 0) { p = &gb[1]; k = -9; }
    else if (i % 3 == 1) { p = &ga[2]; k = 100000; }
    s += where(p) * k + (p == &ga[2]) + 2 * (p == &gb[1]);
    s += note(k) & 7;
  }
  return s;
}

/* narrow compares, switch-like chains against many constants */
NOINL int narrow(int x, int n) {
  int s = 0;
  for (int i = 0; i < n; i++) {
    int y = (x + i) & 0xffff;
    if (y == 1000) s += 1;
    else if (y == 40000) s += 2;
    else if ((short)y == -5) s += 3;
    else if ((signed char)y == -3) s += 4;
    else if (y > 0x7000) s += 5;
    else if (y < 0x10) s += 6;
    s += (int)note(s) & 1;
    x = x * 7 + 11;
  }
  return s;
}

/* stores of constants and addresses to arrays and through pointers */
NOINL long stores(int n) {
  long s = 0;
  for (int i = 0; i < n; i++) {
    sa[i & 7] = -77777; sa[(i + 1) & 7] = 0x12345678;
    sc[i & 15] = 'x'; sc[(i + 5) & 15] = (char)200;
    ga[(i + 2) & 7] = 0x1234567890abcL; gb[i & 7] = -1;
    ga[(i + 3) & 7] = (long)&gb[2]; gb[(i + 4) & 7] = (long)&sa[0];
    s += sa[i & 7] + sc[(i + 5) & 15] + (ga[(i + 3) & 7] == (long)&gb[2]) + (gb[(i + 4) & 7] == (long)&sa[0]);
    s += note(s) & 1;
  }
  return s + (ga[2] == (long)&gb[2]) + 2 * (gb[0] == -1) + (ga[1] == 0x1234567890abcL);
}

int main(void) {
  printf("%ld\n", permute(1, 2, 3, 4, 5, 6, 30));
  printf("%ld\n", permute(-5, 100000, 7, -3, 99, 1L << 40, 25));
  printf("%ld\n", cond_copy(60));
  printf("%d %d\n", narrow(3, 200), narrow(-70000, 150));
  printf("%ld\n", stores(40));
  return 0;
}
EOF_OPT
cp "$dir/s50.c" "$dir/s51.c"
cp "$dir/s52.c" "$dir/s53.c"

# s60: a store whose value and index are both spilled in a large frame (arm64:
# a load at a frame offset outside the immediate forms used x17 as its address
# temporary while x17 held the store's index). Generated by a random program
# generator; it crashed at -O1 and -O2 on aarch64 before the fix.
cat > "$dir/s60.c" <<'EOF_OPT'
#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#define NI __attribute__((noinline))
long pq[8]; long ga[16]; long gb[16]; int gi[16]; signed char gc[64]; long sl[16]; static int sia[16];
extern long xa[16]; extern int xi[16]; extern long xf(long,long,long,long,long,long,long,long,long);
extern long xv(long,...);
long __attribute__((weak)) wk[4]; long __attribute__((weak)) wku; extern long __attribute__((weak)) wkn;
long __attribute__((visibility("hidden"))) hid[8]; __thread long tl[4];
typedef struct {long a,b,c;} S3; typedef struct {long a,b;} S2; typedef struct{double d; long l;} SD;
long *locp; long f9(long,long,long,long,long,long,long,long,long);
long nz(long x){ long *t[]={ga,gb,sl,xa,hid,wk,locp}; for(int k=0;k<7;k++){ long d=x-(long)t[k]; if(d>=0&&d<128) return 1000000L*(k+1)+d;} if(x==(long)gi) return 9000000; if(x==(long)&wku) return 9100000; if(x==(long)&wkn) return 9200000; if(x==(long)f9) return 9300000; if(x==(long)&gc[0]) return 9400000; if(x>=(long)gi&&x<(long)gi+64) return 9500000+x-(long)gi; if(x==(long)&xf) return 9600000; return x; }
NI long note(long x){ static long st; st=st*31+x; return st; }
NI long f9(long a,long b,long c,long d,long e,long f,long g,long h,long i){a=nz(a);b=nz(b);c=nz(c);d=nz(d);e=nz(e);f=nz(f);g=nz(g);h=nz(h);i=nz(i);return a+b*3+c*5+d*7+e*11+f*13+g*17+h*19+i*23;}
NI long fs3(S3 s,long a,long b,long c,long d,long e,long f,long g){return nz(s.a)*3+nz(s.b)*5+nz(s.c)*7+nz(a)+nz(b)+nz(c)+nz(d)+nz(e)+nz(f)+nz(g);}
NI long fs2(long a,S2 s,long b,long c,long d,long e,long f){return nz(s.a)*3+nz(s.b)*5+nz(a)+nz(b)+nz(c)+nz(d)+nz(e)+nz(f);}
NI long fv(long n,...){va_list ap;va_start(ap,n);long s=0;for(long i=0;i<n;i++)s=s*7+nz(va_arg(ap,long));va_end(ap);return s;}
NI long fp1(long *p,long k,long *q){return (long)(p!=0)*5+nz(k)+(q?q[0]:9);}
NI long ffp(double d,long a,long b){return (long)(d*3)+nz(a)+nz(b);}
NI long cmpp(long *p, long *q){return p==q;}
long (*fpp)(long,long,long,long,long,long,long,long,long)=f9;
NI long h(long n){
 long a0=note(0)+-2147483649L;
 long a1=note(1)+9223372036854775807L;
 long a2=note(2)+(-9223372036854775807L-1);
 long a3=note(3)+-2147483649L;
 long a4=note(4)+1L;
 long a5=note(5)+4294967295L;
 long a6=note(6)+65536L;
 long a7=note(7)+-92942073852L;
 long a8=note(8)+-493377795619L;
 long a9=note(9)+4294967295L;
 long a10=note(10)+-100000L;
 long a11=note(11)+(-9223372036854775807L-1);
 long a12=note(12)+1L;
 long a13=note(13)+603067498947L;
 long r=0; S3 s3; S2 s2; SD sd; long loc[8]; int li[8]; memset(loc,0,sizeof loc); memset(li,0,sizeof li); memset(&s3,0,sizeof s3); memset(&s2,0,sizeof s2); locp=loc; long *p0=&wku,*p1=&hid[1],*p2=&xa[2],*p3=&xa[2];
 s2.a=(long)&sl[11];s2.b=(long)&hid[3]; a13 += fs2(a1,s2,-872190662616L,a6,(long)&xa[8],4294967296L,a2);
 a8 += note((-337792978874L - -677307205079L));
 gc[a1 & 31] = 69;
 a4 ^= xf(-100000L,a9,1041397554610L,(long)&gi[5],a8,(long)&ga[5],(long)&ga[14],(long)&ga[13],a13);
 a9 = 81985529216486895L;
 a11 = f9(a9,(long)&wk[2],(long)&hid[2],81985529216486895L,(long)&ga[1],(long)&xf,(long)&gb[0],a6,a7);
 a10 += fv(7,(long)f9,4294967295L,-2147483648L,100000L,-941301770704L,a8,(long)&gb[1]);
 xa[2] = (4294967296L - 305419896L);
 a9 = (a0) % (1000003);
 a3 = (a8) / (-3);
 a3 += note(4294967296L);
 for(long i0=0;i0<5;i0++){
  if (p3 != &wkn) a8 += (2147483647L - a13); else a11 -= ((long)(p3 == &xa[2]));
  a7 += ffp(-3.5,(long)&xa[11],(long)&xa[15]);
  a4 = (255L - 2147483647L);
  ga[1] = (long)((int)a0 ^ (-2147483647-1));
  pq[a1 & 7] = (long)&gb[3]; a10 += (((long*)pq[a13&7])==p3);
  a12 = ((((long)(p0 == p2)) | 0) & ((long)(p0 == p2))) - (((long)(p0 == p2)) & (((long)(p0 == p2)) | 0));
  if (p0 == &ga[0]) a13 += (4294967296L - a6); else a9 -= ((long)(p3 != p3));
  a5 += ((long)&wk[0] != 0) + ((long)&wkn != 0) + ((long)&wku != 0);
  if ((i0 & 1) == 0) {
   a11 += ((long)&wk[2] != 0) + ((long)&wkn != 0) + ((long)&wku != 0);
   a2 = (a1) % (-3);
  }
  if ((int)a7 > 2147483647) a2 += ((int)a7 - 697436972);
  if ((i0 & 1) == 1) {
   a2 += ((long)&wk[1] != 0) + ((long)&wkn != 0) + ((long)&wku != 0);
  }
  if ((int)a5 < 7) a2 += (201893667701L - 27349174949L);
  a5 += loc[a12&7] + (long)gi[a7&15];
  a11 = f9(398293554673L,2L,-5L,a10,2147483647L,a10,a10,(long)&gi[1],2L);
  a6 = ((int)a9 - 65535);
 }
 a1 += xv(6,(long)&xa[4],(long)&loc[2],(long)&loc[2],(long)&sl[9],a10,(long)&gb[13]);
 a9 = fpp(-950923999906L,(long)&gi[12],(long)&gi[4],a11,a2,65535L,(long)&ga[0],(long)&ga[14],(long)&xa[3]);
 a2 += fv(9,a3,a9,(long)&wk[3],a13,a12,a12,65536L,a0,(long)&hid[0]);
 xa[2] = (((long)(p1 == &gb[0])) + 65535L);
 a3 = (a12 & -100000L);
 a6 = fpp(-1L,-1L,(long)&sl[10],(long)&loc[3],a5,a8,(long)&wk[1],a5,a10);
 a8 = (long)(132145270 - (int)a4);
 loc[6] = (long)(100000 - (int)a3);
 if (p0 != &sl[1]) a7 += ((long)(p1 != p0)); else a11 -= ((long)((unsigned long)a8 < 380271209378L));
 a3 = f9((long)&sl[6],(long)&gb[7],366692103626L,256L,a8,a3,(long)&xa[15],255L,a3);
 r=0;
 r=r*1000003+a0;
 r=r*1000003+a1;
 r=r*1000003+a2;
 r=r*1000003+a3;
 r=r*1000003+a4;
 r=r*1000003+a5;
 r=r*1000003+a6;
 r=r*1000003+a7;
 r=r*1000003+a8;
 r=r*1000003+a9;
 r=r*1000003+a10;
 r=r*1000003+a11;
 r=r*1000003+a12;
 r=r*1000003+a13;
 for(int i=0;i<8;i++) r=r*31+loc[i]+li[i]+gi[i]+sia[i];
 return r; }
int main(void){ for(int i=0;i<16;i++){ga[i]=i*3;gb[i]=-i;gi[i]=i*5;xa[i]=i*7;xi[i]=i;sl[i]=i;sia[i]=i;} long x=0;
 for(int k=0;k<3;k++){ x=x*131+h(k); }
 printf("%ld\n",x); long s=0; for(int i=0;i<16;i++)s=s*3+ga[i]+gb[i]+gi[i]+xa[i]+sl[i]+sia[i]+xi[i]; for(int i=0;i<64;i++)s=s*3+gc[i]; printf("%ld %ld\n",s,note(0)); return 0; }


long xa[16]; int xi[16];
extern long nz(long);
long xf(long a,long b,long c,long d,long e,long f,long g,long h,long i){return nz(a)*3+nz(b)*5+(nz(c)^nz(d))+nz(e)*7-nz(f)+nz(g)*2+nz(h)+nz(i);}
long xv(long n,...){va_list ap;va_start(ap,n);long s=0;for(long i=0;i<n;i++)s=s*5+nz(va_arg(ap,long));va_end(ap);return s;}
EOF_OPT

# s80..s83, d80: jump threading over known constants (src/ir_opt.c jump_thread).
cat > "$dir/s80.c" <<'EOF_OPT'
#include <stdio.h>
/* s80: the CPython slot lookup: f = tp->nb ? tp->nb->add : NULL; if (f) ... */
struct nb { long (*add)(long, long); long (*sub)(long, long); };
struct ty { struct nb *nb; long tag; };
static long add(long a, long b) { return a + b; }
static long sub(long a, long b) { return a - b; }
static struct nb full = {add, sub}, noadd = {0, sub};
static struct ty t_full = {&full, 1}, t_noadd = {&noadd, 2}, t_nonb = {0, 3};
__attribute__((noinline)) long look(struct ty *tp, long a, long b) {
  long (*f)(long, long) = tp->nb ? tp->nb->add : 0;
  if (f) return f(a, b);
  return -1000 - tp->tag;
}
__attribute__((noinline)) long look2(struct ty *tp, struct ty *tq, long a) {
  long (*f)(long, long) = tp->nb ? tp->nb->add : 0;
  long (*g)(long, long) = tq->nb ? tq->nb->sub : 0;
  long r = 0;
  if (f) r += f(a, 1);
  if (g) r += g(a, 2) * 10;
  return r;
}
int main(void) {
  struct ty *ts[3] = {&t_full, &t_noadd, &t_nonb};
  for (int i = 0; i < 3; i++) {
    printf("%ld\n", look(ts[i], 10 + i, 3));
    for (int j = 0; j < 3; j++) printf("%ld\n", look2(ts[i], ts[j], 5));
  }
  long s = 0;
  for (long n = 0; n < 1000; n++) s += look(ts[n % 3], n, 1);
  printf("%ld\n", s);
  return 0;
}
EOF_OPT
cat > "$dir/s81.c" <<'EOF_OPT'
#include <stdio.h>
/* s81: a join reached from several predecessors that assign different
   constants (switch-like), and some that do not. */
__attribute__((noinline)) int sw(int k, int x) {
  int v;
  if (k == 0) v = 0;
  else if (k == 1) v = 1;
  else if (k == 2) v = 5;
  else v = x;
  if (v == 5) return 500;
  if (v) return 100 + v;
  return -1;
}
__attribute__((noinline)) int sw2(int k, int x) {
  int v = x;
  switch (k) { case 0: v = 0; break; case 1: v = 2; break; case 2: v = 3; break; }
  return v > 2 ? v * 10 : v == 0 ? 7 : 8;
}
int main(void) {
  long s = 0;
  for (int k = -1; k < 5; k++)
    for (int x = -2; x < 7; x++) { printf("%d %d\n", sw(k, x), sw2(k, x)); s += sw(k, x) ^ sw2(k, x); }
  printf("%ld\n", s);
  return 0;
}
EOF_OPT
cat > "$dir/s82.c" <<'EOF_OPT'
#include <stdio.h>
/* s82: the constant is overwritten in P after it was set (must not thread on
   the constant); J computes a value used after the branch; J redefines the
   branched-on vreg. */
volatile int vz = 0;
__attribute__((noinline)) int redef(int a, int b) {
  int v = 0;
  if (a) { v = 0; v = b; }       /* last def of v is not constant */
  else v = 0;
  if (v) return 1;
  return 2;
}
__attribute__((noinline)) int after(int a, int b) {
  int v, w;
  if (a) v = 0; else v = b;
  w = b * 3 + 1;                  /* pure computation in the join */
  if (v) return w + 100;
  return w * 2 + a;
}
__attribute__((noinline)) int pure_use(int a, int b) {
  int v = b, t;
  if (a > 3) v = 0;
  t = b + b;
  if (v == 0) return t + 1;
  return t - v;
}
__attribute__((noinline)) int self(int a) {
  int v = 1, n = 0;
  if (a & 1) v = 0;
  v = v ? v + 1 : 0;              /* J redefines v, then branches on it */
  if (v == 1) n = 5;
  if (v == 2) n = 6;
  return n + v;
}
int main(void) {
  for (int a = 0; a < 6; a++)
    for (int b = -2; b < 3; b++)
      printf("%d %d %d %d\n", redef(a, b), after(a, b), pure_use(a, b), self(a));
  return 0;
}
EOF_OPT
cat > "$dir/s83.c" <<'EOF_OPT'
#include <stdio.h>
/* s83: loops where the join is the loop header, and loops whose latch sets a
   constant that the header branches on. */
__attribute__((noinline)) long hdr(long n, int mode) {
  long s = 0;
  int go = 1;
  while (go) {
    s += n;
    if (--n <= 0) go = 0;
    else if (mode && (n & 3) == 0) go = 1;
  }
  return s;
}
__attribute__((noinline)) long hdr2(long n) {
  long s = 0;
  int flag = n > 5 ? 1 : 0;       /* constant on entry, header branches on it */
  for (;;) {
    if (!flag) break;
    s += n;
    n -= 2;
    flag = n > 0 ? 1 : 0;
  }
  return s + n;
}
__attribute__((noinline)) long nested(long n) {
  long s = 0;
  for (long i = 0; i < n; i++) {
    int found = 0;
    for (long j = 0; j < i; j++) { if ((i * j) % 7 == 3) { found = 1; break; } }
    if (found) s += i; else s -= 1;
  }
  return s;
}
int main(void) {
  for (long n = -1; n < 12; n++) printf("%ld %ld %ld %ld\n", hdr(n, 0), hdr(n, 1), hdr2(n), nested(n * 3));
  return 0;
}
EOF_OPT
cat > "$dir/d80.c" <<'EOF_OPT'
struct nb { long (*add)(long, long); };
struct ty { struct nb *nb; };
long look(struct ty *tp, long a, long b) {
  long (*f)(long, long) = tp->nb ? tp->nb->add : 0;
  if (f) return f(a, b);
  return -1;
}
EOF_OPT

# Nested and-with-constant (s70..s72, Opt rule fold_and_and and the x86_64
# test-for-and-branch fast path): s70 nested masks in i32 and i64 with high,
# negative and empty combined masks; s71 the inner result after its operand is
# redefined in the same block, around a loop back edge, and read again; s72 the
# CPython-like (p->tag & 3) & 1 test, a spilled operand under pressure, a
# 64-bit mask that does not fit an imm32, byte-register tests, and a sign-bit
# mask. Each is compared against gcc. The asm checks below confirm the
# and-then-branch uses test and no and.
cat > "$dir/s70.c" <<'EOF_OPT'
#include <stdio.h>
#include <stdint.h>

/* s70: nested and-with-constant (t = x & c1; u = t & c2) in i32 and i64,
 * masks with high bits, negative masks, a zero combined mask, and results
 * that also feed other uses. */
__attribute__((noinline)) static int32_t n32a(int32_t x) { int32_t t = x & 0x6f; int32_t u = t & 0x3c; return u ^ t; }
__attribute__((noinline)) static int32_t n32b(int32_t x) { int32_t t = x & -2; return (t & 0x7ffffff0) + t; }
__attribute__((noinline)) static int32_t n32c(int32_t x) { int32_t t = x & 0xf0; return t & 0x0f; }
__attribute__((noinline)) static int32_t n32d(int32_t x) { int32_t t = x & 0x80000000; return (t & -1) != 0 ? t & 0x7fffffff : 5; }
__attribute__((noinline)) static int64_t n64a(int64_t x) { int64_t t = x & 0xffff0000ffLL; int64_t u = t & 0x0ff00ff00ffLL; return u | t; }
__attribute__((noinline)) static int64_t n64b(int64_t x) { int64_t t = x & -16; int64_t u = t & -256; return u + t; }
__attribute__((noinline)) static int64_t n64c(int64_t x) { int64_t t = x & 0x1ffffffffLL; return (t & 0xfffffff0LL) ^ t; }
__attribute__((noinline)) static uint64_t n64d(uint64_t x) { uint64_t t = x & 0xff00ff00ff00ff00ULL; return (t & 0x00ff0000ff000000ULL) >> 8; }

int main(void) {
  int32_t xs32[] = {0, 1, 3, 0x7f, 0x80, -1, -2, -256, 0x7fffffff, (int32_t)0x80000000, 0x12345678, -0x12345678};
  int64_t xs64[] = {0, 1, 0x1ff, 0x123456789LL, -1, -16, -255, 0x7fffffffffffffffLL, (int64_t)0x8000000000000000ULL, 0xdeadbeefcafeLL};
  uint64_t us[] = {0, 1, 0xff00ff00ff00ff00ULL, 0xffffffffffffffffULL, 0x0123456789abcdefULL};
  for (unsigned i = 0; i < sizeof xs32 / sizeof xs32[0]; i++)
    printf("%d %d %d %d\n", n32a(xs32[i]), n32b(xs32[i]), n32c(xs32[i]), n32d(xs32[i]));
  for (unsigned i = 0; i < sizeof xs64 / sizeof xs64[0]; i++)
    printf("%lld %lld %lld\n", (long long)n64a(xs64[i]), (long long)n64b(xs64[i]), (long long)n64c(xs64[i]));
  for (unsigned i = 0; i < sizeof us / sizeof us[0]; i++)
    printf("%llu\n", (unsigned long long)n64d(us[i]));
  return 0;
}
EOF_OPT

cat > "$dir/s71.c" <<'EOF_OPT'
#include <stdio.h>

/* s71: the inner result x & c1 must not be reused after x is redefined. x has
 * several definitions (a loop counter and a reassigned parameter), and the
 * redefinition sits between t and u, or in a loop carrying the value around
 * the back edge. Also the inner result is read elsewhere, so it stays. */
__attribute__((noinline)) static int f1(int x) {
  int t = x & 6;
  x = x * 3 + 1;
  int u = t & 4;   /* t is still x_old & 6: must not become x_new & 4 */
  return u * 10 + t;
}
__attribute__((noinline)) static int f2(int n) {
  int acc = 0;
  int x = 0;
  for (int i = 0; i < n; i++) {
    int t = x & 5;
    x = x + 3;          /* redefines the operand of t, between t and the next use */
    int u = t & 1;
    acc += u * 2 + t;
    x ^= 0x2a;
  }
  return acc;
}
__attribute__((noinline)) static int f3(int x, int y) {
  int t = x & 0xf;
  int u = t & 0x6;    /* same block, x unchanged: folds to x & 6 */
  if (u == 0) return y;   /* t reused in the branch: still materialized */
  return u + t + y;
}
__attribute__((noinline)) static unsigned f4(unsigned x) {
  unsigned acc = 0;
  while (x) {
    unsigned t = x & 0x3;
    x >>= 1;
    unsigned u = t & 0x2;   /* folds with x of this iteration */
    acc += u ? t : (t | 8);
  }
  return acc;
}
__attribute__((noinline)) static int f5(int x) {
  int a = x;
  int t = a & 0xc;
  a = a | 1;          /* same block, operand redefined: must not fold */
  int u = t & 0x4;
  return u + a;
}

int main(void) {
  int s = 0;
  for (int x = -9; x < 40; x += 7) s += f1(x);
  printf("%d\n", s);
  for (int n = 0; n < 12; n++) printf("%d ", f2(n));
  printf("\n");
  for (int x = -3; x < 20; x++) printf("%d ", f3(x, x * 2));
  printf("\n");
  for (unsigned x = 0; x < 300; x += 17) printf("%u ", f4(x));
  printf("\n");
  for (int x = -5; x < 6; x++) printf("%d ", f5(x));
  printf("\n");
  return 0;
}
EOF_OPT

cat > "$dir/s72.c" <<'EOF_OPT'
#include <stdio.h>
#include <stdint.h>

/* s72: the CPython-like tag test (p->tag & 3) & 1 on a loaded value, the
 * and-then-branch with the and's result used again, a spilled operand (many
 * live values), an i64 mask that does not fit a 32-bit immediate, a byte
 * register (sil/dil and ah-style high bytes), and an i32 mask in the
 * sign-bit position. */
struct lv { int64_t tag; int64_t val; };

__attribute__((noinline)) static int compact(const struct lv *p) {
  if ((p->tag & 3) & 1) return 1;
  return 0;
}
__attribute__((noinline)) static int64_t sum_compact(const struct lv *a, int n) {
  int64_t s = 0;
  for (int i = 0; i < n; i++)
    if ((a[i].tag & 3) & 1) s += a[i].val;
    else s -= a[i].val;
  return s;
}
__attribute__((noinline)) static int used_twice(int x, int y) {
  int t = x & 4;
  if (t != 0) return t + y;   /* t is read again below: materialized */
  return t * 3 + y;
}
__attribute__((noinline)) static int64_t wide_mask(int64_t x) {
  int64_t t = x & 0x100000000LL;   /* does not fit imm32 */
  if (t == 0) return x;
  return t + 1;
}
__attribute__((noinline)) static int bytes(int x) {
  int r = 0;
  if ((x & 0x80) == 0) r += 1;     /* sil/dil/spl/bpl or r8b class */
  if ((x & 0x100) != 0) r += 2;
  if ((x & 0x40000000) == 0) r += 4;
  if (((x & 0x800000) & 0x7f0000) == 0) r += 8;
  return r;
}
__attribute__((noinline)) static int spilled(int a, int b, int c, int d, int e, int f, int g, int h,
                                             int i, int j, int k, int l) {
  int v = a + b + c + d + e + f + g + h + i + j + k + l;
  int t = v & 0x30;           /* v is live across the branch and its uses */
  int u = t & 0x10;
  if (u == 0) return v + a * b * c * d * e * f * g * h * i * j * k * l;
  return v - t + a + b + c + d + e + f + g + h + i + j + k + l;
}
__attribute__((noinline)) static int sign_mask(int x) {
  int t = x & 0x80000000;
  return (t & 0x80000000) ? 1 : 2;
}

int main(void) {
  struct lv v[8];
  for (int i = 0; i < 8; i++) { v[i].tag = i * 5 + (i & 1); v[i].val = 100 + i; }
  for (int i = 0; i < 8; i++) printf("%d ", compact(&v[i]));
  printf("\n%lld\n", (long long)sum_compact(v, 8));
  for (int x = -4; x < 12; x++) printf("%d ", used_twice(x, x));
  printf("\n");
  for (int64_t x = 0; x < 3; x++) printf("%lld ", (long long)wide_mask(x << 32 | x));
  printf("\n");
  for (int x = 0; x < 600; x += 37) printf("%d ", bytes(x * 1013));
  printf("\n");
  printf("%d\n", spilled(1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12));
  printf("%d %d\n", sign_mask(-1), sign_mask(5));
  return 0;
}
EOF_OPT

# s73: and of a 64-bit value, truncation to i32, then a 32-bit and (and_trunc_fold
# in ir_opt.c): masks with high bits, a zero low mask, a sign-bit mask, multi-def
# operands and redefinitions between the ands and the trunc (no fold), and a
# self-redefinition. The asm check below confirms t1 is one test of x's low byte.
cat > "$dir/s73.c" <<'EOF_OPT'
#include <stdio.h>
#include <stdint.h>

/* s73: t = x & c1 (i64), u = (int)t, v = u & c2 (i32), then a branch on v.
 * Folded to one test of x's low bits. Covers a 64-bit mask with high bits,
 * a mask whose low 32 bits are zero (the result is constant 0), masks that
 * keep sign bits, and cases where x or t is redefined between the and and
 * the trunc or the second and (must not fold), and a self-redefinition. */
__attribute__((noinline)) static int t1(int64_t x, int y) {
  int64_t t = x & 0x7ffffff3LL;
  int u = (int)t;
  int v = u & 1;
  return v ? y + 1 : y;
}
__attribute__((noinline)) static int t2(int64_t x, int y) {
  int64_t t = x & 0xf00000000LL;   /* low 32 bits of the mask are 0 */
  int v = (int)t & 0x7fffffff;
  return v ? y + 1 : y;
}
__attribute__((noinline)) static int t3(int64_t x, int y) {
  int64_t t = x & -8LL;
  int v = (int)t & 0x80000006;     /* sign bit in the 32-bit mask */
  if (v != 0) return y - 1;
  return y;
}
__attribute__((noinline)) static int t4(int64_t x, int y) {
  int64_t t = x & 0x1ffffffffLL;
  int u = (int)t;
  x = x * 3 + 7;                   /* x redefined between t and the trunc use */
  int v = u & 4;
  return v ? y + 5 : y + (int)x;
}
__attribute__((noinline)) static int t5(int64_t x, int y) {
  int64_t t = x & 0x6;
  int u = (int)t;
  t = t + 9;                       /* t redefined after the trunc */
  int v = u & 2;
  return v ? y + (int)t : y;
}
__attribute__((noinline)) static int t6(int64_t x, int y) {
  int64_t t = x & 0x3;
  int u = (int)t;
  int v = u & 1;
  y = y * 2;                       /* unrelated redefinition, must still fold */
  return v ? y + 1 : y;
}
__attribute__((noinline)) static int t7(int64_t x, int n) {
  int acc = 0;
  for (int i = 0; i < n; i++) {
    int64_t t = x & 0x5;           /* multi-def: x changes around the loop */
    int u = (int)t;
    int v = u & 1;
    x = x + 3;
    if (v) acc += i;
    else acc -= 1;
  }
  return acc;
}
__attribute__((noinline)) static int t8(int64_t x) {
  int64_t t = x & 0xff;
  t = t & 0x0f;                    /* self-redefinition: no stale record */
  int u = (int)t;
  int v = u & 8;
  return v != 0;
}
__attribute__((noinline)) static int t9(int64_t x, int y) {
  int64_t t = x & 0x10;
  int u = (int)t;
  int v = u & 0x10;
  int w = u & 0x20;                /* u also used elsewhere */
  return v ? y + w : y;
}

int main(void) {
  int64_t xs[] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 0x1000000003LL, -1, -8, 0x1ffffffffLL, 0xf00000000LL,
                  0x123456789abcdefLL, (int64_t)0x8000000000000000ULL};
  for (unsigned i = 0; i < sizeof xs / sizeof xs[0]; i++) {
    int64_t x = xs[i];
    printf("%d %d %d %d %d %d %d %d %d\n", t1(x, 10), t2(x, 10), t3(x, 10), t4(x, 10), t5(x, 10),
           t6(x, 10), t7(x, (int)(i % 7)), t8(x), t9(x, 10));
  }
  return 0;
}
EOF_OPT

# Register allocator copy placement (src/ir_regalloc.c sink_rotations,
# sink_copies, copy coalescing). The Cython rotation tmp = t; t = r;
# Py_DECREF(tmp): s90 the copy moved to the join after the DECREF, XDECREF_SET
# and two rotations through one join; s91 no join (copies before terminators,
# at the start of single-predecessor successors, on split edges), regions that
# contain the latch, and a goto into the loop; s92 regions cut short by a write
# of the new value, a read or a write of the rotated variable, and chained
# rotations; s93 single-block loops (copy before the terminator, or on the
# split back edge when the branch reads the old value), integer, double and
# pointer; s94 six object and eight scalar rotations in one function (one
# pass); s95 rotations and coalesced copies under register pressure (merged
# intervals spilled and taken apart), with a cold path reading the old value.
# Each is compared against gcc too. d90/d91 count register moves in the loop
# with rotation sinking on and off (ANDOC_RA_ROT=0).
cat > "$dir/s90.c" <<'EOF_OPT'
/* s90: rotation sinking to the join. tmp = t; t = r; Py_DECREF(tmp): the copy
 * t = r moves to the block after the DECREF, and tmp and t share a register.
 * Also XDECREF_SET (tmp may be NULL), two rotations through the same join, an
 * old value used on both arms, and t read after the loop. */
#include <stdio.h>
struct o { long rc; long val; };
static long freed, freedsum;
static struct o pool[64];
__attribute__((noinline)) static void dealloc(struct o *p) { freed++; freedsum += p->val; }
__attribute__((noinline)) static struct o *mk(long i) {
  struct o *p = &pool[i & 63];
  p->rc = 1 + (i % 3 == 0);
  p->val = i * 7 - 3;
  return p;
}
__attribute__((noinline)) static long decref_loop(long n) {
  struct o *t = mk(1000);
  long s = 0;
  for (long i = 0; i < n; i++) {
    struct o *r = mk(i);
    struct o *tmp = t;
    t = r;
    if (--tmp->rc == 0) dealloc(tmp);
    s += t->val;
  }
  return s + t->val;
}
__attribute__((noinline)) static long xdecref_loop(long n) {
  struct o *t = 0;
  long s = 0;
  for (long i = 0; i < n; i++) {
    struct o *r = (i % 5 == 4) ? 0 : mk(i);
    struct o *tmp = t;
    t = r;
    if (tmp) { if (--tmp->rc == 0) dealloc(tmp); }
    if (t) s += t->val; else s -= 1;
  }
  return s + (t ? t->val : -100);
}
__attribute__((noinline)) static long two_rot(long n) {
  struct o *a = mk(2000), *b = mk(2001);
  long s = 0;
  for (long i = 0; i < n; i++) {
    struct o *ra = mk(i), *rb = mk(i + 1);
    struct o *ta = a, *tb = b;
    a = ra;
    b = rb;
    if (ta->val & 1) { s += ta->val; if (--ta->rc == 0) dealloc(ta); } else { s -= ta->val; }
    if (--tb->rc == 0) dealloc(tb);
    s += a->val * 3 + b->val;
  }
  return s + a->val - b->val;
}
int main(void) {
  for (long n = 0; n < 40; n += 7)
  {
    long x1 = decref_loop(n), x2 = xdecref_loop(n), x3 = two_rot(n);
    printf("%ld %ld %ld\n", x1, x2, x3);
  }
  printf("%ld %ld\n", freed, freedsum);
  return 0;
}
EOF_OPT
cat > "$dir/s91.c" <<'EOF_OPT'
/* s91: rotations without a join. The region's exits lead to blocks with other
 * predecessors (the copy goes onto split edges, each new block right after its
 * source); a region that contains the latch (the copy goes on the back edge,
 * the loop header reads the rotated value); and a goto into the middle. */
#include <stdio.h>
struct o { long rc; long val; };
static long freed, freedsum;
static struct o pool[64];
__attribute__((noinline)) static void dealloc(struct o *p) { freed++; freedsum += p->val; }
__attribute__((noinline)) static struct o *mk(long i) {
  struct o *p = &pool[i & 63];
  p->rc = 1 + (i % 3 == 0);
  p->val = i * 7 - 3;
  return p;
}
__attribute__((noinline)) static long split_exits(long n, long k) {
  struct o *t = mk(3000);
  long s = 0, u = 0;
  for (long i = 0; i < n; i++) {
    struct o *r = mk(i);
    if (i % k == 1) { s += 1000; goto side; }
    struct o *tmp = t;
    t = r;
    if (tmp->val & 2) {
      s += tmp->val;
      if (--tmp->rc == 0) dealloc(tmp);
      if (tmp->val & 4) goto side;
      goto tail;
    }
    s -= tmp->val;
    u += tmp->rc;
    continue;
  side:
    s += t->val * 2;
    continue;
  tail:
    u += t->val;
  }
  return s * 3 + u + t->val;
}
__attribute__((noinline)) static long latch_region(struct o **v, long n) {
  struct o *t = v[0];
  long s = 0, i = 1;
  while (i < n && t->val != -1) {
    struct o *r = v[i];
    struct o *tmp = t;
    t = r;
    s += tmp->val;
    if (--tmp->rc == 0) dealloc(tmp);
    i++;
  }
  return s + t->val;
}
__attribute__((noinline)) static long latch_tail(struct o **v, long n) {
  struct o *t = v[0];
  long s = 0, i = 1;
  while (i < n && t->val != -1) {
    struct o *r = v[i];
    struct o *tmp = t;
    t = r;
    if (--tmp->rc == 0) dealloc(tmp);
    s += tmp->val * 2;
    i++;
  }
  return s + t->val;
}
__attribute__((noinline)) static long latch_cbr(struct o **v, long n) {
  struct o *t = v[0], *tmp;
  long s = 0, i = 1;
  do {
    struct o *r = v[i];
    tmp = t;
    t = r;
    if (--tmp->rc == 0) dealloc(tmp);
    s += tmp->val * 2;
    i++;
  } while (i < n && tmp->val != 17);
  return s + t->val;
}
__attribute__((noinline)) static long cbr_exits(long n) {
  struct o *t = mk(3100);
  long s = 0;
  for (long i = 0; i < n; i++) {
    struct o *r = mk(i * 3);
    struct o *tmp = t;
    t = r;
    if (tmp->rc > 1) { tmp->rc--; s += tmp->val; continue; }
    if (tmp->val > 40) { s -= tmp->val; dealloc(tmp); if (s & 1) break; continue; }
    s ^= tmp->val;
  }
  return s + t->val;
}
int main(void) {
  struct o *v[20];
  for (long n = 0; n < 30; n += 4) {
    for (int j = 0; j < 20; j++) { v[j] = mk(j * 5 + n); v[j]->rc = 1 + (j & 1); }
    if (n == 12) v[9]->val = -1;
    long x1 = split_exits(n, 3), x2 = split_exits(n, 4);
    long x3 = latch_region(v, n < 20 ? n : 20), x4 = cbr_exits(n);
    for (int j = 0; j < 20; j++) { v[j] = mk(j * 5 + n); v[j]->rc = 1 + (j & 1); }
    long x5 = latch_tail(v, n < 20 ? n : 20);
    for (int j = 0; j < 20; j++) { v[j] = mk(j * 5 + n); v[j]->rc = 1 + (j & 1); }
    long x6 = latch_cbr(v, n < 2 ? 2 : n < 20 ? n : 20);
    printf("%ld %ld %ld %ld %ld %ld\n", x1, x2, x3, x4, x5, x6);
  }
  printf("%ld %ld\n", freed, freedsum);
  return 0;
}
EOF_OPT
cat > "$dir/s92.c" <<'EOF_OPT'
/* s92: rotations whose region is cut short. N (the new value) is written on
 * one arm while t's old value is still used there; t itself is read on one arm
 * (the copy must happen before it); t is written on one arm; and the rotated
 * value is the source of a later copy in the same block. */
#include <stdio.h>
struct o { long rc; long val; };
static long freed, freedsum;
static struct o pool[64];
__attribute__((noinline)) static void dealloc(struct o *p) { freed++; freedsum += p->val; }
__attribute__((noinline)) static struct o *mk(long i) {
  struct o *p = &pool[i & 63];
  p->rc = 1 + (i % 3 == 0);
  p->val = i * 7 - 3;
  return p;
}
__attribute__((noinline)) static long writes_n(long n) {
  struct o *t = mk(4000);
  long s = 0;
  for (long i = 0; i < n; i++) {
    struct o *r = mk(i);
    struct o *tmp = t;
    t = r;
    if (tmp->val & 1) { r = mk(i + 50); s += tmp->val; } else s -= tmp->rc;
    if (--tmp->rc == 0) dealloc(tmp);
    s += r->val + t->val;
  }
  return s + t->val;
}
__attribute__((noinline)) static long reads_v(long n) {
  struct o *t = mk(4100);
  long s = 0;
  for (long i = 0; i < n; i++) {
    struct o *r = mk(i);
    struct o *tmp = t;
    t = r;
    if (tmp->val & 1) { s += t->val * 5; s += tmp->val; }
    if (--tmp->rc == 0) dealloc(tmp);
    s += t->val;
  }
  return s + t->val;
}
__attribute__((noinline)) static long writes_v(long n) {
  struct o *t = mk(4200);
  long s = 0;
  for (long i = 0; i < n; i++) {
    struct o *r = mk(i);
    struct o *tmp = t;
    t = r;
    if (tmp->val & 2) { s += tmp->val; t = mk(i + 9); }
    if (--tmp->rc == 0) dealloc(tmp);
    s += t->val;
  }
  return s + t->val;
}
__attribute__((noinline)) static long chained(long n) {
  long a = 1, b = 2, c = 3, s = 0;
  for (long i = 0; i < n; i++) {
    long r = (i * 31) % 17;
    long tmp = a;
    a = b;
    b = c;
    c = r;
    if (tmp & 1) s += tmp * 3; else s -= tmp;
    s += a + 2 * b + 4 * c;
  }
  return s + a + b + c;
}
int main(void) {
  for (long n = 0; n < 40; n += 6)
  {
    long x1 = writes_n(n), x2 = reads_v(n), x3 = writes_v(n), x4 = chained(n);
    printf("%ld %ld %ld %ld\n", x1, x2, x3, x4);
  }
  printf("%ld %ld\n", freed, freedsum);
  return 0;
}
EOF_OPT
cat > "$dir/s93.c" <<'EOF_OPT'
/* s93: rotations in single-block loops (self-loops). The copy goes before the
 * terminator, or onto the split back edge when the branch reads the old value;
 * integer and double rotations, and a loop that exits through the rotated
 * value. */
#include <stdio.h>
struct o { long rc; long val; };
static long freed, freedsum;
static struct o pool[64];
__attribute__((noinline)) static void dealloc(struct o *p) { freed++; freedsum += p->val; }
__attribute__((noinline)) static struct o *mk(long i) {
  struct o *p = &pool[i & 63];
  p->rc = 1 + (i % 3 == 0);
  p->val = i * 7 - 3;
  return p;
}
__attribute__((noinline)) static long self_term(long n, long m) {
  long x = 5, s = 0;
  for (long i = 0; i < n; i++) {
    long r = (i * 37) % m;
    long tmp = x;
    x = r;
    s += tmp * 3 + (tmp ^ i);
  }
  return s + x;
}
__attribute__((noinline)) static long self_split(long m) {
  long x = 1, s = 0, i = 0;
  for (;;) {
    long r = (i * 13 + 7) % m;
    long tmp = x;
    x = r;
    s += tmp;
    i++;
    if (tmp > m - 3) break;
  }
  return s * 100 + x + i;
}
__attribute__((noinline)) static double self_fp(long n) {
  double x = 0.5, s = 0;
  for (long i = 0; i < n; i++) {
    double r = (double)(i % 7) * 0.25;
    double tmp = x;
    x = r;
    s += tmp * 1.5 + tmp;
  }
  return s + x;
}
__attribute__((noinline)) static long self_obj(long n) {
  struct o *t = mk(5000);
  long s = 0;
  for (long i = 0; i < n; i++) {
    struct o *r = mk(i);
    struct o *tmp = t;
    t = r;
    tmp->rc--;
    s += tmp->val + tmp->rc;
  }
  return s + t->val;
}
int main(void) {
  for (long n = 0; n < 30; n += 5)
  {
    long x1 = self_term(n, 11), x2 = self_split(n + 5);
    double x3 = self_fp(n);
    long x4 = self_obj(n);
    printf("%ld %ld %.4f %ld\n", x1, x2, x3, x4);
  }
  printf("%ld %ld\n", freed, freedsum);
  return 0;
}
EOF_OPT
cat > "$dir/s94.c" <<'EOF_OPT'
/* s94: many rotations in one function (more than four, all done in one pass):
 * six object rotations with DECREFs in one loop, and eight scalar rotations
 * in another, some of them through the same join. */
#include <stdio.h>
struct o { long rc; long val; };
static long freed, freedsum;
static struct o pool[64];
__attribute__((noinline)) static void dealloc(struct o *p) { freed++; freedsum += p->val; }
__attribute__((noinline)) static struct o *mk(long i) {
  struct o *p = &pool[i & 63];
  p->rc = 1 + (i % 3 == 0);
  p->val = i * 7 - 3;
  return p;
}
__attribute__((noinline)) static long six_obj(long n) {
  struct o *a = mk(100), *b = mk(101), *c = mk(102), *d = mk(103), *e = mk(104), *f = mk(105);
  long s = 0;
  for (long i = 0; i < n; i++) {
    struct o *r1 = mk(i), *r2 = mk(i + 1), *r3 = mk(i + 2), *r4 = mk(i + 3), *r5 = mk(i + 4), *r6 = mk(i + 5);
    struct o *t;
    t = a; a = r1; if (--t->rc == 0) dealloc(t);
    t = b; b = r2; if (--t->rc == 0) dealloc(t);
    t = c; c = r3; if (--t->rc == 0) dealloc(t);
    t = d; d = r4; if (--t->rc == 0) dealloc(t);
    t = e; e = r5; if (--t->rc == 0) dealloc(t);
    t = f; f = r6; if (--t->rc == 0) dealloc(t);
    s += a->val + b->val - c->val + d->val - e->val + f->val;
  }
  return s + a->val + b->val + c->val + d->val + e->val + f->val;
}
__attribute__((noinline)) static long g(long x) { return x * 3 - (x >> 2); }
__attribute__((noinline)) static long eight_scalar(long n) {
  long a = 1, b = 2, c = 3, d = 4, e = 5, f = 6, g0 = 7, h = 8, s = 0;
  for (long i = 0; i < n; i++) {
    long n1 = g(i), n2 = g(i * 2), n3 = g(i * 3), n4 = g(i ^ 5), n5 = g(i + 9), n6 = g(i * i), n7 = g(i - 4), n8 = g(i | 3);
    long ta = a, tb = b, tc = c, td = d, te = e, tf = f, tg = g0, th = h;
    a = n1; b = n2; c = n3; d = n4; e = n5; f = n6; g0 = n7; h = n8;
    if ((i & 3) == 1) s += ta * tb - tc;
    else s -= td + te;
    s += tf * 3 + tg - th;
  }
  return s + a + b + c + d + e + f + g0 + h;
}
int main(void) {
  for (long n = 0; n < 50; n += 7)
  {
    long x1 = six_obj(n), x2 = eight_scalar(n);
    printf("%ld %ld\n", x1, x2);
  }
  printf("%ld %ld\n", freed, freedsum);
  return 0;
}
EOF_OPT
cat > "$dir/s95.c" <<'EOF_OPT'
/* s95: rotations and coalesced copies under high register pressure: more
 * values live across the loop's calls than there are callee-saved registers
 * on either target, so merged intervals are spilled and taken apart again;
 * also a cold error path that reads the rotated values. */
#include <stdio.h>
struct o { long rc; long val; };
static long freed, freedsum;
static struct o pool[64];
__attribute__((noinline)) static void dealloc(struct o *p) { freed++; freedsum += p->val; }
__attribute__((noinline)) static struct o *mk(long i) {
  struct o *p = &pool[i & 63];
  p->rc = 1 + (i % 3 == 0);
  p->val = i * 7 - 3;
  return p;
}
__attribute__((noinline)) static long err(long x) { return x * 2 + 1; }
__attribute__((noinline)) static long pressure(long n) {
  long a0 = 1, a1 = 2, a2 = 3, a3 = 4, a4 = 5, a5 = 6, a6 = 7, a7 = 8, a8 = 9, a9 = 10;
  long b0 = 11, b1 = 12, b2 = 13, b3 = 14, b4 = 15, b5 = 16, b6 = 17, b7 = 18, b8 = 19, b9 = 20;
  struct o *t = mk(600), *u = mk(601);
  long s = 0;
  for (long i = 0; i < n; i++) {
    struct o *r = mk(i);
    struct o *tmp = t;
    t = r;
    if (--tmp->rc == 0) dealloc(tmp);
    if (__builtin_expect(t->val == 999999, 0)) { s += err(a0 + b9 + tmp->val + u->val); break; }
    struct o *tu = u;
    u = mk(i + 7);
    if (--tu->rc == 0) dealloc(tu);
    a0 += i; a1 ^= a0; a2 += a1 * 3; a3 -= a2; a4 += a3 >> 1; a5 ^= a4; a6 += a5; a7 -= a6;
    a8 += a7 & 255; a9 ^= a8;
    b0 += a9; b1 -= b0; b2 ^= b1 + 1; b3 += b2 & 127; b4 -= b3; b5 += b4 >> 2; b6 ^= b5;
    b7 += b6; b8 -= b7 & 63; b9 += b8;
    s += t->val + u->val;
  }
  return s + a0 + a1 + a2 + a3 + a4 + a5 + a6 + a7 + a8 + a9 + b0 + b1 + b2 + b3 + b4 + b5 + b6 +
         b7 + b8 + b9 + t->val - u->val;
}
__attribute__((noinline)) static double fp_pressure(long n) {
  double x0 = 1, x1 = 2, x2 = 3, x3 = 4, x4 = 5, x5 = 6, x6 = 7, x7 = 8, x8 = 9, x9 = 10, x10 = 11, x11 = 12;
  double v = 0.5, s = 0;
  for (long i = 0; i < n; i++) {
    double r = (double)(mk(i)->val % 9);
    double tmp = v;
    v = r;
    if (tmp > 2) s += err((long)tmp); else s -= tmp;
    x0 += tmp; x1 += x0 * 0.5; x2 -= x1; x3 += x2 * 0.25; x4 -= x3; x5 += x4 * 0.125;
    x6 -= x5; x7 += x6 * 0.5; x8 -= x7; x9 += x8 * 0.25; x10 -= x9; x11 += x10 * 0.125;
    s += v;
  }
  return s + x0 + x1 + x2 + x3 + x4 + x5 + x6 + x7 + x8 + x9 + x10 + x11 + v;
}
int main(void) {
  for (long n = 0; n < 60; n += 9)
  {
    long x1 = pressure(n);
    double x2 = fp_pressure(n);
    printf("%ld %.6g\n", x1, x2);
  }
  printf("%ld %ld\n", freed, freedsum);
  return 0;
}
EOF_OPT
cat > "$dir/d90.c" <<'EOF_OPT'
struct o { long rc; long val; };
void dealloc(struct o *);
struct o *next(long);
long rot(long n) {
  struct o *t = next(-1);
  long s = 0;
  for (long i = 0; i < n; i++) {
    struct o *r = next(i);
    struct o *tmp = t;
    t = r;
    if (--tmp->rc == 0) dealloc(tmp);
    s += t->val;
  }
  return s + t->val;
}
EOF_OPT
cat > "$dir/d91.c" <<'EOF_OPT'
struct o { long rc; long val; };
void dealloc(struct o *);
struct o *next(long);
long rot6(long n) {
  struct o *a = next(0), *b = next(1), *c = next(2), *d = next(3), *e = next(4), *f = next(5);
  long s = 0;
  for (long i = 0; i < n; i++) {
    struct o *r1 = next(i), *r2 = next(i + 1), *r3 = next(i + 2), *r4 = next(i + 3), *r5 = next(i + 4), *r6 = next(i + 5);
    struct o *t;
    t = a; a = r1; if (--t->rc == 0) dealloc(t);
    t = b; b = r2; if (--t->rc == 0) dealloc(t);
    t = c; c = r3; if (--t->rc == 0) dealloc(t);
    t = d; d = r4; if (--t->rc == 0) dealloc(t);
    t = e; e = r5; if (--t->rc == 0) dealloc(t);
    t = f; f = r6; if (--t->rc == 0) dealloc(t);
    s += a->val + b->val + c->val + d->val + e->val + f->val;
  }
  return s;
}
EOF_OPT

progs="s1 s2 s3 s4 s5 s6 s7 s8 s9 s10 s11 s12 s13 s14 s15 s20 s21 s30 s40 s41 s42 s50 s51 s52 s53 s60 s80 s81 s82 s83 s70 s71 s72 s73 s90 s91 s92 s93 s94 s95"
fail=0
run_arch() {
    local tag=$1 tgt=$2 cc=$3 run=$4
    for p in $progs; do
        for o in 0 2; do
            local obj="$dir/$p.$tag.O$o.o" exe="$dir/$p.$tag.O$o" out="$dir/$p.$tag.O$o.out"
            local pic=""
            case $p in s51|s53) pic=-fPIC ;; esac
            if ! "$ANDOC" $tgt $pic -O$o -ffp-contract=off -c -o "$obj" "$dir/$p.c" 2> "$dir/err"; then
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

# s14 asm check (x86_64): the Py_DECREF shape. The branch on the decremented
# refcount must reuse the flags of the sub across the store, so the function
# has no test instruction (a redundant test would show up here).
if [ "$arch" = all ] || [ "$arch" = x86_64 ]; then
    if command -v objdump >/dev/null; then
        cat > "$dir/decref.c" <<'EOF_OPT'
struct obj { long refcnt; };
void dealloc(struct obj *o);
void decref(struct obj *o) {
  if (--o->refcnt == 0) dealloc(o);
}
EOF_OPT
        if ! "$ANDOC" -O2 -c -o "$dir/decref.o" "$dir/decref.c" 2> "$dir/err"; then
            echo "FAIL x86_64 decref asm: andoc -O2 failed"; cat "$dir/err"; fail=1
        else
            body=$(objdump -d --no-show-raw-insn "$dir/decref.o" | awk '/<decref>:/{f=1;next} /^$/{f=0} f')
            if echo "$body" | grep -q 'sub' && echo "$body" | grep -Eq 'jn?e' &&
               ! echo "$body" | grep -qw 'test'; then
                echo "ok   x86_64 decref asm (no redundant test)"
            else
                echo "FAIL x86_64 decref asm: redundant test before the branch"
                echo "$body"; fail=1
            fi
        fi
    else
        echo "skip x86_64 decref asm: objdump not installed"
    fi
fi

# s70..s72 against gcc (the -O0 and -O2 outputs are also compared in run_arch).
# Then the x86_64 asm check: the and-then-branch functions use test and no and.
if [ "$arch" = all ] || [ "$arch" = x86_64 ]; then
    for p in s70 s71 s72 s73; do
        if command -v gcc >/dev/null; then
            if gcc -w -fwrapv -o "$dir/$p.gcc" "$dir/$p.c" -lm && "$dir/$p.gcc" > "$dir/$p.gcc.out" &&
               cmp -s "$dir/$p.gcc.out" "$dir/$p.x86_64.O2.out" && cmp -s "$dir/$p.gcc.out" "$dir/$p.x86_64.O0.out"; then
                echo "ok   $p vs gcc"
            else
                echo "FAIL $p: output differs from gcc"; fail=1
            fi
        fi
    done
    if command -v objdump >/dev/null; then
        cat > "$dir/andtest.c" <<'EOF_OPT'
struct lv { long tag; };
int tagtest(struct lv *p) {
  if ((p->tag & 3) & 1) return 1;
  return 0;
}
int lowbit(int x) {
  if (x & 1) return 7;
  return 3;
}
EOF_OPT
        if ! "$ANDOC" -O2 -c -o "$dir/andtest.o" "$dir/andtest.c" 2> "$dir/err"; then
            echo "FAIL x86_64 and-test asm: andoc -O2 failed"; cat "$dir/err"; fail=1
        else
            for fn in tagtest lowbit; do
                body=$(objdump -d --no-show-raw-insn "$dir/andtest.o" | awk -v f="<$fn>:" '$2==f{g=1;next} /^$/{g=0} g')
                if echo "$body" | grep -qw 'testb\?' && ! echo "$body" | grep -qw 'and'; then
                    echo "ok   x86_64 and-test asm: $fn uses test, no and"
                else
                    echo "FAIL x86_64 and-test asm: $fn"; echo "$body"; fail=1
                fi
            done
        fi
    fi
fi

# s15 against gcc (the reference for the program's output), then the asm check.
if command -v gcc >/dev/null; then
    if gcc -w -o "$dir/s15.gcc" "$dir/s15.c" -lm && "$dir/s15.gcc" > "$dir/s15.gcc.out" &&
       "$ANDOC" -O2 -c -o "$dir/s15.ref.o" "$dir/s15.c" && cc -o "$dir/s15.ref" "$dir/s15.ref.o" -lm &&
       "$dir/s15.ref" > "$dir/s15.ref.out" && cmp -s "$dir/s15.gcc.out" "$dir/s15.ref.out"; then
        echo "ok   s15 vs gcc"
    else
        echo "FAIL s15: -O2 output differs from gcc"; fail=1
    fi
fi

# A load of a folded pointer must not reference the pointer's symbol in the
# disassembled code; a plain mutable pointer must still be loaded from memory.
cat > "$dir/s15a.c" <<'EOF_OPT'
struct S { int a; int b; };
static struct S st = {1, 2};
static struct S *const ps = &st;
static struct S *mp = &st;
int get_folded(void) { return ps->b; }
int get_mutable(void) { return mp->b; }
EOF_OPT
if "$ANDOC" -O2 -c -o "$dir/s15a.o" "$dir/s15a.c" && objdump -dr "$dir/s15a.o" > "$dir/s15a.dis"; then
    # objdump shows a PC32 reloc to st+4 with the -4 bias as "st", so match
    # the symbol names alone.
    if grep -Eq 'R_X86_64_PC32[[:space:]]+ps([+-]|$)' "$dir/s15a.dis"; then
        echo "FAIL s15 asm: folded pointer ps still referenced"; fail=1
    elif grep -Eq 'R_X86_64_PC32[[:space:]]+st([+-]|$)' "$dir/s15a.dis" &&
         grep -Eq 'R_X86_64_PC32[[:space:]]+mp([+-]|$)' "$dir/s15a.dis"; then
        echo "ok   s15 asm: folded load references st, mutable pointer still loaded"
    else
        echo "FAIL s15 asm: expected st and mp references not found"; fail=1
    fi
else
    echo "FAIL s15 asm: andoc or objdump failed"; fail=1
fi

# s30 IR-dump check: in the simple dominated case the second compare/branch
# is gone at -O2 (one cbr in the function), and stays at -O1 / with the pass off.
cat > "$dir/d30.c" <<'EOF_OPT'
extern long g1(void), g2(void), g3(void);
long dom_branch(long a, long b) {
  if (a < b) {
    long r = g1();
    if (a < b) return r + g2();      /* implied by the dominating branch */
    return g3();
  }
  return 0;
}
EOF_OPT
count_cbr() { "$ANDOC" $1 -fdump-ir -c -o "$dir/d30.o" "$dir/d30.c" 2>&1 | grep -c -E '^ *(cbr|br)\b'; }
n2=$(count_cbr -O2)
n0=$(ANDOC_IR_GVN=0 count_cbr -O2)
if [ "$n2" = 1 ] && [ "$n0" = 2 ]; then
    echo "ok   dump d30 ($n0 -> $n2 branches)"
else
    echo "FAIL dump d30: expected 2 -> 1 branches with the pass off/on, got $n0 -> $n2"
    fail=1
fi

# d40/d41: deref-implies-non-null folds the check at -O2 (no cbr left), is kept
# at -O1 / with -fno-delete-null-pointer-checks, and is kept when only one
# branch dereferences, when the pointer is volatile-accessed or has a const base.
cat > "$dir/d40.c" <<'EOF_OPT'
struct o { long rc; long tag; };
long same_block(struct o *p, long x) {
  p->rc++;
  if (p == 0) return -1;
  return p->rc + x;
}
long dominated(struct o *p, long x) {
  long r = p->tag;
  if (x > 3) { if (!p) return -2; r += 100; }
  return r;
}
EOF_OPT
cat > "$dir/d41.c" <<'EOF_OPT'
struct o { long rc; long tag; };
long join_check(struct o *p, int c) {
  long r = 0;
  if (c) r += p->rc;
  if (!p) return -1;
  return r + 1;
}
long vol(struct o *p) {
  long r = *(volatile long *)p;
  if (p == 0) return -1;
  return r;
}
long reassigned(struct o *p, struct o *q) {
  long r = p->rc;
  p = q;
  if (!p) return r - 1000;
  return r;
}
long const_base(long off) {
  long base = 0;
  long r = *(volatile char *)(base + off);
  if (base == 0) r += 5;
  return r;
}
EOF_OPT
count_br() { "$ANDOC" $1 $2 -fdump-ir -c -o "$dir/dn.o" "$dir/$3.c" 2>&1 | grep -c -E '^ *(cbr|br)\b'; }
a1=$(count_br -O2 "" d40); a2=$(count_br -O2 -fno-delete-null-pointer-checks d40)
a3=$(count_br -O1 "" d40)
b1=$(count_br -O2 "" d41)
# d40: same_block 1 check + dominated 2 compares (x>3 and !p) = 3 branches without the fold, 1 with it.
if [ "$a1" = 1 ] && [ "$a2" = 3 ] && [ "$a3" = 3 ]; then
    echo "ok   dump d40 (null checks $a2 -> $a1 branches)"
else
    echo "FAIL dump d40: expected 1 (on) / 3 (-fno-delete-null-pointer-checks) / 3 (-O1), got $a1 / $a2 / $a3"
    fail=1
fi
# d41: join_check 2, vol 1, reassigned 1 = 4 branches, all kept (const_base folds
# its own check on the constant base and keeps no branch).
if [ "$b1" = 4 ]; then
    echo "ok   dump d41 (all $b1 checks kept)"
else
    echo "FAIL dump d41: expected 4 branches, got $b1"
    fail=1
fi
cat > "$dir/d42.c" <<'EOF_OPT'
struct o { long rc; long tag; };
long pick(struct o **a, struct o **b, long i, int w) {
  struct o *it;
  if (w) { it = a[i]; it->rc++; } else { it = b[i]; it->rc += 2; }
  if (it == 0) return -1;
  return it->tag;
}
EOF_OPT
c1=$(count_br -O2 "" d42); c2=$(count_br -O2 -fno-delete-null-pointer-checks d42)
if [ "$c1" = 1 ] && [ "$c2" = 2 ]; then
    echo "ok   dump d42 (join of dereferences: $c2 -> $c1 branches)"
else
    echo "FAIL dump d42: expected 1 (on) / 2 (off), got $c1 / $c2"; fail=1
fi
# d80: the null-guarded slot lookup. The NULL arm assigns 0 and joins the
# block that branches on the loaded pointer; jump threading sends it straight
# to the failure return, so the join's branch has one (non-constant) input.
count_jmp() { "$ANDOC" -O2 -fdump-ir -c -o "$dir/dj.o" "$dir/d80.c" 2>&1 | grep -c -E '^ *jmp\b'; }
n1=$(count_jmp); n2=$(ANDOC_IR_JT=0 count_jmp)
if [ "$n1" = 0 ] && [ "$n2" = 2 ]; then
    echo "ok   dump d80 (slot lookup: $n2 -> $n1 jumps)"
else
    echo "FAIL dump d80: expected 0 jumps with threading / 2 without, got $n1 / $n2"; fail=1
fi
# s80..s83 against gcc as well.
if command -v gcc >/dev/null; then
    for p in s80 s81 s82 s83; do
        if gcc -O2 -w -o "$dir/$p.gcc" "$dir/$p.c" 2>/dev/null && "$dir/$p.gcc" > "$dir/$p.gcc.out" 2>&1 &&
           { [ "$arch" = aarch64 ] || cmp -s "$dir/$p.gcc.out" "$dir/$p.x86_64.O2.out"; }; then
            echo "ok   $p vs gcc"
        else
            echo "FAIL $p: output differs from gcc"; fail=1
        fi
    done
fi
# s40/s41/s42 against gcc as well.
if command -v gcc >/dev/null; then
    for p in s40 s41 s42; do
        gcc -O2 -w -o "$dir/$p.gcc" "$dir/$p.c" 2>/dev/null && "$dir/$p.gcc" > "$dir/$p.gcc.out" 2>&1
        "$ANDOC" -O2 -fno-delete-null-pointer-checks -o "$dir/$p.nn" "$dir/$p.c" 2>/dev/null && "$dir/$p.nn" > "$dir/$p.nn.out" 2>&1
        if cmp -s "$dir/$p.gcc.out" "$dir/$p.x86_64.O2.out" && cmp -s "$dir/$p.gcc.out" "$dir/$p.nn.out"; then
            echo "ok   $p matches gcc (also -fno-delete-null-pointer-checks)"
        else
            echo "FAIL $p: output differs from gcc"; fail=1
        fi
    done
fi

# s50 and s52 against gcc, then the remat asm checks and a -fPIC shared object.
if [ "$arch" = all ] || [ "$arch" = x86_64 ]; then
    for p in s50 s52; do
        if command -v gcc >/dev/null; then
            if gcc -w -fwrapv -o "$dir/$p.gcc" "$dir/$p.c" -lm && "$dir/$p.gcc" > "$dir/$p.gcc.out" &&
               cmp -s "$dir/$p.gcc.out" "$dir/$p.x86_64.O2.out" && cmp -s "$dir/$p.gcc.out" "$dir/$p.x86_64.O0.out"; then
                echo "ok   $p vs gcc"
            else
                echo "FAIL $p: output differs from gcc"; fail=1
            fi
        fi
    done
    if command -v objdump >/dev/null; then
        # A compare against the address of an extern symbol reads its GOT
        # entry directly: cmp reg, sym@GOTPCREL(%rip), plain GOTPCREL (the
        # linker must not relax an ALU form).
        "$ANDOC" -O2 -fPIC -c -o "$dir/s50.dis.o" "$dir/s50.c"
        objdump -dr --no-show-raw-insn "$dir/s50.dis.o" > "$dir/s50.dis"
        n=$(awk '/<match_many>:/{f=1;next} /^$/{f=0} f' "$dir/s50.dis" | grep -c 'R_X86_64_GOTPCREL[[:space:]]')
        c=$(awk '/<match_many>:/{f=1;next} /^$/{f=0} f' "$dir/s50.dis" | grep -B1 'R_X86_64_GOTPCREL[[:space:]]' | grep -c 'cmp ')
        if [ "$n" -ge 4 ] && [ "$c" = "$n" ]; then
            echo "ok   s50 asm: $n compares read the GOT entry directly"
        else
            echo "FAIL s50 asm: expected cmp reg, sym@GOTPCREL in match_many (got $n relocs, $c cmp)"; fail=1
        fi
    fi
    # The -fPIC object, linked by andoc as a shared object and loaded.
    cat > "$dir/drv.c" <<'EOF_OPT'
#include <dlfcn.h>
#include <stdio.h>
int main(int argc, char **argv) {
  void *h = dlopen(argv[1], RTLD_NOW);
  if (!h) { fprintf(stderr, "%s\n", dlerror()); return 2; }
  int (*f)(void) = (int (*)(void))dlsym(h, "remat_main");
  return f ? f() : 3;
}
EOF_OPT
    if "$ANDOC" -fPIC -O2 -Dmain=remat_main -c -o "$dir/s50.so.o" "$dir/s50.c" 2> "$dir/err" &&
       "$ANDOC" -shared -o "$dir/s50.so" "$dir/s50.so.o" 2>> "$dir/err" &&
       cc -o "$dir/drv" "$dir/drv.c" -ldl 2>> "$dir/err" &&
       "$dir/drv" "$dir/s50.so" > "$dir/s50.so.out" 2>&1 && cmp -s "$dir/s50.so.out" "$dir/s50.x86_64.O0.out"; then
        echo "ok   s50 shared object"
    else
        echo "FAIL s50 shared object"; cat "$dir/err"; fail=1
    fi
fi

# s73 t1 asm: the and of a 64-bit mask, the trunc and the 32-bit and collapse
# into test $0x1 on x's low byte (no and instruction in the function).
if [ "$arch" = all ] || [ "$arch" = x86_64 ]; then
    if command -v objdump >/dev/null; then
        if ! "$ANDOC" -O2 -c -o "$dir/s73.dis.o" "$dir/s73.c" 2> "$dir/err"; then
            echo "FAIL x86_64 s73 asm: andoc -O2 failed"; cat "$dir/err"; fail=1
        else
            body=$(objdump -d --no-show-raw-insn "$dir/s73.dis.o" | awk '$2=="<t1>:"{f=1;next} /^$/{f=0} f')
            if echo "$body" | grep -q 'test *\$0x1,%[a-z0-9]*[bl]\b' && ! echo "$body" | grep -qw 'and'; then
                echo "ok   x86_64 s73 asm: t1 is one test of the low byte"
            else
                echo "FAIL x86_64 s73 asm: t1"; echo "$body"; fail=1
            fi
        fi
    fi
fi

# s90..s95 against gcc (the -O0 and -O2 outputs of both targets are compared
# in run_arch, so this ties both to gcc's output).
if command -v gcc >/dev/null; then
    for p in s90 s91 s92 s93 s94 s95; do
        if gcc -w -fwrapv -o "$dir/$p.gcc" "$dir/$p.c" && "$dir/$p.gcc" > "$dir/$p.gcc.out" 2>&1 &&
           { [ "$arch" = aarch64 ] || cmp -s "$dir/$p.gcc.out" "$dir/$p.x86_64.O2.out"; } &&
           { [ "$arch" = x86_64 ] || [ ! -f "$dir/$p.aarch64.O2.out" ] || cmp -s "$dir/$p.gcc.out" "$dir/$p.aarch64.O2.out"; }; then
            echo "ok   $p vs gcc"
        else
            echo "FAIL $p: output differs from gcc"; fail=1
        fi
    done
fi
# d90/d91 (x86_64): register-to-register moves in the loop body (from the
# target of the loop's backward conditional branch to the branch). d90 is the
# Py_DECREF rotation: one move fewer per iteration with rotation sinking; d91
# has six rotations in one function: six fewer.
loop_movs() {
    local addrs=() insns=() lo=-1 hi=-1 a t n c=0 i a_ ins
    while IFS=$'\t' read -r a_ ins; do
        a=${a_//[: ]/}; [ -n "$a" ] || continue
        a=$((16#$a)); addrs+=("$a"); insns+=("$ins")
        if [[ $ins =~ ^j[a-ln-z][a-z]*\ +([0-9a-f]+)\  ]]; then
            t=$((16#${BASH_REMATCH[1]})); [ "$t" -lt "$a" ] && lo=$t && hi=$a
        fi
    done < <(grep -E '^ +[0-9a-f]+:')
    n=${#addrs[@]}
    for ((i = 0; i < n; i++)); do
        if [ "${addrs[i]}" -ge "$lo" ] && [ "${addrs[i]}" -le "$hi" ] &&
           [[ ${insns[i]} =~ ^mov\ +%r[0-9a-z]+,%r[0-9a-z]+$ ]]; then
            c=$((c + 1))
        fi
    done
    echo $c
}
if { [ "$arch" = all ] || [ "$arch" = x86_64 ]; } && command -v objdump >/dev/null; then
    for d in d90:1 d91:6; do
        p=${d%:*} want=${d#*:}
        # Without the preference for argument registers, which saves some of them too.
        if ANDOC_RA_WANTS=0 "$ANDOC" -O2 -c -o "$dir/$p.on.o" "$dir/$p.c" 2> "$dir/err" &&
           ANDOC_RA_WANTS=0 ANDOC_RA_ROT=0 "$ANDOC" -O2 -c -o "$dir/$p.off.o" "$dir/$p.c" 2>> "$dir/err"; then
            on=$(objdump -d --no-show-raw-insn "$dir/$p.on.o" | loop_movs)
            off=$(objdump -d --no-show-raw-insn "$dir/$p.off.o" | loop_movs)
            if [ "$on" -gt 0 ] && [ $((off - on)) -ge "$want" ]; then
                echo "ok   x86_64 $p asm: $off -> $on moves in the loop"
            else
                echo "FAIL x86_64 $p asm: expected at least $want fewer moves in the loop, got $off -> $on"; fail=1
            fi
        else
            echo "FAIL x86_64 $p asm: andoc -O2 failed"; cat "$dir/err"; fail=1
        fi
    done
fi

if [ $fail -eq 0 ]; then
    echo "opt_check: OK"
else
    echo "opt_check: FAILED"
fi
exit $fail
