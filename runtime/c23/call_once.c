/* call_once.c - call_once of <stdlib.h>, for Bionic before API level 30 and
 * for native Windows. */
#include "c23.h"

#ifdef _WIN32

typedef struct { void *state; } once_flag;
C23_EXTERN int InitOnceBeginInitialize(void *, unsigned long, int *, void **);
C23_EXTERN int InitOnceComplete(void *, unsigned long, void *);

void call_once(once_flag *flag, void (*func)(void)) {
  int pending = 0;
  InitOnceBeginInitialize(flag, 0, &pending, NULL);
  if (pending) {
    func();
    InitOnceComplete(flag, 0, NULL);
  }
}

#else

typedef int once_flag;    /* pthread_once_t */
C23_EXTERN int pthread_once(once_flag *, void (*)(void));

void call_once(once_flag *flag, void (*func)(void)) { pthread_once(flag, func); }

#endif
