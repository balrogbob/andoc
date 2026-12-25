// Vector types: GNU's operators, initializers, elements, casts and shuffles.
// The hash at the end is that of gcc's results; with -DSHOW they are printed.
#include <stdio.h>
#include <string.h>

typedef signed char v16qi __attribute__((vector_size(16)));
typedef unsigned char v16qu __attribute__((vector_size(16)));
typedef short v8hi __attribute__((vector_size(16)));
typedef unsigned short v8hu __attribute__((vector_size(16)));
typedef int v4si __attribute__((vector_size(16)));
typedef unsigned v4su __attribute__((vector_size(16)));
typedef long long v2di __attribute__((vector_size(16)));
typedef unsigned long long v2du __attribute__((vector_size(16)));
typedef float v4sf __attribute__((vector_size(16)));
typedef double v2df __attribute__((vector_size(16)));
typedef signed char v8qi __attribute__((vector_size(8)));
typedef unsigned char v8qu __attribute__((vector_size(8)));
typedef short v4hi __attribute__((vector_size(8)));
typedef unsigned short v4hu __attribute__((vector_size(8)));
typedef int v2si __attribute__((vector_size(8)));
typedef unsigned v2su __attribute__((vector_size(8)));
typedef float v2sf __attribute__((vector_size(8)));
typedef long long v1di __attribute__((vector_size(8)));
typedef double v1df __attribute__((vector_size(8)));

static unsigned hash = 1;
static void show(char *what, void *p, int n) {
  for (int i = 0; i < n; i++)
    hash = (hash ^ ((unsigned char *)p)[i]) * 16777619;
#ifdef SHOW
  printf("%s:", what);
  for (int i = 0; i < n; i++)
    printf("%s%02x", i % 4 ? "" : " ", ((unsigned char *)p)[i]);
  printf("\n");
#endif
}
#define P(...) do { __typeof__(__VA_ARGS__) r_ = (__VA_ARGS__); show(#__VA_ARGS__, &r_, sizeof(r_)); } while (0)

static unsigned seed = 12345;
static unsigned rnd(void) { return seed = seed * 1103515245 + 12345, seed >> 8; }
static void fill(void *p, int n) {
  for (int i = 0; i < n; i++)
    ((unsigned char *)p)[i] = rnd() % 5 == 0 ? (rnd() & 1 ? 0xff : 0x80) : rnd();
}

#define INTS(T, S, bits) do { \
  T a, b, c; fill(&a, sizeof a); fill(&b, sizeof b); b[1] = a[1]; b[0] = 5; \
  volatile int vn = 3; int n = vn; \
  T cnt; for (unsigned i = 0; i < sizeof(T) / sizeof(a[0]); i++) cnt[i] = i % bits; \
  P(a + b); P(a - b); P(a * b); P(a & b); P(a | b); P(a ^ b); P(~a); P(-a); P(~a & b); \
  P(a << 3); P(a >> 3); P(a << n); P(a >> n); P(a << cnt); P(a >> cnt); P(a << 0); P(a >> (bits - 1)); \
  P(a == b); P(a != b); P(a < b); P(a <= b); P(a > b); P(a >= b); \
  P(a + 1); P(2 - a); P(a * 7); \
  for (unsigned i = 0; i < sizeof(T) / sizeof(a[0]); i++) if (b[i] == 0 || b[i] == (S)-1) b[i] = 3; \
  P(a / b); P(a % b); P(a / 3); \
  c = a; c += b; c ^= a; c <<= 1; c -= 1; P(c); c++; P(c); --c; P(c); \
  c[1] = 9; c[n % (sizeof(T) / sizeof(a[0]))] += 2; P(c); P(c[1]); P(c[0]); P((S)(c[n & 1] + 1)); \
  c = (T){1, n}; P(c); c = (T){n}; P(c); \
} while (0)

#define FLOATS(T, S) do { \
  T a, b, c; volatile S x = 1.5; \
  for (unsigned i = 0; i < sizeof(T) / sizeof(S); i++) a[i] = (S)i * 1.25f - 1, b[i] = 3 - (S)i; \
  b[0] = a[0]; \
  P(a + b); P(a - b); P(a * b); P(a / (b + 100)); P(-a); P(a * 2); P(a + x); P(1 - a); \
  P(a == b); P(a != b); P(a < b); P(a <= b); P(a > b); P(a >= b); \
  c = a; c *= b; c[0] = 7; c[x == 1.5] -= 1; P(c); P(c[0]); P(c[sizeof(T) / sizeof(S) - 1]); \
  c = (T){x}; P(c); c = (T){x, x}; P(c); c = (T){x, 2}; P(c); \
} while (0)

static v4si table[] = {{1, 2, 3, 4}, {5, 6}, {0, 0, 7}};
static v4sf fc = {1, 2.5, -3};
static v4si computed = {1 * 3 + 10, 2 * 3 + 20};
struct wrap { char c; v4si v; v2sf f; } w = {1, {2, 3, 4, 5}, {6, 7}};

static v4si pass(v4si a, int k, v2sf f, v4si b) { return a * k + b + (int)f[1]; }
static struct wrap swap(struct wrap x) { x.v = -x.v; x.f[0] = x.c; return x; }

int main(void) {
  INTS(v16qi, signed char, 8);
  INTS(v16qu, unsigned char, 8);
  INTS(v8hi, short, 16);
  INTS(v8hu, unsigned short, 16);
  INTS(v4si, int, 32);
  INTS(v4su, unsigned, 32);
  INTS(v2di, long long, 64);
  INTS(v2du, unsigned long long, 64);
  INTS(v8qi, signed char, 8);
  INTS(v8qu, unsigned char, 8);
  INTS(v4hi, short, 16);
  INTS(v4hu, unsigned short, 16);
  INTS(v2si, int, 32);
  INTS(v2su, unsigned, 32);
  FLOATS(v4sf, float);
  FLOATS(v2df, double);
  FLOATS(v2sf, float);

  v1di o = {5};
  P(o + 3); P(o * 7); P(o >> 1); P(o == 5);
  v1df od = {2.5};
  P(od * od);

  show("table", table, sizeof table);
  P(fc); P(computed); P(table[1][1]);
  P(pass(table[0], 3, (v2sf){1, 2}, table[1]));
  P(swap(w).v); P(swap(w).f);
  long long ll = 0x1122334455667788;
  P((v8qi)ll); P((long long)(v2si){1, 2});
  P((v16qi)table[0]); P((v4si)fc);
  __int128 q = (__int128)(v2di){3, 4};
  P(q); P((v4si)(q + 1));

  v16qi m, z; fill(&m, 16); fill(&z, 16);
  v16qi rev = {15, 14, 13, 12, 11, 10, 9, 8, 7, 6, 5, 4, 3, 2, 1, 0};
  P(__builtin_shuffle(m, rev));
  P(__builtin_shuffle(m, z, rev * 3));
  P(__builtin_shuffle(m, (v16qi){1, 1, 3, 3, 5, 5, 0, 7, 8, 9, 10, 11, 12, 31, 14, 15}));
  volatile int k = 1;
  P(__builtin_shuffle(table[0], table[1], (v4si){k, 5, 0, 6}));
  P(__builtin_convertvector(table[0], v4sf));
  P(__builtin_convertvector(fc * 3, v4si));
  P(__builtin_convertvector(m, v16qu));
  P(__builtin_convertvector((v4hi)ll, v4si));
  P(__builtin_convertvector((v4hu)ll, v4si));
  P(__builtin_convertvector(table[1], v4hi));
  P(__builtin_convertvector((v2si){-1, 2}, v2df));
  P(__builtin_convertvector((v2df){-1.5, 2}, v2sf));
  P(__builtin_convertvector((v2df){-1.5, 2} * k, v2si));
  P(__builtin_convertvector((v2di){-1, 2} * k, v2df));

  v4si *pv = table;
  (*pv++)[2] = 77;
  (*pv)[k] ^= 3;
  int *e = &(*pv)[3];
  *e = 8;
  show("table", table, sizeof table);
  P(k ? table[0] : table[1]);
  if (hash != 0xfdb46c30) {
    printf("hash %#x\n", hash);
    return 1;
  }
  printf("OK\n");
  return 0;
}
