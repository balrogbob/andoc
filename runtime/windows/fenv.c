/* fenv.c - the two fenv.h functions ucrtbase.dll does not export.
 * feraiseexcept raises each requested exception by performing an operation
 * that causes it. The result goes to a volatile so the compiler keeps the
 * operation. */
#include <float.h>
#include <fenv.h>

int feraiseexcept(int excepts) {
  volatile double zero = 0.0, one = 1.0, three = 3.0, big = DBL_MAX, tiny = DBL_MIN;
  volatile double sink;
  if (excepts & FE_INVALID)
    sink = zero / zero;
  if (excepts & FE_DIVBYZERO)
    sink = one / zero;
  if (excepts & FE_OVERFLOW)
    sink = big * 2.0;
  if (excepts & FE_UNDERFLOW)
    sink = tiny * tiny;
  if (excepts & FE_INEXACT)
    sink = one / three;
  (void)sink;
  return 0;
}

int feupdateenv(const fenv_t *envp) {
  int pending = fetestexcept(FE_ALL_EXCEPT);
  fesetenv(envp);
  feraiseexcept(pending);
  return 0;
}
