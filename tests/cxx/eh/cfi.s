# Every .cfi_* directive the assembler implements, for x86_64; compared with gas.
	.text
	.globl	f
	.type	f, @function
f:
	.cfi_startproc
	.cfi_personality 0x9b, DW.ref.pers
	.cfi_lsda 0x1b, .Llsda
	push	%rbx
	.cfi_adjust_cfa_offset 8
	.cfi_rel_offset %rbx, 0
	push	%r12
	.cfi_def_cfa_offset 24
	.cfi_offset 12, -24
	.cfi_remember_state
	push	%rbp
	.cfi_adjust_cfa_offset 8
	.cfi_offset rbp, -32
	mov	%rsp, %rbp
	.cfi_def_cfa_register %rbp
	jmp	1f
	.skip	70
1:	nop
	.cfi_register %r13, %r9
	.skip	300, 0x90
	.cfi_undefined r14
	.cfi_same_value %r15
	.cfi_val_offset 5, -16
	.cfi_escape 0x10, 0x3, 0x2, 0x76, 0x78
	.skip	70000, 0x90
	.cfi_restore_state
	.cfi_restore %rbx, 12
	jmp	f
	.cfi_def_cfa %rsp, 8
	.cfi_offset 34, 16
	ret
	.cfi_endproc
	.size	f, .-f

	.section .text.g, "axG", @progbits, g, comdat
	.weak	g
g:
	.cfi_startproc simple
	.cfi_signal_frame
	.cfi_return_column 5
	.cfi_def_cfa rdi, 0
	.cfi_offset %rip, 128
	ret
	.cfi_endproc

	.text
h:
	.cfi_startproc
	ret
	.cfi_endproc

	.section .gcc_except_table, "a", @progbits
	.long	0
.Llsda:
	.byte	0xff, 0xff, 1, 0
	.hidden	DW.ref.pers
	.weak	DW.ref.pers
	.section .data.rel.local.DW.ref.pers, "awG", @progbits, DW.ref.pers, comdat
	.align	8
DW.ref.pers:
	.quad	pers
	.section .note.GNU-stack, "", @progbits
