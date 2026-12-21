/* Synchronous signals from faults: SIGSEGV with si_addr and si_code, leaving
 * the handler with siglongjmp (mask restored), SIGFPE for an integer
 * division by zero, a handler that changes the resume address through the
 * ucontext, a blocked SIGSEGV still kills (child). */
#define _GNU_SOURCE
#include <setjmp.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <unistd.h>
#include "sig_check.h"

static sigjmp_buf jb;
static volatile void *fault_addr;
static volatile int fault_code, fault_sig, in_mask;

static void on_fault(int s, siginfo_t *si, void *uc) {
  (void)uc;
  fault_sig = s;
  fault_addr = si->si_addr;
  fault_code = si->si_code;
  sigset_t cur;
  sigprocmask(SIG_BLOCK, NULL, &cur);
  in_mask = sigismember(&cur, s);
  siglongjmp(jb, 1);
}

static volatile int recovered;
static void recover(void) {
  recovered = 1;
  siglongjmp(jb, 2);
}
static void on_fault_redirect(int s, siginfo_t *si, void *ucv) {
  (void)s;
  (void)si;
  ucontext_t *uc = ucv;
  uc->uc_mcontext.gregs[REG_RSP] = (uc->uc_mcontext.gregs[REG_RSP] & ~15ll) - 8;
  uc->uc_mcontext.gregs[REG_RIP] = (greg_t)(void *)recover;
}

static volatile int zero = 0;

int main(void) {
  struct sigaction sa;
  memset(&sa, 0, sizeof sa);
  sa.sa_sigaction = on_fault;
  sa.sa_flags = SA_SIGINFO;
  sigaction(SIGSEGV, &sa, NULL);
  sigaction(SIGFPE, &sa, NULL);

  volatile int *bad = (int *)(uintptr_t)0x10;
  if (sigsetjmp(jb, 1) == 0) {
    *bad = 1;
    CHECK(0, "no fault");
  }
  CHECK(fault_sig == SIGSEGV && fault_addr == (void *)bad && fault_code == SEGV_MAPERR, "SIGSEGV siginfo");
  CHECK(in_mask == 1, "SIGSEGV blocked in its handler");
  sigset_t cur;
  sigprocmask(SIG_BLOCK, NULL, &cur);
  CHECK(!sigismember(&cur, SIGSEGV), "mask restored by siglongjmp");

  /* a write to a read-only page: SEGV_ACCERR */
  char *ro = mmap(NULL, 4096, PROT_READ, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
  fault_sig = 0;
  if (sigsetjmp(jb, 1) == 0)
    *(volatile char *)(ro + 8) = 1;
  CHECK(fault_sig == SIGSEGV && fault_addr == ro + 8 && fault_code == SEGV_ACCERR, "SEGV_ACCERR");

  fault_sig = 0;
  if (sigsetjmp(jb, 1) == 0) {
    volatile int r = 10 / zero;
    (void)r;
  }
  CHECK(fault_sig == SIGFPE && fault_code == FPE_INTDIV, "SIGFPE integer division");

  /* the handler changes RIP/RSP; execution continues there */
  sa.sa_sigaction = on_fault_redirect;
  sigaction(SIGSEGV, &sa, NULL);
  int r = sigsetjmp(jb, 1);
  if (r == 0)
    *bad = 2;
  CHECK(r == 2 && recovered, "ucontext changes applied");

  /* a fault while SIGSEGV is blocked takes the default action */
  pid_t p = fork();
  if (p == 0) {
    char *av[] = {"faults", "segv", NULL};
    execv("./sigkid.exe", av);
    _exit(127);
  }
  int st;
  waitpid(p, &st, 0);
  CHECK(WIFSIGNALED(st) && WTERMSIG(st) == SIGSEGV, "blocked SIGSEGV kills");
  DONE();
}
