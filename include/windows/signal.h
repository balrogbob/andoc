/* signal.h - signal handling (C99 7.14). */
#ifndef _ANDOC_WIN_SIGNAL_H
#define _ANDOC_WIN_SIGNAL_H

#include "_mscrt.h"

typedef int sig_atomic_t;

#define SIGINT 2
#define SIGILL 4
#define SIGFPE 8
#define SIGSEGV 11
#define SIGTERM 15
#define SIGBREAK 21
#define SIGABRT 22
#define NSIG 23

#define SIG_DFL ((void (*)(int))0)
#define SIG_IGN ((void (*)(int))1)
#define SIG_ERR ((void (*)(int))-1)

#ifdef __cplusplus
extern "C" {
#endif
void (*signal(int sig, void (*func)(int)))(int);
int raise(int sig);
#ifdef __cplusplus
}
#endif

#endif
