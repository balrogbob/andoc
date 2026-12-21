// andoc half of the C++ exception test (see cxx_main.cpp). Every function
// here is unwound by mingw-w64's SEH personality through andoc's .pdata.
int cxx_catch(int (*fn)(int), int arg);
void cxx_throw(int v);

volatile int andoc_bad;
volatile int andoc_depth;
volatile int seed = 3;
volatile double dseed = 1.25;

typedef struct { long long a, b, c; double d; } Big;   // returned through a hidden pointer

__attribute__((noinline)) static Big a_sret(int x) {
  Big r = {x, x + 1, x + 2, x * 0.5};
  andoc_depth++;
  cxx_throw(77);
  r.a += x;
  return r;
}

__attribute__((noinline)) int a_sret_caller(int x) {
  Big b = a_sret(x);
  return (int)(b.a + b.b + b.c + b.d);
}

__attribute__((noinline)) int a_many(int a, int b, int c, int d, int e, int f, int g, int h, int i,
                                     int j, double k, double l) {
  return a_sret_caller(a + b + c + d + e + f + g + h + i + j + (int)(k + l)) + a - j;
}

__attribute__((noinline)) int a_var(int n, ...) {
  __builtin_va_list ap;
  __builtin_va_start(ap, n);
  int s = 0;
  for (int i = 0; i < n; i++)
    s += __builtin_va_arg(ap, int);
  double d = __builtin_va_arg(ap, double);
  __builtin_va_end(ap);
  return a_many(s, 1, 2, 3, 4, 5, 6, 7, 8, 9, d, 0.25) + n;
}

__attribute__((noinline)) int a_vla(int n) {
  volatile char v[n];
  volatile char *p = __builtin_alloca(n + 100);
  v[0] = 1;
  p[0] = 2;
  int r = a_var(3, n, (int)v[0], (int)p[0], 1.5);
  return r + v[n - 1] + p[n];
}

__attribute__((noinline)) int a_big(int x) {
  volatile char big[20000];
  big[0] = (char)x;
  big[19999] = 3;
  return a_vla(x + 10) + big[0] + big[19999];
}

// Values live across the call in callee-saved registers at -O2.
__attribute__((noinline)) int a_chain(int x) {
  long a = seed + x, b = seed * 2, c = seed * 3, d = seed * 5, e = seed * 7, f = seed * 11,
       g = seed * 13, h = seed * 17;
  double p = dseed, q = dseed * 2, r = dseed * 3, s = dseed * 4, t = dseed * 5, u = dseed * 6,
         v = dseed * 7, w = dseed * 8;
  int k = a_big(x);
  return k + (int)(a + b + c + d + e + f + g + h) + (int)(p + q + r + s + t + u + v + w);
}

int a_top(int x) {
  long a = seed + x, b = seed * 2, c = seed * 3, d = seed * 5, e = seed * 7, f = seed * 11,
       g = seed * 13, h = seed * 17, i = seed * 19;
  double p = dseed, q = dseed * 2, r = dseed * 3, s = dseed * 4, t = dseed * 5, u = dseed * 6,
         v = dseed * 7, w = dseed * 8, y = dseed * 9, z = dseed * 10;
  int got = cxx_catch(a_chain, x);
  if (got != 1077)
    andoc_bad = 1;
  long sum = a + b * 2 + c * 3 + d * 4 + e * 5 + f * 6 + g * 7 + h * 8 + i * 9;
  double ds = p + q * 2 + r * 3 + s * 4 + t * 5 + u * 6 + v * 7 + w * 8 + y * 9 + z * 10;
  if (sum != 3 + x + 3 * (2 * 2 + 3 * 3 + 5 * 4 + 7 * 5 + 11 * 6 + 13 * 7 + 17 * 8 + 19 * 9))
    andoc_bad = 2;
  if (ds != 1.25 * (1 + 4 + 9 + 16 + 25 + 36 + 49 + 64 + 81 + 100))
    andoc_bad = 3;
  // Not caught here: the exception goes through this frame to main.
  return a_chain(x) + (int)sum + (int)ds;
}
