/* SPDX-FileCopyrightText: 2026 Joshua Richards
 * SPDX-License-Identifier: Apache-2.0 */
/*
 * sig_core.c - signal state and delivery: dispositions (sigaction), per-thread
 * masks, the process and per-thread pending sets, synchronous delivery
 * (raise, faults through a vectored exception handler, console control
 * events), delivery at safe points (__px_sig_event / __px_sig_check) and
 * asynchronous delivery by the signal thread.
 *
 * Every thread that uses the layer has a px_sigthr record: its mask, its
 * pending set, a manual-reset event that is signalled while a signal it can
 * take is pending (process or thread directed), and a pointer to its
 * __px_sig_nointr counter. Records are made when a thread first needs one
 * (main thread at startup, pthread_create'd threads when they start) and
 * freed by an FLS callback when the thread exits.
 *
 * Asynchronous delivery. The signal thread (started lazily) looks for threads
 * with a deliverable signal. For such a thread it does SuspendThread +
 * GetThreadContext; when the thread's __px_sig_nointr is 0 (it holds no layer
 * lock and is not in the signal code) and its instruction pointer is in the
 * program's own image (not in a system DLL, so no Win32 lock or system call
 * is interrupted), the saved CONTEXT goes to the thread's injection slot and
 * the thread is resumed at sig_tramp with a stack pointer 128 bytes (plus
 * alignment) below the interrupted one. sig_tramp copies the CONTEXT onto its
 * own stack, runs the handlers with (sig, siginfo, ucontext) built from it,
 * writes the ucontext's registers back and resumes the interrupted code with
 * NtContinue, which restores every register including RFLAGS, the x87/SSE
 * state (FXSAVE area) and MXCSR. Otherwise the signal stays pending (the
 * thread's event is set, so a blocking wait in the layer wakes up and runs it
 * through __px_sig_check) and the signal thread tries again after 1-32 ms.
 * A thread that called __px_sig_event() and has not called __px_sig_check()
 * since (it is in a blocking wait of the layer, or just woke from one) is not
 * interrupted for 50 ms either: the wait runs the handler and fails with
 * EINTR, as the system call would on Linux.
 */
#define _GNU_SOURCE
#include <signal.h>
#include <errno.h>
#include <string.h>
#include <stdlib.h>
#include <unistd.h>
#include <time.h>
#include <setjmp.h>
#include "sig_internal.h"

typedef LONG (*px_ntcontinue_fn)(px_context *, BOOLEAN);

_Thread_local volatile int __px_sig_nointr;
static _Thread_local px_sigthr *cur;

SRWLOCK __px_sig_lock;
struct sigaction __px_sig_acts[65];
px_sigthr *__px_sig_threads;
px_sigbits __px_sig_proc_pending;
static px_sigq *proc_q[65];
static int nqueued;                 /* queued real-time signals (limit) */
volatile DWORD __px_sig_thread_tid;

#define acts __px_sig_acts
#define proc_pending __px_sig_proc_pending

void __px_sig_L(void) { AcquireSRWLockExclusive(&__px_sig_lock); }
void __px_sig_U(void) { ReleaseSRWLockExclusive(&__px_sig_lock); }
#define L __px_sig_L
#define U __px_sig_U

static DWORD fls_idx = 0xFFFFFFFFu;
static INIT_ONCE sig_once;
static HANDLE wake_ev;              /* wakes the signal thread */
static volatile LONG thread_started;
static uintptr_t img_lo[2], img_hi[2];
static px_ntcontinue_fn nt_continue;
static void *veh_handle;
static volatile int handlers_installed;

long long __px_sig_mono_ns(void) {
  static long long freq;
  LARGE_INTEGER c;
  if (!freq) {
    LARGE_INTEGER f;
    QueryPerformanceFrequency(&f);
    freq = f.QuadPart ? f.QuadPart : 1;
  }
  QueryPerformanceCounter(&c);
  long long q = c.QuadPart;
  return q / freq * 1000000000ll + q % freq * 1000000000ll / freq;
}

int __px_sig_default_ignored(int sig) {
  switch (sig) {
  case SIGCHLD: case SIGCONT: case SIGURG: case SIGWINCH:
  case SIGSTOP: case SIGTSTP: case SIGTTIN: case SIGTTOU:   /* stop: not supported, ignored */
    return 1;
  }
  return 0;
}

static int is_ignored(int sig) {
  __sighandler_t h = acts[sig].sa_handler;
  return h == SIG_IGN || (h == SIG_DFL && __px_sig_default_ignored(sig));
}

void __px_sig_fill_si(siginfo_t *si, int sig, int code) {
  memset(si, 0, sizeof *si);
  si->si_signo = sig;
  si->si_code = code;
  si->si_pid = (pid_t)GetCurrentProcessId();
  si->si_uid = 1000;
}

/* ---- image ranges (where asynchronous delivery may interrupt) ---- */

static void image_range(uintptr_t base, int i) {
  const unsigned char *b = (const unsigned char *)base;
  if (!b || b[0] != 'M' || b[1] != 'Z')
    return;
  uint32_t off;
  memcpy(&off, b + 0x3c, 4);
  const unsigned char *nt = b + off;
  if (nt[0] != 'P' || nt[1] != 'E')
    return;
  uint32_t size;
  memcpy(&size, nt + 0x18 + 0x38, 4);   /* OptionalHeader.SizeOfImage */
  img_lo[i] = base;
  img_hi[i] = base + size;
}

static void sig_tramp(px_sigthr *t);

static void find_images(void) {
  image_range((uintptr_t)GetModuleHandleW(NULL), 0);
  MEMORY_BASIC_INFORMATION mbi;
  if (VirtualQuery((const void *)(uintptr_t)sig_tramp, &mbi, sizeof mbi) &&
      (uintptr_t)mbi.AllocationBase != img_lo[0])
    image_range((uintptr_t)mbi.AllocationBase, 1);
}

static int user_rip(uint64_t rip) {
  for (int i = 0; i < 2; i++)
    if (rip >= img_lo[i] && rip < img_hi[i])
      return 1;
  return 0;
}

/* ---- thread records ---- */

static void free_rec(px_sigthr *t) {
  for (int s = 1; s <= 64; s++) {
    while (t->q[s]) {
      px_sigq *n = t->q[s];
      t->q[s] = n->next;
      free(n);
    }
  }
  if (t->h)
    CloseHandle(t->h);
  if (t->ev)
    CloseHandle(t->ev);
  free(t->inj_mem);
  free(t);
}

static void fls_exit(void *p) {
  px_sigthr *t = p;
  if (!t)
    return;
  L();
  t->dead = 1;
  for (px_sigthr **pp = &__px_sig_threads; *pp; pp = &(*pp)->next) {
    if (*pp == t) {
      *pp = t->next;
      break;
    }
  }
  int busy = t->busy;
  U();
  if (cur == t)
    cur = NULL;
  if (!busy)
    free_rec(t);
}

static px_sigthr *new_rec(DWORD tid, px_sigbits mask) {
  px_sigthr *t = calloc(1, sizeof *t);
  if (!t)
    return NULL;
  t->tid = tid;
  t->mask = mask & ~PX_UNBLOCKABLE;
  t->ev = CreateEventW(NULL, TRUE, FALSE, NULL);
  t->inj_mem = malloc(sizeof(px_context) + 16);
  if (!t->ev || !t->inj_mem) {
    if (t->ev)
      CloseHandle(t->ev);
    free(t->inj_mem);
    free(t);
    return NULL;
  }
  t->inj = (px_context *)(((uintptr_t)t->inj_mem + 15) & ~(uintptr_t)15);
  t->altstack.ss_flags = SS_DISABLE;
  return t;
}

/* lock held: appends t (the main thread stays first) */
static void link_rec(px_sigthr *t) {
  px_sigthr **pp = &__px_sig_threads;
  while (*pp)
    pp = &(*pp)->next;
  t->next = NULL;
  *pp = t;
}

static BOOL CALLBACK once_fn(PINIT_ONCE o, PVOID p, PVOID *c) {
  (void)o;
  (void)p;
  (void)c;
  fls_idx = FlsAlloc(fls_exit);
  wake_ev = CreateEventW(NULL, FALSE, FALSE, NULL);
  find_images();
  HMODULE nt = GetModuleHandleW(u"ntdll.dll");
  if (nt)
    nt_continue = (px_ntcontinue_fn)(void *)GetProcAddress(nt, "NtContinue");
  return TRUE;
}

static void sig_once_init(void) { InitOnceExecuteOnce(&sig_once, once_fn, NULL, NULL); }

static px_sigthr *attach(void) {
  sig_once_init();
  DWORD tid = GetCurrentThreadId();
  px_sigthr *t = NULL;
  L();
  for (px_sigthr *x = __px_sig_threads; x; x = x->next)
    if (x->tid == tid && !x->attached && !x->dead)
      t = x;
  U();
  if (!t) {
    t = new_rec(tid, 0);
    if (!t)
      return NULL;
    L();
    link_rec(t);
    U();
  }
  HANDLE h = NULL;
  DuplicateHandle(GetCurrentProcess(), GetCurrentThread(), GetCurrentProcess(), &h, 0, FALSE,
                  DUPLICATE_SAME_ACCESS);
  L();
  t->h = h;
  t->nointr = &__px_sig_nointr;
  t->attached = 1;
  __px_sig_update_events();
  int deliverable = t->ev_on;
  U();
  cur = t;
  if (fls_idx != 0xFFFFFFFFu)
    FlsSetValue(fls_idx, t);
  if (deliverable)
    __px_sig_wake();   /* it did not count while no thread could take it */
  return t;
}

px_sigthr *__px_sig_self(void) {
  px_sigthr *t = cur;
  return t ? t : attach();
}

/* pthread_create, before the new thread runs: it inherits the creator's mask. */
void __px_sig_thread_prep(unsigned int tid) {
  sig_once_init();
  px_sigthr *me = __px_sig_self();
  px_sigthr *t = new_rec(tid, me ? me->mask : 0);
  if (!t)
    return;
  L();
  link_rec(t);
  U();
}

/* The new thread's first action. Signals may have been sent to it already;
 * the signal thread passed them over, and more of the same do not wake it. */
void __px_sig_attach(void) {
  (void)__px_sig_self();
  __px_sig_check();
}

/* ---- pending sets ---- */

/* lock held */
void __px_sig_sfd_update(px_sigbits pp, px_sigbits tp);   /* sig_fd.c */

void __px_sig_update_events(void) {
  px_sigbits pp = proc_pending, tp = 0;
  for (px_sigthr *t = __px_sig_threads; t; t = t->next) {
    tp |= t->pending;
    if (!t->attached || t->dead)
      continue;
    px_sigbits want = (t->pending | pp) & (~t->mask | t->waitset);
    int on = want != 0;
    if (on != t->ev_on) {
      t->ev_on = on;
      if (on)
        SetEvent(t->ev);
      else
        ResetEvent(t->ev);
    }
  }
  __px_sig_sfd_update(pp, tp);
}

/* lock held: removes the pending instances of sig in one set */
static void discard_in(px_sigq **q, px_sigbits *bits, int sig) {
  while (*q) {
    px_sigq *n = *q;
    *q = n->next;
    if (sig >= SIGRTMIN)
      nqueued--;
    free(n);
  }
  *bits &= ~PX_BIT(sig);
}

/* lock held: removes all pending instances of sig (it became ignored) */
static void discard(int sig) {
  discard_in(&proc_q[sig], &proc_pending, sig);
  for (px_sigthr *t = __px_sig_threads; t; t = t->next)
    discard_in(&t->q[sig], &t->pending, sig);
}

/* lock held: takes the lowest pending signal among `among` (thread-directed
 * first) and its siginfo; 0 if none. */
static int take(px_sigthr *t, px_sigbits among, siginfo_t *si) {
  px_sigbits tc = t->pending & among;
  px_sigbits pc = proc_pending & among;
  if (!tc && !pc)
    return 0;
  int sig, thr = tc != 0;
  sig = __builtin_ctzll(thr ? tc : pc) + 1;
  px_sigq **q = thr ? &t->q[sig] : &proc_q[sig];
  px_sigq *n = *q;
  if (n) {
    *q = n->next;
    *si = n->si;
    if (sig >= SIGRTMIN)
      nqueued--;
    free(n);
  } else {
    __px_sig_fill_si(si, sig, SI_USER);
  }
  if (!*q) {
    if (thr)
      t->pending &= ~PX_BIT(sig);
    else
      proc_pending &= ~PX_BIT(sig);
  }
  __px_sig_update_events();
  return sig;
}

int __px_sig_take(px_sigthr *t, px_sigbits among, siginfo_t *si) { return take(t, among, si); }

int __px_sig_post_local(px_sigthr *t, const siginfo_t *si) {
  int sig = si->si_signo;
  if (!PX_VALID(sig))
    return EINVAL;
  if (sig == SIGKILL)
    __px_exit_signal(SIGKILL);
  px_sigbits b = PX_BIT(sig);
  L();
  int blocked;
  if (t) {
    blocked = ((t->mask | t->waitset) & b) != 0;
  } else {
    blocked = 0;
    int any = 0;
    for (px_sigthr *x = __px_sig_threads; x; x = x->next) {
      if (!x->attached || x->dead)
        continue;
      if (!any)
        blocked = 1;
      any = 1;
      if (!((x->mask | x->waitset) & b)) {
        blocked = 0;
        break;
      }
    }
  }
  if (!blocked) {
    if (is_ignored(sig)) {
      U();
      return 0;
    }
    if (acts[sig].sa_handler == SIG_DFL &&
        !(__px_in_vfork_child() && GetCurrentThreadId() == __px_sig_thread_tid)) {
      U();
      __px_exit_signal(sig);
    }
  }
  px_sigq **q = t ? &t->q[sig] : &proc_q[sig];
  px_sigbits *bits = t ? &t->pending : &proc_pending;
  if (sig < SIGRTMIN && (*bits & b)) {
    U();
    return 0;   /* standard signals do not queue */
  }
  if (sig >= SIGRTMIN && nqueued >= 4096) {
    U();
    return EAGAIN;
  }
  px_sigq *n = malloc(sizeof *n);
  if (n) {
    n->next = NULL;
    n->si = *si;
    while (*q)
      q = &(*q)->next;
    *q = n;
    if (sig >= SIGRTMIN)
      nqueued++;
  } else if (sig >= SIGRTMIN) {
    U();
    return EAGAIN;
  }
  *bits |= b;
  __px_sig_update_events();
  int other = !t || t->tid != GetCurrentThreadId();
  U();
  if (other) {
    __px_sig_start_thread();
    __px_sig_wake();
  }
  return 0;
}

/* ---- running handlers ---- */

static void default_action(int sig) {
  if (__px_sig_default_ignored(sig))
    return;
  __px_exit_signal(sig);
}

/* Runs the action for sig on thread t. uc (may be NULL) describes the
 * interrupted code; its uc_sigmask is set here and is the mask restored
 * afterwards. Returns 0 (ignored), 1 (handler, SA_RESTART) or 2. */
static int dispatch(px_sigthr *t, int sig, siginfo_t *si, ucontext_t *uc) {
  L();
  struct sigaction sa = acts[sig];
  if (sa.sa_handler == SIG_IGN) {
    U();
    return 0;
  }
  if (sa.sa_handler == SIG_DFL) {
    U();
    default_action(sig);
    return 0;
  }
  if (sa.sa_flags & SA_RESETHAND) {
    acts[sig].sa_handler = SIG_DFL;
    acts[sig].sa_flags &= ~SA_SIGINFO;
  }
  px_sigbits old = t->mask;
  t->mask |= sa.sa_mask.__val[0];
  if (!(sa.sa_flags & SA_NODEFER))
    t->mask |= PX_BIT(sig);
  t->mask &= ~PX_UNBLOCKABLE;
  __px_sig_update_events();
  U();
  ucontext_t local;
  if (!uc) {
    memset(&local, 0, sizeof local);
    uc = &local;
    uc->uc_mcontext.fpregs = &uc->__fpregs_mem;
  }
  memset(&uc->uc_sigmask, 0, sizeof uc->uc_sigmask);
  uc->uc_sigmask.__val[0] = old;
  uc->uc_stack = t->altstack;
  if (sa.sa_flags & SA_SIGINFO)
    sa.sa_sigaction(sig, si, uc);
  else
    sa.sa_handler(sig);
  L();
  t->mask = uc->uc_sigmask.__val[0] & ~PX_UNBLOCKABLE;
  __px_sig_update_events();
  U();
  return (sa.sa_flags & SA_RESTART) ? 1 : 2;
}

HANDLE __px_sig_event(void) {
  px_sigthr *t = __px_sig_self();
  if (t) {
    /* a blocking wait follows: leave its signals to its __px_sig_check */
    t->await_ns = __px_sig_mono_ns();
    return t->ev;
  }
  static HANDLE never;
  if (!never) {
    HANDLE h = CreateEventW(NULL, TRUE, FALSE, NULL);
    HANDLE none = NULL;
    if (!__atomic_compare_exchange_n(&never, &none, h, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE))
      CloseHandle(h);
  }
  return never;
}

int __px_sig_check(void) {
  px_sigthr *t = __px_sig_self();
  if (!t)
    return 0;
  t->await_ns = 0;
  if (!((__atomic_load_n(&t->pending, __ATOMIC_ACQUIRE) |
         __atomic_load_n(&proc_pending, __ATOMIC_ACQUIRE)) & ~t->mask))
    return 0;
  int r = 0;
  for (;;) {
    siginfo_t si;
    L();
    int sig = take(t, ~t->mask, &si);
    U();
    if (!sig)
      break;
    int k = dispatch(t, sig, &si, NULL);
    if (k > r)
      r = k;
  }
  return r;
}

void __px_sigpipe(void) {
  siginfo_t si;
  __px_sig_fill_si(&si, SIGPIPE, SI_USER);
  px_sigthr *t = __px_sig_self();
  __px_sig_post_local(t, &si);
  __px_sig_check();
}

/* ---- ucontext <-> CONTEXT ---- */

static void ctx_to_uc(const px_context *c, ucontext_t *uc) {
  memset(uc, 0, sizeof *uc);
  greg_t *g = uc->uc_mcontext.gregs;
  g[REG_R8] = (greg_t)c->R8;
  g[REG_R9] = (greg_t)c->R9;
  g[REG_R10] = (greg_t)c->R10;
  g[REG_R11] = (greg_t)c->R11;
  g[REG_R12] = (greg_t)c->R12;
  g[REG_R13] = (greg_t)c->R13;
  g[REG_R14] = (greg_t)c->R14;
  g[REG_R15] = (greg_t)c->R15;
  g[REG_RDI] = (greg_t)c->Rdi;
  g[REG_RSI] = (greg_t)c->Rsi;
  g[REG_RBP] = (greg_t)c->Rbp;
  g[REG_RBX] = (greg_t)c->Rbx;
  g[REG_RDX] = (greg_t)c->Rdx;
  g[REG_RAX] = (greg_t)c->Rax;
  g[REG_RCX] = (greg_t)c->Rcx;
  g[REG_RSP] = (greg_t)c->Rsp;
  g[REG_RIP] = (greg_t)c->Rip;
  g[REG_EFL] = (greg_t)c->EFlags;
  g[REG_CSGSFS] = (greg_t)((uint64_t)c->SegCs | (uint64_t)c->SegGs << 16 | (uint64_t)c->SegFs << 32);
  memcpy(&uc->__fpregs_mem, c->FltSave, 512);
  uc->__fpregs_mem.mxcsr = c->MxCsr;
  uc->uc_mcontext.fpregs = &uc->__fpregs_mem;
}

static void uc_to_ctx(const ucontext_t *uc, px_context *c) {
  const greg_t *g = uc->uc_mcontext.gregs;
  c->R8 = (uint64_t)g[REG_R8];
  c->R9 = (uint64_t)g[REG_R9];
  c->R10 = (uint64_t)g[REG_R10];
  c->R11 = (uint64_t)g[REG_R11];
  c->R12 = (uint64_t)g[REG_R12];
  c->R13 = (uint64_t)g[REG_R13];
  c->R14 = (uint64_t)g[REG_R14];
  c->R15 = (uint64_t)g[REG_R15];
  c->Rdi = (uint64_t)g[REG_RDI];
  c->Rsi = (uint64_t)g[REG_RSI];
  c->Rbp = (uint64_t)g[REG_RBP];
  c->Rbx = (uint64_t)g[REG_RBX];
  c->Rdx = (uint64_t)g[REG_RDX];
  c->Rax = (uint64_t)g[REG_RAX];
  c->Rcx = (uint64_t)g[REG_RCX];
  c->Rsp = (uint64_t)g[REG_RSP];
  c->Rip = (uint64_t)g[REG_RIP];
  c->EFlags = (uint32_t)g[REG_EFL] | 2u;
  const struct _libc_fpstate *fp = uc->uc_mcontext.fpregs ? uc->uc_mcontext.fpregs : &uc->__fpregs_mem;
  memcpy(c->FltSave, fp, 512);
  c->MxCsr = fp->mxcsr;
}

/* ---- asynchronous delivery: the trampoline ---- */

static int on_alt(px_sigthr *t, uintptr_t sp) {
  if (t->altstack.ss_flags & SS_DISABLE)
    return 0;
  uintptr_t lo = (uintptr_t)t->altstack.ss_sp;
  return sp >= lo && sp < lo + t->altstack.ss_size;
}

/* The stack pointer for a handler of sig interrupting code at sp: below sp,
 * or the top of the alternate stack (SA_ONSTACK). As after a call: 16-aligned
 * minus 8, at least 128 bytes below the interrupted frame. */
static uint64_t handler_sp(px_sigthr *t, int sig, uint64_t sp) {
  if (sig && (acts[sig].sa_flags & SA_ONSTACK) && !(t->altstack.ss_flags & SS_DISABLE) && !on_alt(t, sp) &&
      !t->on_altstack)
    sp = (uint64_t)(uintptr_t)t->altstack.ss_sp + t->altstack.ss_size;
  else
    sp -= 128;
  return (sp & ~(uint64_t)15) - 8;
}

static void resume_context(px_context *c) {
  c->ContextFlags = PX_CONTEXT_FULL;
  if (nt_continue)
    nt_continue(c, 0);
  /* not reached */
  ExitProcess(PX_SIGNAL_EXIT_CODE(SIGSEGV));
}

/* Entered by a thread the signal thread redirected (rcx = its record,
 * rsp 16-aligned minus 8 as after a call, below the interrupted code's stack). */
__attribute__((noreturn)) static void sig_tramp(px_sigthr *t) {
  unsigned char buf[sizeof(px_context) + 16];
  px_context *c = (px_context *)(((uintptr_t)buf + 15) & ~(uintptr_t)15);
  memcpy(c, t->inj, sizeof *c);
  int fault = t->fault_sig;
  siginfo_t fsi = t->fault_si;
  t->fault_sig = 0;
  __atomic_store_n(&t->tramp, 0, __ATOMIC_SEQ_CST);
  /* running on the alternate stack (and the interrupted code was not)? */
  int was_on = t->on_altstack;
  if (on_alt(t, (uintptr_t)buf) && !on_alt(t, c->Rsp))
    t->on_altstack = 1;
  for (;;) {
    siginfo_t si;
    ucontext_t uc;
    int sig;
    if (fault) {
      sig = fault;
      si = fsi;
      fault = 0;
    } else {
      L();
      sig = take(t, ~t->mask, &si);
      U();
      if (!sig)
        break;
    }
    ctx_to_uc(c, &uc);
    if (sig == si.si_signo && si.si_code > 0 && (sig == SIGSEGV || sig == SIGBUS)) {
      uc.uc_mcontext.gregs[REG_TRAPNO] = t->fault_trapno;
      uc.uc_mcontext.gregs[REG_ERR] = t->fault_err;
      uc.uc_mcontext.gregs[REG_CR2] = (greg_t)(uintptr_t)si.si_addr;
    }
    dispatch(t, sig, &si, &uc);
    uc_to_ctx(&uc, c);
  }
  t->on_altstack = was_on;
  resume_context(c);
  for (;;)
    ;
}

static px_context *st_ctx;   /* the signal thread's GetThreadContext buffer */

/* Signal thread: redirects t into sig_tramp if it can be interrupted now. */
static int inject(px_sigthr *t) {
  if (__atomic_load_n(&t->tramp, __ATOMIC_ACQUIRE))
    return 1;   /* already on its way into the trampoline */
  if (!t->h || !t->nointr || *t->nointr)
    return 0;
  /* in a layer wait (it called __px_sig_event and has not yet run
   * __px_sig_check): it takes the signal itself, so that the call can fail
   * with EINTR. The hint expires after 50 ms in case it never checks. */
  long long aw = t->await_ns;
  if (aw && __px_sig_mono_ns() - aw < 50000000ll)
    return 0;
  if (SuspendThread(t->h) == (DWORD)-1)
    return 0;
  px_context *c = st_ctx;
  memset(c, 0, sizeof *c);
  c->ContextFlags = PX_CONTEXT_FULL | PX_CONTEXT_SEGMENTS;
  int ok = 0;
  if (GetThreadContext(t->h, c) && !*t->nointr && !t->tramp && !t->dead && user_rip(c->Rip)) {
    memcpy(t->inj, c, sizeof *c);
    px_sigbits d = (t->pending | proc_pending) & ~t->mask;   /* racy read: only picks the stack */
    c->Rsp = handler_sp(t, d ? __builtin_ctzll(d) + 1 : 0, c->Rsp);
    c->Rip = (uint64_t)(uintptr_t)sig_tramp;
    c->Rcx = (uint64_t)(uintptr_t)t;
    c->EFlags &= ~(0x100u | 0x400u | 0x40000u);   /* TF, DF, AC */
    c->MxCsr = 0x1F80;
    /* a clean x87/SSE control state for the handler (FXSAVE area) */
    uint16_t cw = 0x27F, zero16 = 0;
    uint32_t mx = 0x1F80;
    memcpy(c->FltSave + 0, &cw, 2);
    memcpy(c->FltSave + 2, &zero16, 2);
    c->FltSave[4] = 0;   /* abridged tag word: all empty */
    memcpy(c->FltSave + 24, &mx, 4);
    c->ContextFlags = PX_CONTEXT_FULL;
    __atomic_store_n(&t->tramp, 1, __ATOMIC_SEQ_CST);
    if (SetThreadContext(t->h, c))
      ok = 1;
    else
      __atomic_store_n(&t->tramp, 0, __ATOMIC_SEQ_CST);
  }
  ResumeThread(t->h);
  return ok;
}

/* Signal thread: tries to get every deliverable signal delivered. Returns 1
 * when some could not be (retry later). */
static int try_async(void) {
  px_sigthr *list[64];
  int n = 0, left = 0;
  L();
  px_sigbits pp = proc_pending;
  px_sigbits proc_left = 0;
  for (px_sigthr *t = __px_sig_threads; t; t = t->next) {
    if (!t->attached || t->dead)
      continue;
    proc_left |= pp & ~t->mask;
  }
  for (px_sigthr *t = __px_sig_threads; t && n < 64; t = t->next) {
    if (!t->attached || t->dead)
      continue;
    px_sigbits mine = t->pending & ~t->mask;
    px_sigbits proc = pp & ~t->mask;
    if (mine || proc) {
      t->busy++;
      list[n++] = t;
    }
  }
  U();
  int proc_done = proc_left == 0;
  for (int i = 0; i < n; i++) {
    px_sigthr *t = list[i];
    int mine = (t->pending & ~t->mask) != 0;
    if (mine || !proc_done) {
      int ok = inject(t);
      if (ok && !mine)
        proc_done = 1;
      if (!ok && mine)
        left = 1;
    }
  }
  if (!proc_done)
    left = 1;
  L();
  for (int i = 0; i < n; i++) {
    px_sigthr *t = list[i];
    if (--t->busy == 0 && t->dead) {
      U();
      free_rec(t);
      L();
    }
  }
  U();
  return left;
}

static DWORD WINAPI sig_thread_main(LPVOID arg) {
  (void)arg;
  __px_sig_thread_tid = GetCurrentThreadId();
  /* the signal thread blocks every signal: it is never a target, and the
   * SIGEV_THREAD threads it starts inherit that mask (as glibc's do) */
  px_sigthr *me = __px_sig_self();
  if (me) {
    L();
    me->mask = ~PX_UNBLOCKABLE;
    __px_sig_update_events();
    U();
  }
  __px_sig_mbox_set_running();
  DWORD backoff = 1;
  for (;;) {
    __px_sig_mbox_drain();
    DWORD timeout = __px_sig_timers_run();
    if (try_async()) {
      if (backoff < timeout)
        timeout = backoff;
      if (backoff < 32)
        backoff *= 2;
    } else {
      backoff = 1;
    }
    HANDLE hs[64];
    int n = 0;
    hs[n++] = wake_ev;
    HANDLE mb = __px_sig_mbox_event();
    if (mb)
      hs[n++] = mb;
    HANDLE tm = __px_sig_timer_handle();
    if (tm)
      hs[n++] = tm;
    int first_child = n;
    n += __px_sig_child_watch(hs + n, 64 - n);
    DWORD r = WaitForMultipleObjects((DWORD)n, hs, FALSE, timeout);
    if (r >= WAIT_OBJECT_0 + (DWORD)first_child && r < WAIT_OBJECT_0 + (DWORD)n)
      __px_sig_child_event(hs[r - WAIT_OBJECT_0]);
    else if (r == WAIT_OBJECT_0)
      backoff = 1;
    else if (r == WAIT_FAILED)
      Sleep(1);
  }
  return 0;
}

void __px_sig_start_thread(void) {
  if (__atomic_load_n(&thread_started, __ATOMIC_ACQUIRE))
    return;
  if (InterlockedCompareExchange(&thread_started, 1, 0) != 0)
    return;
  sig_once_init();
  st_ctx = (px_context *)(((uintptr_t)malloc(sizeof(px_context) + 16) + 15) & ~(uintptr_t)15);
  HANDLE h = CreateThread(NULL, 65536, sig_thread_main, NULL, 0, NULL);
  if (h) {
    CloseHandle(h);
    /* Mark the mailbox running now, not when the thread gets to run:
     * sigaction() returns here, and a kill() sent after that (say once the
     * process has told its parent it is ready) must be queued for the
     * handler, not take the default action. The thread drains the ring
     * first thing. */
    __px_sig_mbox_set_running();
  }
}

void __px_sig_wake(void) {
  if (wake_ev)
    SetEvent(wake_ev);
}

/* ---- synchronous sources: faults and console events ---- */

/* The handler run on the faulting stack (not the alternate one). Kept out of
 * veh(), whose frame must stay small: after a stack overflow little room is
 * left for it. */
__attribute__((noinline)) static LONG veh_run(px_exc_ptrs *e, px_sigthr *t, int sig, int code, int trapno,
                                              void *addr, long long err) {
  siginfo_t si;
  memset(&si, 0, sizeof si);
  si.si_signo = sig;
  si.si_code = code;
  si.si_addr = addr;
  if (code == SEGV_MAPERR && sig == SIGSEGV && e->rec->ExceptionCode == 0xC0000005u) {
    MEMORY_BASIC_INFORMATION mbi;
    if (VirtualQuery(addr, &mbi, sizeof mbi) && mbi.State == 0x1000 /* MEM_COMMIT */)
      si.si_code = SEGV_ACCERR;
  }
  ucontext_t uc;
  ctx_to_uc(e->ctx, &uc);
  uc.uc_mcontext.gregs[REG_TRAPNO] = trapno;
  uc.uc_mcontext.gregs[REG_CR2] = (greg_t)(uintptr_t)addr;
  uc.uc_mcontext.gregs[REG_ERR] = err;
  dispatch(t, sig, &si, &uc);
  uc_to_ctx(&uc, e->ctx);
  return -1;   /* EXCEPTION_CONTINUE_EXECUTION */
}

static LONG veh(void *p) {
  px_exc_ptrs *e = p;
  int sig = 0, code = 0, trapno = 0;
  void *addr = e->rec->ExceptionAddress;
  switch (e->rec->ExceptionCode) {
  case 0xC0000005u: case 0xC0000006u: case 0xC00000FDu:
    sig = SIGSEGV;
    trapno = 14;
    if (e->rec->NumberParameters >= 2)
      addr = (void *)e->rec->ExceptionInformation[1];
    code = SEGV_MAPERR;
    break;
  case 0xC000001Du: sig = SIGILL; code = ILL_ILLOPC; trapno = 6; break;
  case 0xC0000096u: sig = SIGILL; code = ILL_PRVOPC; trapno = 13; break;
  case 0xC0000094u: sig = SIGFPE; code = FPE_INTDIV; trapno = 0; break;
  case 0xC0000095u: sig = SIGFPE; code = FPE_INTOVF; trapno = 4; break;
  case 0xC000008Eu: case 0x000002B5u: sig = SIGFPE; code = FPE_FLTDIV; trapno = 19; break;
  case 0xC0000091u: sig = SIGFPE; code = FPE_FLTOVF; trapno = 19; break;
  case 0xC0000093u: sig = SIGFPE; code = FPE_FLTUND; trapno = 19; break;
  case 0xC000008Fu: sig = SIGFPE; code = FPE_FLTRES; trapno = 19; break;
  case 0xC0000090u: case 0xC0000092u: case 0xC000008Du: case 0x000002B4u:
    sig = SIGFPE; code = FPE_FLTINV; trapno = 19; break;
  case 0x80000002u: sig = SIGBUS; code = BUS_ADRALN; trapno = 17; break;
  case 0x80000003u: sig = SIGTRAP; code = TRAP_BRKPT; trapno = 3; break;
  case 0x80000004u: sig = SIGTRAP; code = TRAP_TRACE; trapno = 1; break;
  default:
    return 0;
  }
  if (!user_rip(e->ctx->Rip))
    return 0;
  __sighandler_t h = acts[sig].sa_handler;
  px_sigthr *t = h == SIG_DFL || h == SIG_IGN ? NULL : __px_sig_self();
  if (!t || (t->mask & PX_BIT(sig))) {
    /* default action (also for a blocked synchronous signal, as on Linux):
     * the process dies with the exception code, which maps to sig */
    __px_tty_restore();
    return 0;
  }
  long long err = 0;
  if (sig == SIGSEGV && e->rec->NumberParameters >= 1)
    err = 4 | (e->rec->ExceptionInformation[0] == 1 ? 2 : 0) | (e->rec->ExceptionInformation[0] == 8 ? 16 : 0);
  if ((acts[sig].sa_flags & SA_ONSTACK) && !(t->altstack.ss_flags & SS_DISABLE) && !on_alt(t, e->ctx->Rsp) &&
      !t->on_altstack && !t->tramp) {
    /* run the handler on the alternate stack (a stack overflow leaves no
     * room here): continue in sig_tramp there */
    memcpy(t->inj, e->ctx, sizeof(px_context));
    memset(&t->fault_si, 0, sizeof t->fault_si);
    t->fault_si.si_signo = sig;
    t->fault_si.si_code = code;
    t->fault_si.si_addr = addr;
    t->fault_trapno = trapno;
    t->fault_err = err;
    t->fault_sig = sig;
    __atomic_store_n(&t->tramp, 1, __ATOMIC_SEQ_CST);
    e->ctx->Rsp = handler_sp(t, sig, e->ctx->Rsp);
    e->ctx->Rip = (uint64_t)(uintptr_t)sig_tramp;
    e->ctx->Rcx = (uint64_t)(uintptr_t)t;
    e->ctx->EFlags &= ~(0x100u | 0x400u | 0x40000u);
    return -1;
  }
  return veh_run(e, t, sig, code, trapno, addr, err);
}

static void install_veh(void) {
  if (veh_handle)
    return;
  void *h = AddVectoredExceptionHandler(1, veh);
  void *none = NULL;
  if (!__atomic_compare_exchange_n(&veh_handle, &none, h, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {
    /* another thread installed one first: keep both (harmless, the second never runs a handler twice) */
  }
}

static BOOL WINAPI ctrl_handler(DWORD ev) {
  int sig;
  switch (ev) {
  case 0: sig = SIGINT; break;    /* CTRL_C_EVENT */
  case 1: sig = SIGQUIT; break;   /* CTRL_BREAK_EVENT */
  case 2: sig = SIGHUP; break;    /* CTRL_CLOSE_EVENT */
  case 5: case 6: sig = SIGTERM; break;   /* logoff, shutdown */
  default: return FALSE;
  }
  siginfo_t si;
  __px_sig_fill_si(&si, sig, SI_KERNEL);
  si.si_pid = 0;
  si.si_uid = 0;
  __px_sig_post_local(NULL, &si);
  if (ev >= 2) {
    /* the system ends the process when this returns: give the handler time */
    for (int i = 0; i < 450 && (__atomic_load_n(&proc_pending, __ATOMIC_ACQUIRE) & PX_BIT(sig)); i++)
      Sleep(10);
    Sleep(50);
  }
  return TRUE;
}

/* ---- startup ---- */

void __px_sig_init(void) {
  sig_once_init();
  (void)__px_sig_self();
  __px_sig_mbox_init();
  SetConsoleCtrlHandler((PHANDLER_ROUTINE)ctrl_handler, TRUE);
}

/* ---- the API: dispositions and masks ---- */

int sigaction(int sig, const struct sigaction *restrict act, struct sigaction *restrict old) {
  if (!PX_VALID(sig) || (act && (sig == SIGKILL || sig == SIGSTOP))) {
    errno = EINVAL;
    return -1;
  }
  sig_once_init();
  L();
  if (old)
    *old = acts[sig];
  if (act) {
    acts[sig] = *act;
    memset(&acts[sig].sa_mask, 0, sizeof acts[sig].sa_mask);
    acts[sig].sa_mask.__val[0] = act->sa_mask.__val[0] & ~PX_UNBLOCKABLE;
    if (is_ignored(sig)) {
      discard(sig);
      __px_sig_update_events();
    }
    __px_sig_mbox_publish();
  }
  U();
  if (act && sig == SIGCHLD && (act->sa_handler == SIG_IGN || (act->sa_flags & SA_NOCLDWAIT)))
    __px_sig_start_thread();   /* children are reaped automatically */
  if (act && act->sa_handler != SIG_DFL && act->sa_handler != SIG_IGN) {
    handlers_installed = 1;
    __px_sig_start_thread();
    switch (sig) {
    case SIGSEGV: case SIGBUS: case SIGFPE: case SIGILL: case SIGTRAP:
      install_veh();
      break;
    }
  }
  return 0;
}

static int set_mask(int how, const sigset_t *set, sigset_t *old) {
  px_sigthr *t = __px_sig_self();
  if (!t)
    return ENOMEM;
  if (set && how != SIG_BLOCK && how != SIG_UNBLOCK && how != SIG_SETMASK)
    return EINVAL;
  px_sigbits nm;
  L();
  px_sigbits om = t->mask;
  if (set) {
    px_sigbits m = set->__val[0];
    nm = how == SIG_BLOCK ? om | m : how == SIG_UNBLOCK ? om & ~m : m;
    t->mask = nm & ~PX_UNBLOCKABLE;
    __px_sig_update_events();
  } else {
    nm = om;
  }
  U();
  if (old) {
    memset(old, 0, sizeof *old);
    old->__val[0] = om;
  }
  if (set) {
    if (nm & ~om)
      __px_sig_start_thread();   /* blocked signals from other processes must pend */
    __px_sig_check();            /* newly unblocked pending signals are delivered now */
  }
  return 0;
}

int sigprocmask(int how, const sigset_t *restrict set, sigset_t *restrict old) {
  int e = set_mask(how, set, old);
  if (e) {
    errno = e;
    return -1;
  }
  return 0;
}

int pthread_sigmask(int how, const sigset_t *restrict set, sigset_t *restrict old) {
  return set_mask(how, set, old);
}

int sigpending(sigset_t *s) {
  px_sigthr *t = __px_sig_self();
  memset(s, 0, sizeof *s);
  if (!t)
    return 0;
  L();
  s->__val[0] = (t->pending | proc_pending) & t->mask;
  U();
  return 0;
}

int siginterrupt(int sig, int flag) {
  struct sigaction sa;
  if (sigaction(sig, NULL, &sa) < 0)
    return -1;
  if (flag)
    sa.sa_flags &= ~SA_RESTART;
  else
    sa.sa_flags |= SA_RESTART;
  return sigaction(sig, &sa, NULL);
}

int sigaltstack(const stack_t *restrict ss, stack_t *restrict old) {
  px_sigthr *t = __px_sig_self();
  if (!t) {
    errno = ENOMEM;
    return -1;
  }
  if (ss) {
    if (ss->ss_flags & ~(SS_DISABLE | SS_ONSTACK)) {
      errno = EINVAL;
      return -1;
    }
    if (!(ss->ss_flags & SS_DISABLE) && ss->ss_size < MINSIGSTKSZ) {
      errno = ENOMEM;
      return -1;
    }
    if (t->on_altstack) {
      errno = EPERM;
      return -1;
    }
  }
  if (old) {
    *old = t->altstack;
    if (t->on_altstack)
      old->ss_flags |= SS_ONSTACK;
  }
  if (ss) {
    t->altstack = *ss;
    t->altstack.ss_flags &= SS_DISABLE;
    if (!(ss->ss_flags & SS_DISABLE)) {
      /* room for the exception dispatch after a stack overflow */
      typedef BOOL (*guarantee_fn)(ULONG *);
      static guarantee_fn g;
      if (!g)
        g = (guarantee_fn)(void *)GetProcAddress(GetModuleHandleW(u"kernel32.dll"), "SetThreadStackGuarantee");
      ULONG sz = 32768;
      if (g)
        g(&sz);
    }
  }
  return 0;
}

int __px_sig_handlers_installed(void) { return handlers_installed; }

long __px_sig_pipe_wait(HANDLE h) {
  HANDLE ev = __px_sig_event();
  DWORD slice = 1;
  long r;
  __px_sig_nointr++;
  for (;;) {
    DWORD avail = 0;
    if (!PeekNamedPipe(h, NULL, 0, NULL, &avail, NULL)) {
      r = GetLastError() == 109 ? 0 : 0x7fffffff;   /* EOF; else let ReadFile decide */
      break;
    }
    if (avail) {
      r = (long)avail;
      break;
    }
    if (WaitForSingleObject(ev, slice) == WAIT_OBJECT_0) {
      if (__px_sig_check() == 2) {
        errno = EINTR;
        r = -1;
        break;
      }
      slice = 1;
    } else if (slice < 16) {
      slice *= 2;
    }
  }
  __px_sig_nointr--;
  return r;
}

/* ---- the API: generating signals ---- */

int raise(int sig) {
  if (sig == 0)
    return 0;
  if (!PX_VALID(sig)) {
    errno = EINVAL;
    return -1;
  }
  siginfo_t si;
  __px_sig_fill_si(&si, sig, SI_TKILL);
  px_sigthr *t = __px_sig_self();
  if (!t) {
    errno = ENOMEM;
    return -1;
  }
  int e = __px_sig_post_local(t, &si);
  if (e) {
    errno = e;
    return -1;
  }
  __px_sig_check();
  return 0;
}

/* The record of thread tid with a reference (release with
 * __px_sig_rec_unref), or NULL. */
px_sigthr *__px_sig_find_tid_ref(DWORD tid) {
  L();
  px_sigthr *r = NULL;
  for (px_sigthr *t = __px_sig_threads; t; t = t->next)
    if (t->tid == tid && !t->dead)
      r = t;
  if (r)
    r->busy++;
  U();
  return r;
}

void __px_sig_rec_unref(px_sigthr *t) {
  L();
  int f = --t->busy == 0 && t->dead;
  U();
  if (f)
    free_rec(t);
}

/* pthread_kill / pthread_sigqueue / tgkill: 0 or an errno value. */
int __px_sig_thread_kill(unsigned int tid, int sig, int code, const union sigval *val) {
  if (sig < 0 || sig > 64)
    return EINVAL;
  px_sigthr *t = __px_sig_find_tid_ref(tid);
  if (!t)
    return ESRCH;
  int e = 0;
  if (sig) {
    siginfo_t si;
    __px_sig_fill_si(&si, sig, code);
    if (val)
      si.si_value = *val;
    e = __px_sig_post_local(t, &si);
  }
  __px_sig_rec_unref(t);
  if (sig && tid == GetCurrentThreadId())
    __px_sig_check();
  return e;
}

int tgkill(pid_t pid, pid_t tid, int sig) {
  if (pid != (pid_t)GetCurrentProcessId()) {
    errno = ESRCH;
    return -1;
  }
  int e = __px_sig_thread_kill((unsigned)tid, sig, SI_TKILL, NULL);
  if (e) {
    errno = e;
    return -1;
  }
  return 0;
}

/* ---- the API: waiting for signals ---- */

int pause(void) {
  HANDLE ev = __px_sig_event();
  __px_sig_nointr++;
  for (;;) {
    if (__px_sig_check())
      break;
    WaitForSingleObject(ev, INFINITE);
  }
  __px_sig_nointr--;
  errno = EINTR;
  return -1;
}

int sigsuspend(const sigset_t *mask) {
  px_sigthr *t = __px_sig_self();
  if (!t) {
    errno = ENOMEM;
    return -1;
  }
  __px_sig_nointr++;
  L();
  px_sigbits old = t->mask;
  t->mask = mask->__val[0] & ~PX_UNBLOCKABLE;
  __px_sig_update_events();
  U();
  for (;;) {
    if (__px_sig_check())
      break;
    WaitForSingleObject(t->ev, INFINITE);
  }
  __px_sig_nointr--;
  L();
  t->mask = old;
  __px_sig_update_events();
  U();
  __px_sig_check();
  errno = EINTR;
  return -1;
}

int sigpause(int sig) {
  sigset_t s;
  sigprocmask(SIG_BLOCK, NULL, &s);
  sigdelset(&s, sig);
  return sigsuspend(&s);
}

/* sigtimedwait core: 0 with *sig/*si, EAGAIN on timeout, EINTR. ms_total
 * < 0: no timeout. */
static int wait_set(const sigset_t *set, siginfo_t *si, long long timeout_ns, int restart_on_handler) {
  px_sigthr *t = __px_sig_self();
  if (!t)
    return ENOMEM;
  px_sigbits want = set->__val[0] & ~PX_UNBLOCKABLE;
  long long deadline = timeout_ns >= 0 ? __px_sig_mono_ns() + timeout_ns : 0;
  L();
  t->waitset = want;
  __px_sig_update_events();
  U();
  __px_sig_start_thread();
  int r;
  __px_sig_nointr++;
  for (;;) {
    L();
    int sig = take(t, want, si);
    U();
    if (sig) {
      r = 0;
      break;
    }
    int k = __px_sig_check();
    if (k && !restart_on_handler) {
      r = EINTR;
      break;
    }
    if (k)
      continue;
    DWORD ms = INFINITE;
    if (timeout_ns >= 0) {
      long long left = deadline - __px_sig_mono_ns();
      if (left <= 0) {
        r = EAGAIN;
        break;
      }
      long long m = (left + 999999) / 1000000;
      ms = m > 0x7fffffff ? 0x7fffffff : (DWORD)m;
    }
    WaitForSingleObject(t->ev, ms);
  }
  __px_sig_nointr--;
  L();
  t->waitset = 0;
  __px_sig_update_events();
  U();
  return r;
}

int sigwait(const sigset_t *restrict set, int *restrict sig) {
  siginfo_t si;
  int e = wait_set(set, &si, -1, 1);
  if (e)
    return e;
  *sig = si.si_signo;
  return 0;
}

int sigwaitinfo(const sigset_t *restrict set, siginfo_t *restrict info) {
  siginfo_t si;
  int e = wait_set(set, &si, -1, 0);
  if (e) {
    errno = e;
    return -1;
  }
  if (info)
    *info = si;
  return si.si_signo;
}

int sigtimedwait(const sigset_t *restrict set, siginfo_t *restrict info, const struct timespec *restrict ts) {
  long long ns = -1;
  if (ts) {
    if (ts->tv_nsec < 0 || ts->tv_nsec >= 1000000000l || ts->tv_sec < 0) {
      errno = EINVAL;
      return -1;
    }
    ns = (long long)ts->tv_sec * 1000000000ll + ts->tv_nsec;
  }
  siginfo_t si;
  int e = wait_set(set, &si, ns, 0);
  if (e) {
    errno = e;
    return -1;
  }
  if (info)
    *info = si;
  return si.si_signo;
}

/* ---- sigsetjmp / siglongjmp ---- */

void *__px_sigmask_save(sigjmp_buf b, int savemask) {
  b->__mask_was_saved = savemask != 0;
  if (savemask) {
    sigset_t s;
    pthread_sigmask(SIG_BLOCK, NULL, &s);
    memcpy(b->__saved_mask, &s, sizeof b->__saved_mask);
  }
  return NULL;
}

void siglongjmp(sigjmp_buf env, int val) {
  if (env->__mask_was_saved) {
    sigset_t s;
    memcpy(&s, env->__saved_mask, sizeof s);
    px_sigthr *t = __px_sig_self();
    if (t) {
      L();
      t->mask = s.__val[0] & ~PX_UNBLOCKABLE;
      __px_sig_update_events();
      U();
    }
  }
  longjmp(env, val);
}
