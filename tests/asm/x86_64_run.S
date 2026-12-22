/* The assembly half of the test program. It isn't C: don't mind this quote. */
#include "x86_64_run.h"
#define ARG1 %rdi
#define ARG2 %esi
#define LOCAL(x) .L ## x

# a comment with a ' and a #
	.section .rodata
	.globl message
message: .asciz "from assembly"
	.p2align 3
LOCAL(factor): .double FACTOR
LOCAL(table): .long LOCAL(zero) - LOCAL(table), LOCAL(one) - LOCAL(table), LOCAL(two) - LOCAL(table)

	.text
FUNC(sum)
	xorl %eax, %eax
	testl ARG2, ARG2
	jle 2f
1:	addl (ARG1), %eax
	addq $4, ARG1
	decl ARG2
	jnz 1b
2:	ret
END(sum)

FUNC(scale)
	mulsd LOCAL(factor)(%rip), %xmm0
	ret
END(scale)

FUNC(call_back)
	subq $8, %rsp
	movq %rdi, %rax
	movl %esi, %edi
	call *%rax
	leal 1(%rax), %edi
	addq $8, %rsp
	jmp add_one@PLT
END(call_back)

FUNC(table_jump)
	.intel_syntax noprefix
	lea rdx, .Ltable[rip]
	movsxd rax, dword ptr [rdx + rdi*4]
	add rax, rdx
	jmp rax
LOCAL(zero): mov eax, 100
	ret
LOCAL(one): mov eax, 101
	ret
LOCAL(two): mov eax, 102
	ret
	.att_syntax
END(table_jump)

FUNC(add_one)
	leal 1(%rdi), %eax
	ret
END(add_one)

FUNC(get_tls)
	movq thread_value@GOTTPOFF(%rip), %rax
	movl %fs:(%rax), %eax
	ret
END(get_tls)

FUNC(count)
	movq counter@GOTPCREL(%rip), %rdx
#ifdef __x86_64__
	incl (%rdx)
#else
#error wrong target
#endif
	movl (%rdx), %eax
	ret
END(count)
	.section .note.GNU-stack,"",@progbits
