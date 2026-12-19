// arch: x86_64
// x87 80-bit long double on x86_64 Linux (glibc / gcc layout: 16 bytes, 16
// aligned, 10 significant bytes). Classes: a scalar long double and a struct
// or union whose only eightbytes are X87/X87UP are passed in memory and
// returned in st(0); anything that merges an X87 eightbyte with SSE is MEMORY,
// and with INTEGER it is INTEGER (psABI 3.2.3). The padding bytes 10..15 are
// unspecified, so only the 10 significant bytes are compared.
#include <stdarg.h>
#include "../common.h"

typedef long double LDT;
typedef struct { LDT a, b; } LD2;     // 32 bytes: MEMORY
typedef struct { LDT a; } LD1;        // X87, X87UP: returned in st(0)
typedef struct { LDT a; int b; } LDI; // 32 bytes: MEMORY
typedef union { LDT x; long l[2]; } ULI;   // INTEGER, INTEGER
typedef union { LDT x; double d; } UXD;    // X87 merged with SSE: MEMORY
typedef struct { float a; } F1;
typedef struct { double a, b; } D2;

static void show_ldt(const char *tag, const void *p) { show_bytes(tag, p, LDSZ); }

#ifdef ABI_CALLEE
// Thirteen named arguments: eight SSE registers are not used by long double,
// which always goes on the stack; the rest of the scalars and the structs
// interleave with it. The variadic tail repeats the same kinds.
LD1 named(LDT a, double b, LDT c, F1 d, LD1 e, D2 f, int g, LDT h, LDT i,
          LDT j, LDT k, LD2 m, double n, LDT p, double q, LD1 s, int t,
          float u, LDT v, ...) {
  va_list ap;
  va_start(ap, v);
  show_ldt("a", &a);
  printf("b=%.17g\n", b);
  show_ldt("c", &c);
  show_bytes("d", &d, sizeof d);
  show_ldt("e", &e);
  show_bytes("f", &f, sizeof f);
  printf("g=%d\n", g);
  show_ldt("h", &h);
  show_ldt("i", &i);
  show_ldt("j", &j);
  show_ldt("k", &k);
  show_ldt("m a", &m.a);
  show_ldt("m b", &m.b);
  printf("n=%.17g p=%.21Lg q=%.17g t=%d u=%.9g\n", n, p, q, t, u);
  show_ldt("s", &s);
  show_ldt("v", &v);
  for (int i2 = 0; i2 < 6; i2++) {
    int kind = va_arg(ap, int);
    if (kind == 0) {
      LDT x = va_arg(ap, LDT);
      show_ldt("va ldt", &x);
      printf("va ldt %.21Lg %Lf %Lg %La\n", x, x, x, x);
    } else if (kind == 1) {
      LD1 x = va_arg(ap, LD1);
      show_ldt("va ld1", &x);
    } else if (kind == 2) {
      LD2 x = va_arg(ap, LD2);
      show_ldt("va ld2 a", &x.a);
      show_ldt("va ld2 b", &x.b);
    } else if (kind == 3) {
      printf("va dbl %.17g\n", va_arg(ap, double));
    } else if (kind == 4) {
      LDI x = va_arg(ap, LDI);
      show_ldt("va ldi a", &x.a);
      printf("va ldi b %d\n", x.b);
    } else {
      LDT x = va_arg(ap, LDT);
      printf("va tail %.21Lg\n", x);
    }
  }
  va_end(ap);
  return s;
}

LDT ret_ldt(LDT x) { return x * 2; }
LD2 ret_ld2(LDT x) { LD2 r = {x, -x}; return r; }
LDI ret_ldi(LDT x) { LDI r = {x + 1, 7}; return r; }
ULI pass_uli(ULI u, LDT x) {
  show_ldt("uli x", &u.x);
  printf("uli l %ld %ld\n", u.l[0], u.l[1]);
  ULI r;
  r.l[0] = u.l[1];
  r.l[1] = u.l[0] + 1;
  return r;
}
UXD pass_uxd(UXD u) {
  printf("uxd d %.17g\n", u.d);
  return u;
}
// Recursion: every level returns a long double in st(0) to its caller.
LDT fact(int n) {
  if (n <= 1)
    return 1;
  return (LDT)n * fact(n - 1);
}
// An unnamed long double in the middle of the int/double sequence.
LDT mix_args(int a, LDT b, double c, long d, LDT e, float f, LD1 g, UXD h) {
  printf("mix %d %.21Lg %.17g %ld %.21Lg %.9g\n", a, b, c, d, e, f);
  show_ldt("mix g", &g);
  return b + e + g.a;
}
#else
LD1 named(LDT a, double b, LDT c, F1 d, LD1 e, D2 f, int g, LDT h, LDT i,
          LDT j, LDT k, LD2 m, double n, LDT p, double q, LD1 s, int t,
          float u, LDT v, ...);
LDT ret_ldt(LDT x);
LD2 ret_ld2(LDT x);
LDI ret_ldi(LDT x);
ULI pass_uli(ULI u, LDT x);
UXD pass_uxd(UXD u);
LDT fact(int n);
LDT mix_args(int a, LDT b, double c, long d, LDT e, float f, LD1 g, UXD h);

int main(void) {
  LD2 m = {(LDT)1.25L, (LDT)-2.5L};
  LD1 e = {(LDT)4.25L};
  F1 d = {0.5f};
  D2 f = {0.25, -8.0};
  LD1 s = {(LDT)-9.0L};
  LDT v = (LDT)7.0L;
  LDI li = {(LDT)8.5L, 42};
  LD1 r = named((LDT)6.5L, 2.0, (LDT)1.0L, d, e, f, 11, (LDT)2.25L,
                (LDT)3.0L, (LDT)4.0L, (LDT)5.0L, m, 9.5, (LDT)0.5L, 0.125, s,
                -3, 3.25f, v, 0, (LDT)1.5L, 1, e, 2, m, 3, 6.25, 4, li, 5,
                (LDT)-0.0L);
  show_ldt("ret named", &r);
  LDT x = ret_ldt((LDT)-1.75L);
  show_ldt("ret ldt", &x);
  printf("ret ldt %.21Lg\n", x);
  LD2 y = ret_ld2((LDT)3.0L);
  show_ldt("ret ld2 a", &y.a);
  show_ldt("ret ld2 b", &y.b);
  LDI z = ret_ldi((LDT)0.5L);
  show_ldt("ret ldi a", &z.a);
  printf("ret ldi b %d\n", z.b);

  ULI u;
  u.l[0] = 0x1122334455667788L;
  u.l[1] = -5;
  ULI ur = pass_uli(u, (LDT)1.0L);
  printf("ret uli %ld %ld\n", ur.l[0], ur.l[1]);
  UXD ux;
  ux.d = 2.75;
  UXD uxr = pass_uxd(ux);
  printf("ret uxd %.17g\n", uxr.d);

  // Results ignored, 20 times: each must pop st(0) or the x87 stack overflows.
  LDT acc = 0;
  for (int i = 0; i < 20; i++) {
    ret_ldt((LDT)i);
    ret_ld2((LDT)i);
    ret_ldi((LDT)i);
    acc += (LDT)i;
  }
  printf("acc %.21Lg\n", acc);
  LDT after = ret_ldt((LDT)1.0L) + ret_ldt((LDT)2.0L);
  printf("after %.21Lg\n", after);

  LDT fv = fact(20);
  printf("fact %.21Lg\n", fv);
  LDT mv = mix_args(1, (LDT)2.5L, 3.5, 4, (LDT)5.5L, 6.5f, e, ux);
  printf("mix ret %.21Lg\n", mv);
  return 0;
}
#endif
