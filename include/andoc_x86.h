/* andoc_x86.h - what the headers for x86 instructions share.

   They follow Intel's description of the functions. A function is one of
   - GNU's operators on vectors, which the compiler can fold and optimize;
   - __builtin_andoc_insn, one instruction as text, with its operands. A mark
     in front of the text says how the last vector may be a memory operand:
     {m} 16 aligned bytes, {m2} {m4} {m8} so many bytes at any address, {mu}
     16 or 32 bytes at any address;
   - an asm statement if the instruction has fixed registers or side effects.
   It is a macro if an operand has to be a constant. docs/SIMD.md has the rest. */
#ifndef _ANDOC_X86_H
#define _ANDOC_X86_H
#ifndef __x86_64__
#error "the headers for x86 instructions need an x86_64 target"
#endif
/* Numbers in memory that may belong to an object of any type, at any address. */
typedef short __x86_hi __attribute__((__may_alias__, __aligned__(1)));
typedef int __x86_si __attribute__((__may_alias__, __aligned__(1)));
typedef long long __x86_di __attribute__((__may_alias__, __aligned__(1)));
#define __x86_fn static __inline __attribute__((__always_inline__, __artificial__))
#endif
