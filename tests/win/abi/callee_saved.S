# Register sentinels for callee_saved.c (assembled by mingw gcc).
#
# u64 check_saved(i64 (*fn)(i64), i64 arg, i64 *result)
#   Fills every callee-saved register of the Microsoft x64 convention (rbx,
#   rbp, rdi, rsi, r12-r15, all 128 bits of xmm6-xmm15) with a sentinel, calls
#   fn(arg), stores its result in *result and returns a mask of the registers
#   that did not survive: bit 0..7 rbx rbp rdi rsi r12 r13 r14 r15, bit 8+k
#   xmm(6+k).
# void clobber_volatile(void)
#   Overwrites every caller-saved register (rax rcx rdx r8-r11, xmm0-xmm5).
	.text
	.globl	check_saved
check_saved:
	push	%rbx
	push	%rbp
	push	%rdi
	push	%rsi
	push	%r12
	push	%r13
	push	%r14
	push	%r15
	sub	$216, %rsp
	movups	%xmm6, 48(%rsp)
	movups	%xmm7, 64(%rsp)
	movups	%xmm8, 80(%rsp)
	movups	%xmm9, 96(%rsp)
	movups	%xmm10, 112(%rsp)
	movups	%xmm11, 128(%rsp)
	movups	%xmm12, 144(%rsp)
	movups	%xmm13, 160(%rsp)
	movups	%xmm14, 176(%rsp)
	movups	%xmm15, 192(%rsp)
	mov	%r8, 32(%rsp)
	mov	%rcx, %rax
	mov	%rdx, %rcx
	movabs	$0x5a00000101010101, %rbx
	movabs	$0x5a00000202020203, %rbp
	movabs	$0x5a00000303030305, %rdi
	movabs	$0x5a00000404040407, %rsi
	movabs	$0x5a00000505050509, %r12
	movabs	$0x5a0000060606060b, %r13
	movabs	$0x5a0000070707070d, %r14
	movabs	$0x5a0000080808080f, %r15
	movabs	$0x5a00000909090911, %r11
	movq	%r11, %xmm6
	movabs	$0x5a00001515151529, %r11
	movq	%r11, %xmm0
	punpcklqdq	%xmm0, %xmm6
	movabs	$0x5a00000a0a0a0a13, %r11
	movq	%r11, %xmm7
	movabs	$0x5a0000161616162b, %r11
	movq	%r11, %xmm0
	punpcklqdq	%xmm0, %xmm7
	movabs	$0x5a00000b0b0b0b15, %r11
	movq	%r11, %xmm8
	movabs	$0x5a0000171717172d, %r11
	movq	%r11, %xmm0
	punpcklqdq	%xmm0, %xmm8
	movabs	$0x5a00000c0c0c0c17, %r11
	movq	%r11, %xmm9
	movabs	$0x5a0000181818182f, %r11
	movq	%r11, %xmm0
	punpcklqdq	%xmm0, %xmm9
	movabs	$0x5a00000d0d0d0d19, %r11
	movq	%r11, %xmm10
	movabs	$0x5a00001919191931, %r11
	movq	%r11, %xmm0
	punpcklqdq	%xmm0, %xmm10
	movabs	$0x5a00000e0e0e0e1b, %r11
	movq	%r11, %xmm11
	movabs	$0x5a00001a1a1a1a33, %r11
	movq	%r11, %xmm0
	punpcklqdq	%xmm0, %xmm11
	movabs	$0x5a00000f0f0f0f1d, %r11
	movq	%r11, %xmm12
	movabs	$0x5a00001b1b1b1b35, %r11
	movq	%r11, %xmm0
	punpcklqdq	%xmm0, %xmm12
	movabs	$0x5a0000101010101f, %r11
	movq	%r11, %xmm13
	movabs	$0x5a00001c1c1c1c37, %r11
	movq	%r11, %xmm0
	punpcklqdq	%xmm0, %xmm13
	movabs	$0x5a00001111111121, %r11
	movq	%r11, %xmm14
	movabs	$0x5a00001d1d1d1d39, %r11
	movq	%r11, %xmm0
	punpcklqdq	%xmm0, %xmm14
	movabs	$0x5a00001212121223, %r11
	movq	%r11, %xmm15
	movabs	$0x5a00001e1e1e1e3b, %r11
	movq	%r11, %xmm0
	punpcklqdq	%xmm0, %xmm15
	call	*%rax
	mov	32(%rsp), %r8
	mov	%rax, (%r8)
	xor	%eax, %eax
	movabs	$0x5a00000101010101, %r11
	cmp	%r11, %rbx
	je	1f
	or	$1, %eax
1:
	movabs	$0x5a00000202020203, %r11
	cmp	%r11, %rbp
	je	1f
	or	$2, %eax
1:
	movabs	$0x5a00000303030305, %r11
	cmp	%r11, %rdi
	je	1f
	or	$4, %eax
1:
	movabs	$0x5a00000404040407, %r11
	cmp	%r11, %rsi
	je	1f
	or	$8, %eax
1:
	movabs	$0x5a00000505050509, %r11
	cmp	%r11, %r12
	je	1f
	or	$16, %eax
1:
	movabs	$0x5a0000060606060b, %r11
	cmp	%r11, %r13
	je	1f
	or	$32, %eax
1:
	movabs	$0x5a0000070707070d, %r11
	cmp	%r11, %r14
	je	1f
	or	$64, %eax
1:
	movabs	$0x5a0000080808080f, %r11
	cmp	%r11, %r15
	je	1f
	or	$128, %eax
1:
	movq	%xmm6, %r11
	movabs	$0x5a00000909090911, %r10
	cmp	%r10, %r11
	jne	2f
	pshufd	$0xEE, %xmm6, %xmm0
	movq	%xmm0, %r11
	movabs	$0x5a00001515151529, %r10
	cmp	%r10, %r11
	je	1f
2:	or	$256, %eax
1:
	movq	%xmm7, %r11
	movabs	$0x5a00000a0a0a0a13, %r10
	cmp	%r10, %r11
	jne	2f
	pshufd	$0xEE, %xmm7, %xmm0
	movq	%xmm0, %r11
	movabs	$0x5a0000161616162b, %r10
	cmp	%r10, %r11
	je	1f
2:	or	$512, %eax
1:
	movq	%xmm8, %r11
	movabs	$0x5a00000b0b0b0b15, %r10
	cmp	%r10, %r11
	jne	2f
	pshufd	$0xEE, %xmm8, %xmm0
	movq	%xmm0, %r11
	movabs	$0x5a0000171717172d, %r10
	cmp	%r10, %r11
	je	1f
2:	or	$1024, %eax
1:
	movq	%xmm9, %r11
	movabs	$0x5a00000c0c0c0c17, %r10
	cmp	%r10, %r11
	jne	2f
	pshufd	$0xEE, %xmm9, %xmm0
	movq	%xmm0, %r11
	movabs	$0x5a0000181818182f, %r10
	cmp	%r10, %r11
	je	1f
2:	or	$2048, %eax
1:
	movq	%xmm10, %r11
	movabs	$0x5a00000d0d0d0d19, %r10
	cmp	%r10, %r11
	jne	2f
	pshufd	$0xEE, %xmm10, %xmm0
	movq	%xmm0, %r11
	movabs	$0x5a00001919191931, %r10
	cmp	%r10, %r11
	je	1f
2:	or	$4096, %eax
1:
	movq	%xmm11, %r11
	movabs	$0x5a00000e0e0e0e1b, %r10
	cmp	%r10, %r11
	jne	2f
	pshufd	$0xEE, %xmm11, %xmm0
	movq	%xmm0, %r11
	movabs	$0x5a00001a1a1a1a33, %r10
	cmp	%r10, %r11
	je	1f
2:	or	$8192, %eax
1:
	movq	%xmm12, %r11
	movabs	$0x5a00000f0f0f0f1d, %r10
	cmp	%r10, %r11
	jne	2f
	pshufd	$0xEE, %xmm12, %xmm0
	movq	%xmm0, %r11
	movabs	$0x5a00001b1b1b1b35, %r10
	cmp	%r10, %r11
	je	1f
2:	or	$16384, %eax
1:
	movq	%xmm13, %r11
	movabs	$0x5a0000101010101f, %r10
	cmp	%r10, %r11
	jne	2f
	pshufd	$0xEE, %xmm13, %xmm0
	movq	%xmm0, %r11
	movabs	$0x5a00001c1c1c1c37, %r10
	cmp	%r10, %r11
	je	1f
2:	or	$32768, %eax
1:
	movq	%xmm14, %r11
	movabs	$0x5a00001111111121, %r10
	cmp	%r10, %r11
	jne	2f
	pshufd	$0xEE, %xmm14, %xmm0
	movq	%xmm0, %r11
	movabs	$0x5a00001d1d1d1d39, %r10
	cmp	%r10, %r11
	je	1f
2:	or	$65536, %eax
1:
	movq	%xmm15, %r11
	movabs	$0x5a00001212121223, %r10
	cmp	%r10, %r11
	jne	2f
	pshufd	$0xEE, %xmm15, %xmm0
	movq	%xmm0, %r11
	movabs	$0x5a00001e1e1e1e3b, %r10
	cmp	%r10, %r11
	je	1f
2:	or	$131072, %eax
1:
	movups	48(%rsp), %xmm6
	movups	64(%rsp), %xmm7
	movups	80(%rsp), %xmm8
	movups	96(%rsp), %xmm9
	movups	112(%rsp), %xmm10
	movups	128(%rsp), %xmm11
	movups	144(%rsp), %xmm12
	movups	160(%rsp), %xmm13
	movups	176(%rsp), %xmm14
	movups	192(%rsp), %xmm15
	add	$216, %rsp
	pop	%r15
	pop	%r14
	pop	%r13
	pop	%r12
	pop	%rsi
	pop	%rdi
	pop	%rbp
	pop	%rbx
	ret

	.globl	clobber_volatile
clobber_volatile:
	movabs	$0x6666666666666666, %rax
	mov	%rax, %rcx
	mov	%rax, %rdx
	mov	%rax, %r8
	mov	%rax, %r9
	mov	%rax, %r10
	mov	%rax, %r11
	movq	%rax, %xmm0
	punpcklqdq	%xmm0, %xmm0
	movq	%rax, %xmm1
	punpcklqdq	%xmm1, %xmm1
	movq	%rax, %xmm2
	punpcklqdq	%xmm2, %xmm2
	movq	%rax, %xmm3
	punpcklqdq	%xmm3, %xmm3
	movq	%rax, %xmm4
	punpcklqdq	%xmm4, %xmm4
	movq	%rax, %xmm5
	punpcklqdq	%xmm5, %xmm5
	ret
