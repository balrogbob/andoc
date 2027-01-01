/* SPDX-FileCopyrightText: 2026 Joshua Richards
 * SPDX-License-Identifier: Apache-2.0 */
/* core_fork.c - fork() and vfork() for the fork-then-exec pattern
 * ("vfork-style"; a true fork is a later phase).
 *
 * <unistd.h> defines fork() as __px_fork_setjmp(__px_fork_prepare()):
 *  - __px_fork_prepare saves the parent's state: the fd table (the child
 *    gets a copy whose changes - dup2, close, open - do not touch the
 *    parent's), environ (setenv in the child is undone) and the current
 *    directory; it returns the jump buffer.
 *  - __px_fork_setjmp (machine code, the _setjmp of runtime/windows/setjmp.c
 *    preceded by a NULL check) saves the caller's registers and returns 0:
 *    the caller continues as the child, in the same process and on the same
 *    stack (below the caller's frame, which it must not leave: the vfork
 *    rule).
 *  - When the child calls an exec function, the real child process is
 *    started with the child's fd table, environment and directory; the
 *    parent's are restored and longjmp returns from fork() again, now with
 *    the child's pid. If the child calls _exit(n) instead, fork() returns the
 *    pid of a child that has already exited with status n (waitpid reports
 *    it). The name contains "setjmp" so andoc compiles the calling function
 *    as returning twice.
 * Memory written by the child is the parent's (vfork semantics), and other
 * threads see the child's fd table, environment and directory meanwhile.
 * A fork() inside the child fails with EAGAIN. */
#include <stdlib.h>
#include <string.h>
/* not <unistd.h>: it declares __px_fork_setjmp as a function */
#include "px_internal.h"

void longjmp(void *buf, int val);   /* runtime/windows/setjmp.c */

static struct {
  int active;
  px_fdview saved;           /* the parent's fd table */
  char **saved_env;
  px_wchar *saved_cwd;
  _Alignas(16) unsigned char jb[256];
} vf;

extern int __px_env_nowin32;

int __px_in_vfork_child(void) {
  return vf.active;
}

void *__px_fork_prepare(void) {
  if (vf.active) {
    errno = EAGAIN;
    return NULL;
  }
  px_fdview copy;
  if (__px_fdview_take(&copy) < 0)
    return NULL;
  px_wchar cwd[32768];
  DWORD n = GetCurrentDirectoryW(32768, cwd);
  char **env = __px_env_save();
  px_wchar *wcwd = (n && n < 32768) ? __px_wdup(cwd) : NULL;
  if (!env || !wcwd) {
    free(env);
    free(wcwd);
    __px_fdview_release(&copy);
    errno = ENOMEM;
    return NULL;
  }
  /* the live table becomes the child's copy; the original is kept */
  __px_fdview_swap(&copy, &vf.saved);
  vf.saved_env = env;
  vf.saved_cwd = wcwd;
  __px_env_nowin32 = 1;
  __px_sig_vfork(1);   /* W2b sig: the child's signal changes are undone on return */
  vf.active = 1;
  return vf.jb;
}

/* Back to the parent: drop the child's state, restore the parent's and
 * return from fork() with pid. */
void __px_vfork_return(int pid) {
  px_fdview child;
  __px_fdview_swap(&vf.saved, &child);
  __px_fdview_release(&child);
  __px_env_restore(vf.saved_env);
  vf.saved_env = NULL;
  __px_env_nowin32 = 0;
  if (vf.saved_cwd) {
    SetCurrentDirectoryW(vf.saved_cwd);
    free(vf.saved_cwd);
    vf.saved_cwd = NULL;
  }
  vf.active = 0;
  __px_sig_vfork(0);
  longjmp(vf.jb, pid);
  for (;;)
    ;
}

void __px_vfork_exit_status(int wstatus) {
  int pid = __px_child_add_exited(wstatus);
  __px_vfork_return(pid);
}

void __px_vfork_exit(int code) {
  __px_vfork_exit_status((code & 0xff) << 8);
}

/* pid_t __px_fork_setjmp(void *jb [rcx]): -1 for NULL, else _setjmp(jb). */
__attribute__((section(".text"), used, aligned(16)))
const unsigned char __px_fork_setjmp[] = {
  0x48, 0x85, 0xC9,                   /* test rcx, rcx            */
  0x75, 0x06,                         /* jnz  1f                  */
  0xB8, 0xFF, 0xFF, 0xFF, 0xFF,       /* mov  eax, -1             */
  0xC3,                               /* ret                      */
  0x48, 0x8B, 0x04, 0x24,             /* 1: mov rax, [rsp]        */
  0x48, 0x89, 0x19,                   /* mov  [rcx], rbx          */
  0x48, 0x89, 0x69, 0x08,             /* mov  [rcx+0x08], rbp     */
  0x48, 0x89, 0x79, 0x10,             /* mov  [rcx+0x10], rdi     */
  0x48, 0x89, 0x71, 0x18,             /* mov  [rcx+0x18], rsi     */
  0x4C, 0x89, 0x61, 0x20,             /* mov  [rcx+0x20], r12     */
  0x4C, 0x89, 0x69, 0x28,             /* mov  [rcx+0x28], r13     */
  0x4C, 0x89, 0x71, 0x30,             /* mov  [rcx+0x30], r14     */
  0x4C, 0x89, 0x79, 0x38,             /* mov  [rcx+0x38], r15     */
  0x48, 0x8D, 0x54, 0x24, 0x08,       /* lea  rdx, [rsp+8]        */
  0x48, 0x89, 0x51, 0x40,             /* mov  [rcx+0x40], rdx     */
  0x48, 0x89, 0x41, 0x48,             /* mov  [rcx+0x48], rax     */
  0x0F, 0xAE, 0x59, 0x50,             /* stmxcsr [rcx+0x50]       */
  0xD9, 0x79, 0x54,                   /* fnstcw [rcx+0x54]        */
  0xF3, 0x0F, 0x7F, 0x71, 0x60,       /* movdqu [rcx+0x60], xmm6  */
  0xF3, 0x0F, 0x7F, 0x79, 0x70,       /* movdqu [rcx+0x70], xmm7  */
  0xF3, 0x44, 0x0F, 0x7F, 0x81, 0x80, 0, 0, 0, /* movdqu [rcx+0x80], xmm8  */
  0xF3, 0x44, 0x0F, 0x7F, 0x89, 0x90, 0, 0, 0, /* movdqu [rcx+0x90], xmm9  */
  0xF3, 0x44, 0x0F, 0x7F, 0x91, 0xA0, 0, 0, 0, /* movdqu [rcx+0xa0], xmm10 */
  0xF3, 0x44, 0x0F, 0x7F, 0x99, 0xB0, 0, 0, 0, /* movdqu [rcx+0xb0], xmm11 */
  0xF3, 0x44, 0x0F, 0x7F, 0xA1, 0xC0, 0, 0, 0, /* movdqu [rcx+0xc0], xmm12 */
  0xF3, 0x44, 0x0F, 0x7F, 0xA9, 0xD0, 0, 0, 0, /* movdqu [rcx+0xd0], xmm13 */
  0xF3, 0x44, 0x0F, 0x7F, 0xB1, 0xE0, 0, 0, 0, /* movdqu [rcx+0xe0], xmm14 */
  0xF3, 0x44, 0x0F, 0x7F, 0xB9, 0xF0, 0, 0, 0, /* movdqu [rcx+0xf0], xmm15 */
  0x31, 0xC0,                         /* xor  eax, eax            */
  0xC3,                               /* ret                      */
};

/* fork/vfork called without <unistd.h>'s macro (through a pointer, or
 * undeclared) cannot return twice correctly: they fail. */
pid_t fork(void) {
  errno = ENOSYS;
  return -1;
}

pid_t vfork(void) {
  errno = ENOSYS;
  return -1;
}
