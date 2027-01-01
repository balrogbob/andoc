/* SPDX-FileCopyrightText: 2026 Joshua Richards
 * SPDX-License-Identifier: Apache-2.0 */
/* sig_internal.h - private declarations shared by the signal files
 * (runtime/posix/sig_*.c). Not used by other parts: their interface is the
 * "W2b sig" section of px_internal.h. */
#ifndef _ANDOC_SIG_INTERNAL_H
#define _ANDOC_SIG_INTERNAL_H

#include <signal.h>
#include <stdint.h>
#include "px_internal.h"

/* ---- Win32 declarations not in px_win32.h ---- */
DWORD SuspendThread(HANDLE);
DWORD ResumeThread(HANDLE);
HANDLE OpenFileMappingW(DWORD access, BOOL inherit, LPCWSTR name);
HANDLE OpenEventW(DWORD access, BOOL inherit, LPCWSTR name);
HANDLE CreateToolhelp32Snapshot(DWORD flags, DWORD pid);
BOOL CancelWaitableTimer(HANDLE);
void *AddVectoredExceptionHandler(ULONG first, LONG (*handler)(void *));
#define PX_TH32CS_SNAPPROCESS 0x2
#define PX_EVENT_MODIFY_STATE 0x0002
#define PX_THREAD_ALL_RIGHTS 0x001F03FF
typedef struct {
  DWORD dwSize;
  DWORD cntUsage;
  DWORD th32ProcessID;
  ULONG_PTR th32DefaultHeapID;
  DWORD th32ModuleID;
  DWORD cntThreads;
  DWORD th32ParentProcessID;
  LONG pcPriClassBase;
  DWORD dwFlags;
  WCHAR szExeFile[260];
} PX_PROCESSENTRY32W;
BOOL Process32FirstW(HANDLE, PX_PROCESSENTRY32W *);
BOOL Process32NextW(HANDLE, PX_PROCESSENTRY32W *);

/* The AMD64 CONTEXT record (1232 bytes, 16-aligned). */
typedef struct {
  uint64_t lo, hi;
} px_m128;
typedef struct px_context {
  uint64_t P1Home, P2Home, P3Home, P4Home, P5Home, P6Home;
  uint32_t ContextFlags;
  uint32_t MxCsr;
  uint16_t SegCs, SegDs, SegEs, SegFs, SegGs, SegSs;
  uint32_t EFlags;
  uint64_t Dr0, Dr1, Dr2, Dr3, Dr6, Dr7;
  uint64_t Rax, Rcx, Rdx, Rbx, Rsp, Rbp, Rsi, Rdi;
  uint64_t R8, R9, R10, R11, R12, R13, R14, R15;
  uint64_t Rip;
  unsigned char FltSave[512];   /* XMM_SAVE_AREA32 (FXSAVE layout) */
  px_m128 VectorRegister[26];
  uint64_t VectorControl;
  uint64_t DebugControl, LastBranchToRip, LastBranchFromRip, LastExceptionToRip, LastExceptionFromRip;
} px_context;
#define PX_CONTEXT_AMD64 0x00100000u
#define PX_CONTEXT_CONTROL (PX_CONTEXT_AMD64 | 0x1u)
#define PX_CONTEXT_INTEGER (PX_CONTEXT_AMD64 | 0x2u)
#define PX_CONTEXT_SEGMENTS (PX_CONTEXT_AMD64 | 0x4u)
#define PX_CONTEXT_FLOATING_POINT (PX_CONTEXT_AMD64 | 0x8u)
#define PX_CONTEXT_FULL (PX_CONTEXT_CONTROL | PX_CONTEXT_INTEGER | PX_CONTEXT_FLOATING_POINT)
BOOL GetThreadContext(HANDLE, px_context *);
BOOL SetThreadContext(HANDLE, const px_context *);

typedef struct {
  DWORD ExceptionCode;
  DWORD ExceptionFlags;
  void *ExceptionRecord;
  void *ExceptionAddress;
  DWORD NumberParameters;
  ULONG_PTR ExceptionInformation[15];
} px_exc_record;
typedef struct {
  px_exc_record *rec;
  px_context *ctx;
} px_exc_ptrs;

/* ---- signal sets: bit (sig - 1) of a 64-bit word ---- */
typedef unsigned long long px_sigbits;
#define PX_BIT(sig) (1ull << ((sig) - 1))
#define PX_UNBLOCKABLE (PX_BIT(SIGKILL) | PX_BIT(SIGSTOP))
#define PX_VALID(sig) ((sig) >= 1 && (sig) <= 64)

/* A queued signal (process or thread pending set). */
typedef struct px_sigq {
  struct px_sigq *next;
  siginfo_t si;
} px_sigq;

/* Per-thread signal state. */
typedef struct px_sigthr {
  struct px_sigthr *next;
  DWORD tid;
  HANDLE h;                  /* this thread (suspend / context rights) */
  HANDLE ev;                 /* manual reset: something wanted is pending */
  volatile int *nointr;      /* &__px_sig_nointr of the thread, once attached */
  volatile LONG tramp;       /* an injected trampoline has not copied its context yet */
  int attached, dead, busy;
  int ev_on;                 /* cached state of ev */
  px_sigbits mask;           /* blocked signals */
  px_sigbits pending;        /* thread-directed pending signals */
  px_sigbits waitset;        /* signals sigwait* is waiting for */
  px_sigq *q[65];            /* their siginfo, in arrival order */
  stack_t altstack;
  int on_altstack;
  volatile long long await_ns; /* last __px_sig_event() not yet followed by
                                 __px_sig_check(): a layer wait is in progress */
  px_context *inj;           /* injection slot (16-aligned) */
  int fault_sig;             /* a fault redirected to the alternate stack */
  siginfo_t fault_si;
  long long fault_trapno, fault_err;
  void *inj_mem;
} px_sigthr;

/* sig_core.c */
extern SRWLOCK __px_sig_lock;
void __px_sig_L(void);
void __px_sig_U(void);
extern struct sigaction __px_sig_acts[65];
extern px_sigthr *__px_sig_threads;
extern px_sigbits __px_sig_proc_pending;
px_sigthr *__px_sig_self(void);
/* Posts a signal: to thread t, or to the process when t is NULL. Returns 0
 * or an errno value (EAGAIN: queue full). May not return (default action). */
int __px_sig_post_local(px_sigthr *t, const siginfo_t *si);
void __px_sig_update_events(void);   /* lock held */
int __px_sig_default_ignored(int sig);
void __px_sig_start_thread(void);
void __px_sig_wake(void);
/* The signal thread's id (0 before it runs). */
extern volatile DWORD __px_sig_thread_tid;
long long __px_sig_mono_ns(void);
void __px_sig_fill_si(siginfo_t *si, int sig, int code);

/* sig_proc.c: the process's mailbox */
void __px_sig_mbox_init(void);
void __px_sig_mbox_publish(void);    /* lock held: ignore set changed */
void __px_sig_mbox_set_running(void);
HANDLE __px_sig_mbox_event(void);   /* NULL when there is none */
void __px_sig_mbox_drain(void);      /* signal thread: posts queued signals */
int __px_sig_child_watch(HANDLE *hs, int max);   /* signal thread: child handles */
void __px_sig_child_event(HANDLE h);

/* sig_timer.c */
/* Signal thread: fires due timers; returns ms until the next (INFINITE). */
DWORD __px_sig_timers_run(void);
HANDLE __px_sig_timer_handle(void);

#endif
