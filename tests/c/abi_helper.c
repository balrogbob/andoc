/* Helper compiled by the host compiler and called from abi.c. It defines
 * every aggregate shape abi.c passes around, and calls back into andoc code
 * through function pointers, so both directions of the calling convention
 * are checked against the host's. */
#include <stdarg.h>
#include <stdint.h>
#include "abi_helper.h"

/* --- argument passing: each function returns a checksum-like value --- */
int h_c(S_c s)          { return s.c; }
int h_sc(S_sc s)        { return s.s * 10 + s.c; }
long h_ii(S_ii s)       { return (long)s.a * 100 + s.b; }
long h_ll(S_ll s)       { return s.a * 1000 + s.b; }
long h_lll(S_lll s)     { return s.a * 10000 + s.b * 100 + s.c; }
double h_d(S_d s)       { return s.d * 2; }
double h_ff(S_ff s)     { return s.a * 10 + s.b; }
double h_fff(S_fff s)   { return s.a * 100 + s.b * 10 + s.c; }
double h_dd(S_dd s)     { return s.a * 10 + s.b; }
double h_dl(S_dl s)     { return s.d + (double)s.l * 10; }
double h_ld(S_ld s)     { return (double)s.l + s.d * 10; }
double h_fi(S_fi s)     { return s.f + (double)s.i * 100; }
int h_c3(S_c3 s)        { return s.a[0] * 100 + s.a[1] * 10 + s.a[2]; }
double h_f4(S_f4 s)     { return s.a[0] + s.a[1] * 10 + s.a[2] * 100 + s.a[3] * 1000; }
double h_d3(S_d3 s)     { return s.a[0] + s.a[1] * 10 + s.a[2] * 100; }
double h_d4(S_d4 s)     { return s.a[0] + s.a[1] * 10 + s.a[2] * 100 + s.a[3] * 1000; }
long h_mixarr(S_mixarr s) { return s.n * 1000 + s.tag[0] * 10 + s.tag[4] + s.x * 100000L; }
long h_union_if(U_if u) { return u.i; }
double h_union_dlc(U_dlc u) { return u.d; }
long h_cd(S_cd s)       { return s.c + (long)s.d * 10; }
double h_fd(S_fd s)     { return s.f + s.d * 10; }
double h_ifd(S_ifd s)   { return s.a + s.b * 10 + s.c * 100; }
long h_c9(S_c9 s)       { return s.c[0] + s.c[8] * 100; }

/* --- mixed: many int/double args so aggregates spill to the stack --- */
long h_ints_then_ll(long a, long b, long c, long d, long e, long f, S_ll s, long g) {
    return a + b * 2 + c * 3 + d * 4 + e * 5 + f * 6 + s.a * 7 + s.b * 8 + g * 9;
}
long h_ints_then_lll(long a, long b, long c, long d, long e, long f, long g, long h,
                     S_lll s, long k) {
    return a + b + c + d + e + f + g * 2 + h * 3 + s.a * 4 + s.b * 5 + s.c * 6 + k * 7;
}
double h_dbl_then_fff(double a, double b, double c, double d, double e, double f,
                      double g, double h, S_fff s) {
    return a + b + c + d + e + f + g * 2 + h * 3 + s.a * 4 + s.b * 5 + s.c * 6;
}
double h_mixed_dd(int a, double b, S_dd s, char c, double d) {
    return a + b * 2 + s.a * 3 + s.b * 4 + c * 5 + d * 6;
}
double h_spill_d3(long a, long b, long c, long d, long e, long f, long g, long h,
                  S_d3 s, double x) {
    return a + b + c + d + e + f + g + h + s.a[0] + s.a[1] * 10 + s.a[2] * 100 + x * 1000;
}
double h_spill_f4(long a, long b, long c, long d, long e, long f, long g, long h, long i,
                  S_f4 s) {
    return a + b + c + d + e + f + g + h + i * 2 + s.a[0] + s.a[3] * 1000;
}
long h_spill_c3(int a, int b, int c, int d, int e, int f, int g, int h, S_c3 s, int i) {
    return a + b + c + d + e + f + g + h * 2 + s.a[0] * 1000 + s.a[2] + i * 3;
}

/* --- return values ---------------------------------------------------- */
S_c  r_c(int x)         { S_c r = { (char)x }; return r; }
S_sc r_sc(int x)        { S_sc r = { (short)(x * 3), (char)(x + 1) }; return r; }
S_ii r_ii(int x)        { S_ii r = { x, x * 2 }; return r; }
S_ll r_ll(long x)       { S_ll r = { x, -x }; return r; }
S_lll r_lll(long x)     { S_lll r = { x, x + 1, x + 2 }; return r; }
S_d  r_d(double x)      { S_d r = { x * 0.5 }; return r; }
S_ff r_ff(float x)      { S_ff r = { x, x * 2 }; return r; }
S_fff r_fff(float x)    { S_fff r = { x, x + 1, x + 2 }; return r; }
S_dd r_dd(double x)     { S_dd r = { x, x * 4 }; return r; }
S_dl r_dl(double x)     { S_dl r = { x, 77 }; return r; }
S_ld r_ld(double x)     { S_ld r = { 55, x }; return r; }
S_fi r_fi(float x)      { S_fi r = { x, 9 }; return r; }
S_c3 r_c3(int x)        { S_c3 r = { { (char)x, (char)(x + 1), (char)(x + 2) } }; return r; }
S_f4 r_f4(float x)      { S_f4 r = { { x, x + 1, x + 2, x + 3 } }; return r; }
S_d3 r_d3(double x)     { S_d3 r = { { x, x * 2, x * 3 } }; return r; }
S_d4 r_d4(double x)     { S_d4 r = { { x, x * 2, x * 3, x * 4 } }; return r; }
S_mixarr r_mixarr(int x) { S_mixarr r = { x, { 'a', 'b', 'c', 'd', (char)('e' + x) }, (short)x }; return r; }
U_if r_union_if(int x)  { U_if u; u.i = x; return u; }
U_dlc r_union_dlc(double x) { U_dlc u; u.d = x; return u; }
S_cd r_cd(double x)     { S_cd r = { 'q', x }; return r; }
S_fd r_fd(float x)      { S_fd r = { x, x * 2 }; return r; }
S_ifd r_ifd(int x)      { S_ifd r = { x, 1.5f, x * 0.25 }; return r; }
S_c9 r_c9(int x)        { S_c9 r; int i; for (i = 0; i < 9; i++) r.c[i] = (char)(x + i); return r; }

/* --- callbacks: the helper calls andoc-compiled function pointers ------- */
long cb_call_ints_ll(fp_ints_ll f, long seed) {
    S_ll s = { seed, seed + 1 };
    return f(1, 2, 3, 4, 5, 6, s, 8);
}
long cb_call_ints_lll(fp_ints_lll f, long seed) {
    S_lll s = { seed, seed * 2, seed * 3 };
    return f(1, 2, 3, 4, 5, 6, 7, 8, s, 9);
}
double cb_call_dbl_fff(fp_dbl_fff f, double seed) {
    S_fff s = { 1.0f, 2.0f, 3.0f };
    return f(seed, 1, 2, 3, 4, 5, 6, 7, s);
}
double cb_call_spill_d3(fp_spill_d3 f) {
    S_d3 s = { { 1.0, 2.0, 3.0 } };
    return f(1, 2, 3, 4, 5, 6, 7, 8, s, 0.5);
}
double cb_call_spill_f4(fp_spill_f4 f) {
    S_f4 s = { { 1.0f, 2.0f, 3.0f, 4.0f } };
    return f(1, 2, 3, 4, 5, 6, 7, 8, 9, s);
}
double cb_call_mixed(fp_mixed f) {
    S_dd s = { 1.5, 2.5 };
    return f(1, 2.0, s, 3, 4.0);
}
long cb_ret_ll(fp_ret_ll f, long x) {
    S_ll r = f(x);
    return r.a * 10 + r.b;
}
double cb_ret_dd(fp_ret_dd f, double x) {
    S_dd r = f(x);
    return r.a + r.b * 100;
}
double cb_ret_fff(fp_ret_fff f, float x) {
    S_fff r = f(x);
    return r.a + r.b * 10 + r.c * 100;
}
long cb_ret_lll(fp_ret_lll f, long x) {
    S_lll r = f(x);
    return r.a + r.b * 10 + r.c * 100;
}
long cb_ret_c3(fp_ret_c3 f, int x) {
    S_c3 r = f(x);
    return r.a[0] + r.a[1] * 10 + r.a[2] * 100;
}
double cb_ret_d3(fp_ret_d3 f, double x) {
    S_d3 r = f(x);
    return r.a[0] + r.a[1] * 10 + r.a[2] * 100;
}
double cb_ret_f4(fp_ret_f4 f, float x) {
    S_f4 r = f(x);
    return r.a[0] + r.a[1] * 10 + r.a[2] * 100 + r.a[3] * 1000;
}
double cb_ret_ld(fp_ret_ld f, double x) {
    S_ld r = f(x);
    return (double)r.l + r.d * 10;
}
double cb_ret_dl(fp_ret_dl f, double x) {
    S_dl r = f(x);
    return r.d + (double)r.l * 10;
}
long cb_ret_mixarr(fp_ret_mixarr f, int x) {
    S_mixarr r = f(x);
    return r.n + r.tag[0] * 10 + r.tag[4] + r.x * 100000L;
}
int cb_ret_union(fp_ret_union f, int x) {
    U_if r = f(x);
    return r.i;
}
long cb_ret_cd(fp_ret_cd f, double x) {
    S_cd r = f(x);
    return r.c + (long)r.d * 10;
}
double cb_ret_ifd(fp_ret_ifd f, int x) {
    S_ifd r = f(x);
    return r.a + r.b * 10 + r.c * 100;
}
int cb_c(fp_c f) {
    S_c s = { 42 };
    return f(s);
}

/* --- variadic: the andoc side calls these with aggregates and doubles --- */
long v_ints(int n, ...) {
    va_list ap;
    long sum = 0;
    int i;
    va_start(ap, n);
    for (i = 0; i < n; i++) sum = sum * 3 + va_arg(ap, long);
    va_end(ap);
    return sum;
}
double v_mixed(int n, ...) {
    va_list ap;
    double sum = 0;
    int i;
    va_start(ap, n);
    for (i = 0; i < n; i++) {
        sum += va_arg(ap, int);
        sum += va_arg(ap, double) * 10;
    }
    va_end(ap);
    return sum;
}
long v_struct(int n, ...) {
    va_list ap;
    long sum = 0;
    int i;
    va_start(ap, n);
    for (i = 0; i < n; i++) {
        S_ll s = va_arg(ap, S_ll);
        sum += s.a * 2 + s.b;
    }
    va_end(ap);
    return sum;
}
double v_dbl_struct(int n, ...) {
    va_list ap;
    double sum = 0;
    int i;
    va_start(ap, n);
    for (i = 0; i < n; i++) {
        S_dd s = va_arg(ap, S_dd);
        sum += s.a + s.b * 10;
    }
    va_end(ap);
    return sum;
}
