// unwind_regs.c - the unwinder's entry points, which save the registers that
// a function must preserve, and the jump to a landing pad.
//
// Each entry point f stores a SavedRegs (unwind_priv.h) on the stack, passes
// its address as an additional last argument to andoc_f, and returns what that
// returns. The CFI lets another unwinder or a debugger pass through. On Windows
// this is done in frames_win.h.
#ifndef __ANDOC_WINDOWS__
#if defined(__x86_64__)
#define ENTRY(name, impl, arg)                                                         \
  __asm__(".text\n.p2align 4\n.globl " name "\n.hidden " name "\n"                     \
          ".type " name ",@function\n" name ":\n"                                      \
          "  .cfi_startproc\n"                                                         \
          "  subq $72, %rsp\n"                                                         \
          "  .cfi_adjust_cfa_offset 72\n"                                              \
          "  movq %rbx, (%rsp)\n"                                                      \
          "  movq %rbp, 8(%rsp)\n"                                                     \
          "  movq %r12, 16(%rsp)\n"                                                    \
          "  movq %r13, 24(%rsp)\n"                                                    \
          "  movq %r14, 32(%rsp)\n"                                                    \
          "  movq %r15, 40(%rsp)\n"                                                    \
          "  leaq 80(%rsp), %rax\n"                                                    \
          "  movq %rax, 48(%rsp)\n"                                                    \
          "  movq 72(%rsp), %rax\n"                                                    \
          "  movq %rax, 56(%rsp)\n"                                                    \
          "  movq %rsp, " arg "\n"                                                     \
          "  call " impl "\n"                                                          \
          "  addq $72, %rsp\n"                                                         \
          "  .cfi_adjust_cfa_offset -72\n"                                             \
          "  ret\n"                                                                    \
          "  .cfi_endproc\n"                                                           \
          ".size " name ", .-" name "\n")
#define ARG1 "%rsi"
#define ARG2 "%rdx"
#define ARG3 "%rcx"

// andoc_uw_jump(regs, ip): regs is indexed by DWARF register number.
__asm__(".text\n.p2align 4\n.globl andoc_uw_jump\n.hidden andoc_uw_jump\n"
        ".type andoc_uw_jump,@function\nandoc_uw_jump:\n"
        "  movq (%rdi), %rax\n"
        "  movq 8(%rdi), %rdx\n"
        "  movq 24(%rdi), %rbx\n"
        "  movq 48(%rdi), %rbp\n"
        "  movq 96(%rdi), %r12\n"
        "  movq 104(%rdi), %r13\n"
        "  movq 112(%rdi), %r14\n"
        "  movq 120(%rdi), %r15\n"
        "  movq 56(%rdi), %rsp\n"
        "  jmp *%rsi\n"
        ".size andoc_uw_jump, .-andoc_uw_jump\n");
#elif defined(__aarch64__)
#define ENTRY(name, impl, arg)                                                         \
  __asm__(".text\n.p2align 4\n.globl " name "\n.hidden " name "\n"                     \
          ".type " name ",%function\n" name ":\n"                                      \
          "  .cfi_startproc\n"                                                         \
          "  sub sp, sp, #192\n"                                                       \
          "  .cfi_adjust_cfa_offset 192\n"                                             \
          "  stp x19, x20, [sp]\n"                                                     \
          "  stp x21, x22, [sp, #16]\n"                                                \
          "  stp x23, x24, [sp, #32]\n"                                                \
          "  stp x25, x26, [sp, #48]\n"                                                \
          "  stp x27, x28, [sp, #64]\n"                                                \
          "  stp x29, x30, [sp, #80]\n"                                                \
          "  .cfi_offset 30, -104\n"                                                   \
          "  add x16, sp, #192\n"                                                      \
          "  str x16, [sp, #96]\n"                                                     \
          "  stp d8, d9, [sp, #104]\n"                                                 \
          "  stp d10, d11, [sp, #120]\n"                                               \
          "  stp d12, d13, [sp, #136]\n"                                               \
          "  stp d14, d15, [sp, #152]\n"                                               \
          "  mov " arg ", sp\n"                                                        \
          "  bl " impl "\n"                                                            \
          "  ldr x30, [sp, #88]\n"                                                     \
          "  .cfi_restore 30\n"                                                        \
          "  add sp, sp, #192\n"                                                       \
          "  .cfi_adjust_cfa_offset -192\n"                                            \
          "  ret\n"                                                                    \
          "  .cfi_endproc\n"                                                           \
          ".size " name ", .-" name "\n")
#define ARG1 "x1"
#define ARG2 "x2"
#define ARG3 "x3"

__asm__(".text\n.p2align 4\n.globl andoc_uw_jump\n.hidden andoc_uw_jump\n"
        ".type andoc_uw_jump,%function\nandoc_uw_jump:\n"
        "  ldp x19, x20, [x0, #152]\n"
        "  ldp x21, x22, [x0, #168]\n"
        "  ldp x23, x24, [x0, #184]\n"
        "  ldp x25, x26, [x0, #200]\n"
        "  ldp x27, x28, [x0, #216]\n"
        "  ldp x29, x30, [x0, #232]\n"
        "  ldr x17, [x0, #248]\n"
        "  add x2, x0, #576\n"
        "  ldp d8, d9, [x2]\n"
        "  ldp d10, d11, [x2, #16]\n"
        "  ldp d12, d13, [x2, #32]\n"
        "  ldp d14, d15, [x2, #48]\n"
        "  mov x16, x1\n"
        "  ldp x0, x1, [x0]\n"
        "  mov sp, x17\n"
        "  br x16\n"      // x16: a landing pad may start with bti j
        ".size andoc_uw_jump, .-andoc_uw_jump\n");

// andoc_uw_strip(address): without its pointer authentication code
// (xpaclri, a no-op on processors without PAC).
__asm__(".text\n.p2align 4\n.globl andoc_uw_strip\n.hidden andoc_uw_strip\n"
        ".type andoc_uw_strip,%function\nandoc_uw_strip:\n"
        "  mov x1, x30\n"
        "  mov x30, x0\n"
        "  hint #7\n"
        "  mov x0, x30\n"
        "  mov x30, x1\n"
        "  ret\n"
        ".size andoc_uw_strip, .-andoc_uw_strip\n");
#endif

ENTRY("_Unwind_RaiseException", "andoc_uw_raise", ARG1);
ENTRY("_Unwind_Resume", "andoc_uw_resume", ARG1);
ENTRY("_Unwind_Resume_or_Rethrow", "andoc_uw_rethrow", ARG1);
ENTRY("_Unwind_ForcedUnwind", "andoc_uw_forced", ARG3);
ENTRY("_Unwind_Backtrace", "andoc_uw_backtrace", ARG2);
#endif
