/* process.h - process and thread creation helpers from ucrt. */
#ifndef _ANDOC_WIN_PROCESS_H
#define _ANDOC_WIN_PROCESS_H

#include "_mscrt.h"
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

int _getpid(void);
uintptr_t _beginthreadex(void *security, unsigned stack_size,
                         unsigned (*start_address)(void *), void *arglist,
                         unsigned initflag, unsigned *thrdaddr);
void _endthreadex(unsigned retval);

#ifdef __cplusplus
}
#endif

#endif
