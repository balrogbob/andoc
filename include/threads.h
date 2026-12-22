/* threads.h - the C library's header. */
#if defined(__ANDROID__) && defined(__STDC_VERSION__) && __STDC_VERSION__ > 201710L
/* <stdlib.h> declares call_once too since C23, and Bionic's is a static
 * function before API level 30. */
#include <stdlib.h>
#define call_once __andoc_bionic_call_once
#include_next <threads.h>
#undef call_once
#else
#include_next <threads.h>
#endif
