/* fpctl.h - the floating-point control and status registers. andoc has no
 * assembler, so the accesses are small functions in machine code. */
#ifndef ANDOC_RT_FPCTL_H
#define ANDOC_RT_FPCTL_H

#define CODE __attribute__((section(".text"), used, aligned(16)))

#if defined(__aarch64__)

static const unsigned get_fpcr_code[] CODE = {0xD53B4400, 0xD65F03C0};  /* mrs x0, fpcr; ret */
static const unsigned set_fpcr_code[] CODE = {0xD51B4400, 0xD65F03C0};  /* msr fpcr, x0; ret */
static const unsigned get_fpsr_code[] CODE = {0xD53B4420, 0xD65F03C0};  /* mrs x0, fpsr; ret */
static const unsigned set_fpsr_code[] CODE = {0xD51B4420, 0xD65F03C0};  /* msr fpsr, x0; ret */
#define get_fpcr() ((unsigned)((unsigned long (*)(void))get_fpcr_code)())
#define set_fpcr(v) (((void (*)(unsigned long))set_fpcr_code)(v))
#define get_fpsr() ((unsigned)((unsigned long (*)(void))get_fpsr_code)())
#define set_fpsr(v) (((void (*)(unsigned long))set_fpsr_code)(v))

#else

#ifdef _WIN32
#define NO_RED_ZONE
#endif
#ifdef __ANDOC_POSIX__
#define NO_RED_ZONE
#endif

#ifdef NO_RED_ZONE
/* the argument is in ecx; [rsp+8] is the caller's shadow space */
static const unsigned char get_csr_code[] CODE = {
  0x0F, 0xAE, 0x5C, 0x24, 0x08,   /* stmxcsr [rsp+8]   */
  0x8B, 0x44, 0x24, 0x08,         /* mov eax, [rsp+8]  */
  0xC3,
};
static const unsigned char set_csr_code[] CODE = {
  0x89, 0x4C, 0x24, 0x08,         /* mov [rsp+8], ecx  */
  0x0F, 0xAE, 0x54, 0x24, 0x08,   /* ldmxcsr [rsp+8]   */
  0xC3,
};
#else
/* the argument is in edi; [rsp-4] is in the red zone */
static const unsigned char get_csr_code[] CODE = {
  0x0F, 0xAE, 0x5C, 0x24, 0xFC,   /* stmxcsr [rsp-4]   */
  0x8B, 0x44, 0x24, 0xFC,         /* mov eax, [rsp-4]  */
  0xC3,
};
static const unsigned char set_csr_code[] CODE = {
  0x89, 0x7C, 0x24, 0xFC,         /* mov [rsp-4], edi  */
  0x0F, 0xAE, 0x54, 0x24, 0xFC,   /* ldmxcsr [rsp-4]   */
  0xC3,
};
static const unsigned char get_cw_code[] CODE = {
  0xD9, 0x7C, 0x24, 0xFC,         /* fnstcw [rsp-4]         */
  0x0F, 0xB7, 0x44, 0x24, 0xFC,   /* movzx eax, word [rsp-4] */
  0xC3,
};
static const unsigned char set_cw_code[] CODE = {
  0x89, 0x7C, 0x24, 0xFC,         /* mov [rsp-4], edi  */
  0xD9, 0x6C, 0x24, 0xFC,         /* fldcw [rsp-4]     */
  0xC3,
};
#define get_cw() (((unsigned (*)(void))get_cw_code)())
#define set_cw(v) (((void (*)(unsigned))set_cw_code)(v))
#endif
#define get_csr() (((unsigned (*)(void))get_csr_code)())
#define set_csr(v) (((void (*)(unsigned))set_csr_code)(v))

#endif
#endif
