/* LD_PRELOAD shim for running Wine 9.0 in containers where its unix loader
   aborts at startup with "free(): invalid pointer" (it frees a pointer into
   the initial stack/environment). Frees of stack addresses are ignored;
   everything else goes to the real free. Test-only; used by tests/win/wine.sh. */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <stdint.h>
static void (*real_free)(void*);
void free(void *p){
  if(!p) return;
  uintptr_t a=(uintptr_t)p;
  if(a>=0x7ff000000000ULL && a<0x800000000000ULL){ /* stack/env: never heap */
    char probe; uintptr_t sp=(uintptr_t)&probe;
    if(a>sp && a-sp < (64u<<20)) return;
  }
  if(!real_free) real_free=dlsym(RTLD_NEXT,"free");
  real_free(p);
}
