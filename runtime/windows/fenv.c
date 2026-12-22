/* fenv.c - the floating-point environment of <fenv.h>, on the MXCSR register.
 *
 * ucrtbase's functions are not used: its FE_* values are not the register's
 * (and not those of this fenv.h). long double is double here, so the x87 state
 * does not matter. */
#include <fenv.h>
#include "../c23/fpctl.h"

#define ROUND_BITS 0x6000u    /* the FE_* rounding modes are shifted by 3 */
#define MODE_BITS 0xffc0u
#define DEFAULT 0x1f80u

int feclearexcept(int excepts) {
  set_csr(get_csr() & ~(unsigned)(excepts & FE_ALL_EXCEPT));
  return 0;
}

int fetestexcept(int excepts) { return (int)get_csr() & excepts & FE_ALL_EXCEPT; }

int fesetexcept(int excepts) {
  set_csr(get_csr() | (unsigned)(excepts & FE_ALL_EXCEPT));
  return 0;
}

int fegetexceptflag(fexcept_t *flagp, int excepts) {
  *flagp = (fexcept_t)fetestexcept(excepts);
  return 0;
}

int fesetexceptflag(const fexcept_t *flagp, int excepts) {
  unsigned mask = (unsigned)(excepts & FE_ALL_EXCEPT);
  set_csr((get_csr() & ~mask) | (*flagp & mask));
  return 0;
}

int fetestexceptflag(const fexcept_t *flagp, int excepts) { return *flagp & excepts; }

/* Performs an operation that causes each exception, so that an enabled one
 * traps. The result goes to a volatile so the compiler keeps the operation. */
int feraiseexcept(int excepts) {
  volatile double zero = 0.0, one = 1.0, three = 3.0, big = 0x1p1023, tiny = 0x1p-1022;
  volatile double sink;
  if (excepts & FE_INVALID)
    sink = zero / zero;
  if (excepts & FE_DIVBYZERO)
    sink = one / zero;
  if (excepts & FE_OVERFLOW)
    sink = big * big;
  if (excepts & FE_UNDERFLOW)
    sink = tiny * tiny;
  if (excepts & FE_INEXACT)
    sink = one / three;
  (void)sink;
  return 0;
}

int fegetround(void) { return (int)(get_csr() & ROUND_BITS) >> 3; }

int fesetround(int round) {
  if (round & ~FE_TOWARDZERO)
    return 1;
  set_csr((get_csr() & ~ROUND_BITS) | (unsigned)round << 3);
  return 0;
}

int fegetenv(fenv_t *envp) {
  unsigned csr = get_csr();
  *envp = (fenv_t){csr & ~(unsigned)FE_ALL_EXCEPT, csr & FE_ALL_EXCEPT, {0, 0}};
  return 0;
}

int fesetenv(const fenv_t *envp) {
  set_csr(envp == FE_DFL_ENV ? DEFAULT : envp->_control | envp->_status);
  return 0;
}

int feholdexcept(fenv_t *envp) {
  fegetenv(envp);
  set_csr((envp->_control & ~(unsigned)FE_ALL_EXCEPT) | DEFAULT);
  return 0;
}

int feupdateenv(const fenv_t *envp) {
  int pending = fetestexcept(FE_ALL_EXCEPT);
  fesetenv(envp);
  feraiseexcept(pending);
  return 0;
}

int fegetmode(femode_t *modep) {
  *modep = get_csr() & MODE_BITS;
  return 0;
}

int fesetmode(const femode_t *modep) {
  set_csr((get_csr() & ~MODE_BITS) | (modep == FE_DFL_MODE ? DEFAULT : *modep));
  return 0;
}
