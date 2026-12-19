// Variadic calls: the callee is compiled by one compiler and the caller by the
// other. Each argument carries a kind code, and the callee reads it back with
// va_arg using the matching type. Composite kinds cover HFAs, long double
// HFAs, by-value structs of 16 bytes and smaller, over-aligned structs, and
// structs passed by reference.
#include <stdarg.h>
#include "../common.h"

// On x86_64 Linux andoc's long double is binary128 (an SSE-class value) and
// gcc's is x87 80-bit (memory class), so long double arguments are not
// compared there. NO_LDBL leaves them out of the calls, and vnamed does not
// print its LD2 bytes. Everything else is still checked.
#if defined(__x86_64__)
#define NO_LDBL 1
#endif

typedef struct { float a, b, c; } F3;
typedef struct { double a, b; } D2;
typedef struct { long double a, b; } LD2;
typedef struct { long double a; } LD1;
typedef struct { long x, y; } __attribute__((aligned(16))) A16;
typedef struct { unsigned char b[17]; } B17;
typedef struct { long a; double b; } MI;
typedef struct { float a; } F1;

enum { K_INT, K_LONG, K_DBL, K_LDBL, K_F3, K_D2, K_LD2, K_LD1, K_A16, K_B17,
       K_MI, K_F1, K_DBL8 };

#ifdef ABI_CALLEE
void vcallee(int n, ...) {
  va_list ap;
  va_start(ap, n);
  for (int i = 0; i < n; i++) {
    int k = va_arg(ap, int);
    switch (k) {
    case K_INT:  printf("int %d\n", va_arg(ap, int)); break;
    case K_LONG: printf("long %ld\n", va_arg(ap, long)); break;
    case K_DBL:  printf("dbl %.17g\n", va_arg(ap, double)); break;
    case K_LDBL: { long double v = va_arg(ap, long double); show_bytes("ldbl", &v, LDSZ); break; }
    case K_F3: { F3 v = va_arg(ap, F3); show_bytes("f3", &v, sizeof v); break; }
    case K_D2: { D2 v = va_arg(ap, D2); show_bytes("d2", &v, sizeof v); break; }
    case K_LD2: { LD2 v = va_arg(ap, LD2); show_bytes("ld2 a", &v.a, LDSZ); show_bytes("ld2 b", &v.b, LDSZ); break; }
    case K_LD1: { LD1 v = va_arg(ap, LD1); show_bytes("ld1", &v.a, LDSZ); break; }
    case K_A16: { A16 v = va_arg(ap, A16); show_bytes("a16", &v, sizeof v); break; }
    case K_B17: { B17 v = va_arg(ap, B17); show_bytes("b17", &v, sizeof v); break; }
    case K_MI: { MI v = va_arg(ap, MI); printf("mi %ld %.17g\n", v.a, v.b); break; }
    case K_F1: { F1 v = va_arg(ap, F1); show_bytes("f1", &v, sizeof v); break; }
    case K_DBL8: printf("dbl8 %.17g\n", va_arg(ap, double)); break;
    }
  }
  va_end(ap);
}

// Named arguments that use up the FP registers (NSRN = 8) and an LD2 that
// spills to the stack: the variadic doubles after them are on the stack too.
void vnamed(double a0, double a1, double a2, double a3, double a4, double a5,
            double a6, double a7, LD2 x, int n, ...) {
  va_list ap;
  va_start(ap, n);
  printf("named %.17g %.17g %.17g %.17g %.17g %.17g %.17g %.17g n=%d\n", a0,
         a1, a2, a3, a4, a5, a6, a7, n);
#ifndef NO_LDBL
  show_bytes("named x a", &x.a, LDSZ);
  show_bytes("named x b", &x.b, LDSZ);
#endif
  for (int i = 0; i < n; i++)
    printf("vn %.17g\n", va_arg(ap, double));
  va_end(ap);
}
#else
void vcallee(int n, ...);
void vnamed(double, double, double, double, double, double, double, double,
            LD2, int, ...);
static void run_varargs(void) {
  F3 f = {1.5f, 2.5f, 3.5f};
  D2 d = {4.25, -5.5};
  LD2 l2 = {{1.25L}, {-2.5L}};
  LD1 l1 = {{3.75L}};
  A16 a = {11, 12};
  B17 b;
  MI m = {7, 8.5};
  F1 f1 = {0.75f};
  long double ld = 6.5L;
  fill(&b, sizeof b, 63);
#ifdef NO_LDBL
  vcallee(10, K_INT, 1, K_LONG, 2L, K_DBL, 3.25, K_F3, f, K_D2, d, K_A16, a,
          K_B17, b, K_MI, m, K_F1, f1, K_DBL8, 9.5);
  vcallee(9, K_DBL, 1.0, K_DBL, 2.0, K_DBL, 3.0, K_DBL, 4.0, K_DBL, 5.0,
          K_DBL, 6.0, K_DBL, 7.0, K_DBL, 8.0, K_DBL, 0.5);
  vcallee(1, K_F3, f);
#else
  vcallee(13, K_INT, 1, K_LONG, 2L, K_DBL, 3.25, K_LDBL, ld, K_F3, f, K_D2, d,
          K_LD2, l2, K_LD1, l1, K_A16, a, K_B17, b, K_MI, m, K_F1, f1, K_DBL8,
          9.5);
  vcallee(9, K_DBL, 1.0, K_DBL, 2.0, K_DBL, 3.0, K_DBL, 4.0, K_DBL, 5.0,
          K_DBL, 6.0, K_DBL, 7.0, K_DBL, 8.0, K_LDBL, ld);
  vcallee(2, K_LD2, l2, K_F3, f);
#endif
  // The MI struct needs two GP registers but only x7 is left: it goes on the
  // stack, and the later integer arguments go on the stack too.
  vcallee(5, K_LONG, 1L, K_LONG, 2L, K_LONG, 3L, K_MI, m, K_LONG, 9L);
  vnamed(1, 2, 3, 4, 5, 6, 7, 8, l2, 3, 9.5, 10.25, -11.5);
}

int main(void) {
  run_varargs();
  return 0;
}
#endif
