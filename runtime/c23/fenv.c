/* fenv.c - the C23 additions to <fenv.h>. On Windows they are part of
 * runtime/windows/fenv.c. The exception bits are those of the register. */
#include "c23.h"
#include "fpctl.h"

#if defined(__ANDROID__) && defined(__x86_64__)
typedef unsigned short fexcept_t;
#else
typedef unsigned int fexcept_t;
#endif
typedef unsigned int femode_t;

#if defined(__aarch64__)

int fesetexcept(int excepts) {
  set_fpsr(get_fpsr() | (unsigned)(excepts & 0x1f));
  return 0;
}
int fegetmode(femode_t *modep) {
  *modep = get_fpcr();
  return 0;
}
int fesetmode(const femode_t *modep) {
  set_fpcr(modep == (const femode_t *)-1 ? 0 : *modep);
  return 0;
}

#else

/* The mode holds the x87 control word above the control bits of MXCSR. */
#define MODE_BITS 0xffc0u

int fesetexcept(int excepts) {
  set_csr(get_csr() | (unsigned)(excepts & 0x3f));
  return 0;
}
int fegetmode(femode_t *modep) {
  *modep = get_cw() << 16 | (get_csr() & MODE_BITS);
  return 0;
}
int fesetmode(const femode_t *modep) {
  unsigned m = modep == (const femode_t *)-1 ? 0x037f1f80u : *modep;
  set_csr((get_csr() & ~MODE_BITS) | (m & MODE_BITS));
  set_cw(m >> 16);
  return 0;
}

#endif

int fetestexceptflag(const fexcept_t *flagp, int excepts) { return (int)*flagp & excepts; }
