/* math_decl.h - what math_d.c, math_f.c and math_l.c use of <math.h>, and the
 * declarations of what they define. */

/* The C library's functions. */
#define D1(n) C23_EXTERN double n(double); C23_EXTERN long double n##l(long double);
#define D2(n) C23_EXTERN double n(double, double); \
  C23_EXTERN long double n##l(long double, long double);
D1(sin) D1(cos) D1(tan) D1(asin) D1(acos) D1(atan) D2(atan2)
D1(expm1) D1(exp2) D1(log1p) D1(log2) D1(log10) D2(pow) D1(sqrt) D2(fmod)
D1(trunc) D1(ceil) D1(floor) D1(round) D2(copysign)
#undef D1
#undef D2
C23_EXTERN double fma(double, double, double);
C23_EXTERN long double fmal(long double, long double, long double);
C23_EXTERN double frexp(double, int *);
C23_EXTERN long double frexpl(long double, int *);
C23_EXTERN double ldexp(double, int);
C23_EXTERN long double ldexpl(long double, int);
C23_EXTERN int ilogb(double);
C23_EXTERN int ilogbl(long double);

/* glibc before 2.43 has fromfp and its variants with the integer result type of
 * TS 18661; <math.h> maps the C23 functions to names of their own there. */
#ifdef __gnu_linux__
#define FROMFP_NAME(n) __andoc_c23_##n
#define FROMFP_F(n) __andoc_c23_##n##f
#define FROMFP_L(n) __andoc_c23_##n##l
#else
#define FROMFP_NAME(n) n
#define FROMFP_F(n) n##f
#define FROMFP_L(n) n##l
#endif

/* The functions defined here that one file uses from another. */
#define D1(n) double n(double);
#define D2(n) double n(double, double);
#define DN(n) double n(double, long long);
D1(roundeven) D1(nextup) D1(nextdown)
D2(fmaximum) D2(fminimum) D2(fmaximum_mag) D2(fminimum_mag)
D2(fmaximum_num) D2(fminimum_num) D2(fmaximum_mag_num) D2(fminimum_mag_num)
D1(exp10) D1(exp2m1) D1(exp10m1) D1(logp1) D1(log2p1) D1(log10p1) D1(rsqrt)
D1(sinpi) D1(cospi) D1(tanpi) D1(asinpi) D1(acospi) D1(atanpi) D2(atan2pi)
D2(powr) DN(pown) DN(rootn) DN(compoundn)
#undef D1
#undef D2
#undef DN
long llogb(double);
double FROMFP_NAME(fromfp)(double, int, unsigned);
double FROMFP_NAME(fromfpx)(double, int, unsigned);
double FROMFP_NAME(ufromfp)(double, int, unsigned);
double FROMFP_NAME(ufromfpx)(double, int, unsigned);
float fadd(double, double);
float fsub(double, double);
float fmul(double, double);
float fdiv(double, double);
float fsqrt(double);
float ffma(double, double, double);
int totalorder(const double *, const double *);
int totalordermag(const double *, const double *);
int canonicalize(double *, const double *);
double getpayload(const double *);
int setpayload(double *, double);
int setpayloadsig(double *, double);
