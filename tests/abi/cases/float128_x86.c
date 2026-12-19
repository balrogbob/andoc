// arch: x86_64
// binary128 long double on x86_64: scalars, structs of one and two long
// doubles, mixes with float/double/int, more than 8 SSE arguments, stack
// spills, varargs and returns. The andoc codegen uses IEEE binary128 for long
// double on x86_64, which is the Android ABI; it is the same psABI class as
// gcc's __float128 (SSE, one xmm register, 16-byte slots). So the gcc side is
// built with __float128. gcc's x87 long double (the Linux ABI) is a different
// ABI and is not what this case compares.
#include <stdarg.h>
#include "../common.h"

#if defined(__andoc__)
typedef long double LDT;
#else
typedef __float128 LDT;
#endif

typedef struct { LDT a, b; } LD2;
typedef struct { LDT a; } LD1;
typedef struct { float a; } F1;
typedef struct { double a, b; } D2;
typedef struct { float a, b, c; } F3;
typedef struct { long a; double b; } MI;

#ifdef ABI_CALLEE
// Thirteen named arguments: eight SSE registers, then the rest on the stack
// (LD2 is MEMORY class). The variadic tail repeats the same kinds.
LD1 named(LDT a, double b, LDT c, F1 d, LD1 e, D2 f, int g, LDT h, LDT i,
          LDT j, LDT k, LD2 m, double n, F3 o, LDT p, double q, LD1 s, MI t,
          float u, LDT v, ...) {
  va_list ap;
  va_start(ap, v);
  show_bytes("a", &a, sizeof a);
  printf("b=%.17g\n", b);
  show_bytes("c", &c, sizeof c);
  show_bytes("d", &d, sizeof d);
  show_bytes("e", &e, sizeof e);
  show_bytes("f", &f, sizeof f);
  printf("g=%d\n", g);
  show_bytes("h", &h, sizeof h);
  show_bytes("i", &i, sizeof i);
  show_bytes("j", &j, sizeof j);
  show_bytes("k", &k, sizeof k);
  show_bytes("m", &m, sizeof m);
  printf("n=%.17g\n", n);
  show_bytes("o", &o, sizeof o);
  show_bytes("p", &p, sizeof p);
  printf("q=%.17g\n", q);
  show_bytes("s", &s, sizeof s);
  show_bytes("t", &t, sizeof t);
  printf("u=%.9g\n", u);
  show_bytes("v", &v, sizeof v);
  for (int i2 = 0; i2 < 6; i2++) {
    int kind = va_arg(ap, int);
    if (kind == 0) {
      LDT x = va_arg(ap, LDT);
      show_bytes("va ldt", &x, sizeof x);
    } else if (kind == 1) {
      LD1 x = va_arg(ap, LD1);
      show_bytes("va ld1", &x, sizeof x);
    } else if (kind == 2) {
      LD2 x = va_arg(ap, LD2);
      show_bytes("va ld2 a", &x.a, sizeof x.a);
      show_bytes("va ld2 b", &x.b, sizeof x.b);
    } else if (kind == 3) {
      F1 x = va_arg(ap, F1);
      show_bytes("va f1", &x, sizeof x);
    } else if (kind == 4) {
      printf("va dbl %.17g\n", va_arg(ap, double));
    } else {
      F3 x = va_arg(ap, F3);
      show_bytes("va f3", &x, sizeof x);
    }
  }
  va_end(ap);
  LD1 r = {s.a};
  return r;
}

LDT ret_ldt(LDT x) { return x * 2; }
LD2 ret_ld2(LDT x) { LD2 r = {x, -x}; return r; }
#else
LD1 named(LDT a, double b, LDT c, F1 d, LD1 e, D2 f, int g, LDT h, LDT i,
          LDT j, LDT k, LD2 m, double n, F3 o, LDT p, double q, LD1 s, MI t,
          float u, LDT v, ...);
LDT ret_ldt(LDT x);
LD2 ret_ld2(LDT x);

int main(void) {
  LD2 m = {(LDT)1.25, (LDT)-2.5};
  LD1 e = {(LDT)4.25};
  F1 d = {0.5f};
  D2 f = {0.25, -8.0};
  F3 o = {1.0f, 2.0f, 3.0f};
  MI t = {9, 2.5};
  LD1 s = {(LDT)-9.0};
  LD1 r = named((LDT)6.5, 2.0, (LDT)1.0, d, e, f, 11, (LDT)2.25, (LDT)3.0,
                (LDT)4.0, (LDT)5.0, m, 9.5, o, (LDT)0.5, 0.125, s, t, 3.25f,
                (LDT)7.0, 0, (LDT)1.5, 1, e, 2, m, 3, d, 4, 6.25, 5, o);
  show_bytes("ret named", &r, sizeof r);
  LDT x = ret_ldt((LDT)-1.75);
  show_bytes("ret ldt", &x, sizeof x);
  LD2 y = ret_ld2((LDT)3.0);
  show_bytes("ret ld2 a", &y.a, sizeof y.a);
  show_bytes("ret ld2 b", &y.b, sizeof y.b);
  return 0;
}
#endif
