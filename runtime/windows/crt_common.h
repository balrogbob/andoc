/* crt_common.h - the ucrt startup calls and the initializer loops shared by
 * the program and DLL entry points (crt0.c, crt_gui.c, crt_dll.c). */
#ifndef _ANDOC_RT_CRT_COMMON_H
#define _ANDOC_RT_CRT_COMMON_H

#include <windows.h>

/* ucrt accessors and initialisation (exported by ucrtbase.dll) */
int *__p___argc(void);
char ***__p___argv(void);
char ***__p__environ(void);
void _set_app_type(int type);
int _configure_narrow_argv(int mode);
int _initialize_narrow_environment(void);
int _crt_atexit(void (*fn)(void));

#define CRT_APP_CONSOLE 1
#define CRT_APP_GUI 2
/* _configure_narrow_argv mode: argv is built from the command line, with
 * wildcards left as they are (the mode the SDK's own startup uses by default
 * for console programs). */
#define CRT_ARGV_UNCHANGED 1

typedef void (*crt_fn)(void);

extern crt_fn __init_array_start[];
extern crt_fn __init_array_end[];
extern crt_fn __fini_array_start[];
extern crt_fn __fini_array_end[];

static inline void crt_run_init_array(void) {
  for (crt_fn *f = __init_array_start; f < __init_array_end; f++)
    (*f)();
}

/* Registered with atexit before the initializers run, so the finalizers run
 * after every handler that was registered later. */
static inline void crt_run_fini_array(void) {
  crt_fn *f = __fini_array_end;
  while (f > __fini_array_start) {
    f--;
    (*f)();
  }
}

static inline void crt_setup(int app_type) {
  _set_app_type(app_type);
  _configure_narrow_argv(CRT_ARGV_UNCHANGED);
  _initialize_narrow_environment();
}

#endif
