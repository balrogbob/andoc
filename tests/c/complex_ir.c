/* Complex numbers in the optimizer: values that stay in registers around the
 * unlikely path of a multiplication (infinities), arguments when the registers
 * run out, inlining, loops and tail calls. */
#include "test.h"

typedef float _Complex fc;
typedef double _Complex dc;
#define C(a, b) __builtin_complex((double)(a), (double)(b))
#define CF(a, b) __builtin_complex((float)(a), (float)(b))
#define INF __builtin_inf()
#define NOINLINE __attribute__((noinline))

static int inf(dc z) { return __builtin_isinf(__real__ z) || __builtin_isinf(__imag__ z); }

/* Many integer and floating values are live around both multiplications. */
NOINLINE static long live(const dc *z, const fc *f, int n, double *out) {
  long a = 1, b = 2, c = 3, d = 4, e = 5, g = 6, h = 7, infs = 0;
  double p = 0.5, q = 1.5, r = 2.5, s = 3.5, t = 4.5, u = 5.5, v = 6.5, w = 7.5, x = 8.5, y = 9.5;
  float k = 0.25f, l = 0.75f;
  for (int i = 0; i < n; i++) {
    dc m = z[i] * z[n - 1 - i];
    fc o = f[i] * f[n - 1 - i];
    infs += inf(m) + inf(o);
    a += b; b += c; c += d; d += e; e += g; g += h; h += i;
    p += q; q += r; r += s; s += t; t += u; u += v; v += w; w += x; x += y; y += i;
    k += l; l += k;
  }
  out[0] = p; out[1] = q; out[2] = r; out[3] = s; out[4] = t; out[5] = u; out[6] = v; out[7] = w;
  out[8] = x; out[9] = y; out[10] = k; out[11] = l;
  return (a ^ b << 1 ^ c << 2 ^ d << 3 ^ e << 4 ^ g << 5 ^ h << 6) * 100 + infs;
}

static void preserved(void) {
  enum { N = 8 };
  dc z[N], zi[N];
  fc f[N], fi[N];
  double a[12], b[12];
  for (int i = 0; i < N; i++) {
    z[i] = C(i, 1); f[i] = CF(1, i);
    zi[i] = i & 1 ? C(INF, __builtin_nan("")) : C(1, i);
    fi[i] = i & 2 ? CF(__builtin_nanf(""), INF) : CF(i + 1, 1);
  }
  long r = live(z, f, N, a), ri = live(zi, fi, N, b);
  ASSERT(0, r % 100); ASSERT(16, ri % 100); ASSERT(r / 100, ri / 100);
  for (int i = 0; i < 12; i++) ASSERT_DBL(a[i], b[i]);
}

/* 7 floating registers taken, 8 taken, a structure among the arguments. */
struct three { double x, y; float z; };
struct one { fc f; };
NOINLINE static dc seven(double a, dc b, float c, dc d, double e, dc f, double g, int n, fc h) {
  return a + 2 * b + 3 * c + 4 * d + 5 * e + 6 * f + 7 * g + 8 * n + 9 * h;
}
NOINLINE static fc eight(fc a, fc b, fc c, fc d, fc e, fc f, fc g, fc h, fc i, float j, dc k) {
  return a + 2 * b + 3 * c + 4 * d + 5 * e + 6 * f + 7 * g + 8 * h + 9 * i + 10 * j + 11 * k;
}
NOINLINE static dc mixed(struct three s, dc a, struct one t, fc b, dc c) {
  return s.x + s.y * a + s.z * t.f + b * c;
}
NOINLINE static dc unused(dc a, dc b, fc c, dc d) { (void)a; (void)c; return __imag__ b + d; }

static void arguments(void) {
  ASSERT_TRUE(seven(1, C(2, 3), 4, C(5, 6), 7, C(8, 9), 10, 11, CF(12, 13)) == C(386, 201));
  ASSERT_TRUE(eight(CF(1, 0), CF(1, 1), CF(1, 2), CF(1, 3), CF(1, 4), CF(1, 5), CF(1, 6), CF(1, 7),
                    CF(1, 8), 1, C(1, 9)) == CF(66, 339));
  struct three s = {1, 2, 3};
  struct one t = {CF(1, 1)};
  ASSERT_TRUE(mixed(s, C(4, 5), t, CF(0, 1), C(1, 2)) == C(10, 14));
  ASSERT_TRUE(unused(1, C(2, 3), 4, C(5, 6)) == C(8, 6));
}

/* Inlined, through a pointer, in a loop, recursive */
static inline dc square(dc z) { return z * z; }
static inline fc scale(fc z, float k) { __real__ z *= k; __imag__ z *= k; return z; }
static dc horner(const double *c, int n, dc x) {
  dc s = 0;
  while (n--) s = s * x + c[n];
  return s;
}
static dc power(dc b, unsigned n, dc acc) { return n ? power(square(b), n >> 1, n & 1 ? acc * b : acc) : acc; }
static dc pick(int n, dc a, dc b) { if (n > 2) return a; if (n < 0) return -b; return n ? b : ~a; }
static void swap(dc *a, dc *b) { dc t = *a; *a = *b; *b = t; }

static void inlined(void) {
  static const double c[] = {1, 2, 3, 4};
  ASSERT_TRUE(square(C(1, 2)) == C(-3, 4) && scale(CF(1, 2), 3) == CF(3, 6));
  ASSERT_TRUE(horner(c, 4, C(0, 1)) == C(-2, -2) && power(C(1, 1), 10, 1) == C(0, 32));
  ASSERT_TRUE(pick(3, 1i, 2) == 1i && pick(-1, 1i, 2) == -2 && pick(0, 1i, 2) == -1i && pick(1, 1i, 2) == 2);
  dc a = 1, b = 2i;
  swap(&a, &b);
  ASSERT_TRUE(a == 2i && b == 1);
  dc (*volatile fn)(dc) = square;
  ASSERT_TRUE(fn(C(0, 2)) == -4 && inf(fn(C(INF, INF))));
  /* A step of a Fourier transform with exact factors */
  dc x[4] = {1, 2, 3, 4}, y[4] = {0};
  static const dc w[4] = {1, -1i, -1, 1i};
  for (int i = 0; i < 4; i++)
    for (int j = 0; j < 4; j++)
      y[i] += x[j] * w[i * j & 3];
  ASSERT_TRUE(y[0] == 10 && y[1] == C(-2, 2) && y[2] == -2 && y[3] == C(-2, -2));
  /* Both results of a call in a loop, one of them unused */
  double re = 0;
  for (int i = 0; i < 5; i++) re += __real__ seven(i, i, 0, 0, 0, 0, 0, 0, 0);
  ASSERT_DBL(30, re);
}

int main(void) {
  preserved();
  arguments();
  inlined();
  printf("OK\n");
  return 0;
}
