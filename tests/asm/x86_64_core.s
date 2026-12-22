# The part of the assembler that all targets share: statements, expressions,
# sections, macros, conditionals, symbols. x86_64_core.expect has the result.
	.file "core.c"
	.text
	.globl	start, stop; .type start, @function
start:	/* a comment
	   of two lines */ nop; nop	# another ; one
1:	jmp 1b; jmp 2f; .skip 3, 0xcc
2:	jne 1b
	je far
	call start
	call local
	call outside@PLT
	jmp outside
local:	ret
	.size start, . - start
	.p2align 4,,10
	.p2align 3
	.fill 200, 1, 0x90
far:	.balign 32
	ret
.Lend:
stop = .Lend

	.data
	.byte 1, -1, 255, 'a, 'b', '\n', '\\', '", 0x7f, 0177, 0b101, (3 + 4) * 2
	.word 0x1234, -2; .short 5; .value 6; .hword 7; .2byte 8
	.long 1+2*3, 7/2, -7/2, 7%4, 1<<4|1, ~0, !1, 6 & 3 ^ 1, 1 == 1, 1 != 1, 2 > 1, 1 && 0, 1 || 0
	.int 5, 0xffffffff; .4byte 9
	.quad -1, 0x123456789abcdef0, start, start+4, .Lend-start, outside-8
	.8byte 3
	.octa 0x0102030405060708090a0b0c0d0e0f10, -1
	.balign 8
here:	.long here - ., . - here, 2f - 1f
1:	.ascii "a\tb\"\\\101\x42\r", "two"
2:	.asciz "", "z", "one" "two"
	.string "s\n"
	.string16 "ab"
	.string32 "c"
	.float 1.5, -0.1, 1e10, 0f2.5; .single 3
	.double 1.5, 3.14159265358979323846, 1e-310; .tfloat 1.25
	.uleb128 0, 127, 128, 624485, far - start
	.sleb128 0, -1, 63, 64, -64, -65, -123456
	.zero 3; .space 2, 7; .skip 1
	.fill 2, 2, 0x1234; .fill 3; .fill 1, 8, 5
	.org here + 300, 0xee
	.byte 0
	.byte 1; .p2alignw 3, 0x5aa5
	.dc.b 1; .dc.w 2; .dc.l 3; .dc.a 4; .dcb.b 2, 9; .ds.b 2

	# sections
	.section .rodata.str1.1, "aMS", @progbits, 1
.LC0:	.string "merged"
	.section .rodata.cst8,"aM",@progbits,8
.LC1:	.double 2.5
	.section .tdata, "awT", @progbits
tv:	.long 1
	.section .tbss, "awT", @nobits
tz:	.zero 8
	.section .text.once, "axG", @progbits, once, comdat
	.weak once
	.type once, %function
once:	ret
	.section .init_array, "aw"
	.quad start
	.section custom, "a"
	.long .LC0 - ., .LC1 - .
	.quad .LC0, .LC1 + 0
	.pushsection .note.x, "", @note; .long 1; .popsection
	.long 2
	.previous
	.quad stop
	.section custom; .subsection 1; .byte 0x11; .subsection 0; .byte 0x22
	.bss
	.lcomm lc, 10
	.comm shared, 24, 16
	.local priv; .comm priv, 4, 4
b1:	.zero 5
	.text 1
	ud2
	.text 0
	int3

	# symbols
	.set c1, 5
	.equ c2, c1 * 2
c3 = c2 + 1
	.equiv c4, 4
	.globl c3
	.data
	.long c1, c2, c3, c4
	.set c1, 6
	.long c1, c2
v:	.long 0
	.hidden v
	.globl v
	.protected prot; .globl prot
prot:	.long 1
	.internal inner; .globl inner
inner:	.long 2
	.weak undefw
	.quad undefw
	.type v, @object
	.size v, 4
	.globl never_used
alias = v
	.globl alias
	.weakref wr, target_of_wr
	.quad wr
	.type ifn, @gnu_indirect_function
	.text
ifn:	ret
	call ifn

	# macros
	.macro two a, b=7
	.byte \a, \b
	.endm
	.macro all first:req, rest:vararg
	.byte \first
	.ifnb \rest
	all \rest
	.endif
	.endm
	.macro label
	.byte \@
.Lm\@:	.byte .Lm\@ - . + 1
	.endm
	.macro reg r
	mov %\r, %rax
	movq $\r\()_const, %rbx
	.endm
	.set rdx_const, 3
	.data
	two 1
	two 1, 2
	two b=3, a=4
	two (1 + 2), 9
	all 1, 2, 3, 4
	label
	label
	.rept 3
	.byte 0xab
	.endr
	.irp x, 1, 2, 3
	.byte \x * 2
	.endr
	.irpc c, 123
	.byte 0x\c
	.endr
	.macro nest n
	.if \n
	.byte \n
	nest "(\n - 1)"
	.endif
	.endm
	nest 3
	.macro early
	.byte 1
	.exitm
	.byte 2
	.endm
	early
	.purgem early
	.macro early
	.byte 3
	.endm
	early
	.text
	reg rdx

	# conditionals
	.data
	.if 0
	.byte 1
	.if 1
	.byte 2
	.else
	garbage that is not read
	.endif
	.elseif 1
	.byte 3
	.else
	.byte 4
	.endif
	.ifdef start; .byte 5; .endif
	.ifndef start; .byte 6; .else; .byte 7; .endif
	.ifc abc, abc; .byte 8; .endif
	.ifnc abc,abd; .byte 9; .endif
	.ifeqs "a", "a"; .byte 10; .endif
	.ifb ; .byte 11; .endif
	.ifeq 0; .byte 12; .endif
	.ifgt 1; .byte 13; .endif
	.ifle 1; .byte 14; .endif
# 1 "other.c"
	.end
	this is not read
