/* fenv.h - floating-point environment (C99 7.6) on the MXCSR register
 * (runtime/windows/fenv.c). Also used by include/posix/fenv.h. */
#ifndef _ANDOC_WIN_FENV_H
#define _ANDOC_WIN_FENV_H

#define FE_INVALID 0x01
#define FE_DENORMAL 0x02
#define FE_DIVBYZERO 0x04
#define FE_OVERFLOW 0x08
#define FE_UNDERFLOW 0x10
#define FE_INEXACT 0x20
#define FE_ALL_EXCEPT (FE_INVALID | FE_DENORMAL | FE_DIVBYZERO | FE_OVERFLOW | FE_UNDERFLOW | FE_INEXACT)

#define FE_TONEAREST 0x0000
#define FE_DOWNWARD 0x0400
#define FE_UPWARD 0x0800
#define FE_TOWARDZERO 0x0c00

typedef unsigned short fexcept_t;

typedef struct {
  unsigned int _control;
  unsigned int _status;
  unsigned int _reserved[2];
} fenv_t;

#define FE_DFL_ENV ((const fenv_t *)-1)

typedef unsigned int femode_t;
#define FE_DFL_MODE ((const femode_t *)-1)

#ifdef __cplusplus
extern "C" {
#endif
int feclearexcept(int excepts);
int fegetexceptflag(fexcept_t *flagp, int excepts);
int feraiseexcept(int excepts);
int fesetexceptflag(const fexcept_t *flagp, int excepts);
int fetestexcept(int excepts);
int fegetround(void);
int fesetround(int round);
int fegetenv(fenv_t *envp);
int feholdexcept(fenv_t *envp);
int fesetenv(const fenv_t *envp);
int feupdateenv(const fenv_t *envp);
int fesetexcept(int excepts);
int fetestexceptflag(const fexcept_t *flagp, int excepts);
int fegetmode(femode_t *modep);
int fesetmode(const femode_t *modep);
#ifdef __cplusplus
}
#endif

#endif
