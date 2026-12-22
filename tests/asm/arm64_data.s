// Literal pools, .req, labels, symbol differences, relocations and data.
// arm64_data.expect is what GNU as makes of it (arm64.sh compares).
	.arch armv8-a+crc
	.arch_extension crypto
Foo	.req x3
bar	.req v4
wx	.req w9
	.text
f:	mov Foo, #1
	add foo, FOO, x1
	add bar.4s, bar.4s, v1.4s
	ld1 {bar.4s}, [Foo]
	str wx, [Foo, #(1f-f)]
	.unreq wx
	ldr x0, =0x123456789abcdef0
	ldr w1, =sym
	ldr x2, =sym+8
	ldr x4, =sym+8
	ldr q0, =0x11
	ldr d1, =0x3ff0000000000000
	add x5, x5, #:lo12:.Lloc
	adrp x5, .Lloc
	bl ext
	bl f
	bl g
	b.ne 2f
	tbz w0, #3, 2f
	cbz x1, 2f
	sub x1, x1, #(2f-f)
	ldr x3, [x4, #2f-f+4]
	ldp x3, x4, [x4, #2f-1f+4]
1:	nop
2:	ret
	.ltorg
	.balign 16
	.globl g
g:	ldr x9, =f
	adr x1, 1b
	adr x1, g
	blr x1
	movz x1, #:abs_g1:f
	b g
	bl .Lloc
	.inst 0xd503201f, 0xd503201f
	.byte 1
	.align 3
	nop
	.p2align 4,,11
	.xword sym, f, g, . , sym-.
	.word sym-., 2b-1b, .Lloc
	.hword 1, 2b-f
	.section .foo,"ax"
	ldr x1, =0x77
	ldr s1, =1
	.data
.Lloc:	.dword .Lloc
	.byte (3f-.Lloc)/4
3:

	.section .relocs,"ax"
	adrp x0, :got:v
	ldr x0, [x0, #:got_lo12:v]
	ldr x0, :got:v
	ldr x0, [x0, :gotpage_lo15:v]
	adrp x0, v+4
	adrp x0, :pg_hi21_nc:v
	add x0, x0, :lo12:v+4
	ldrb w1, [x0, :lo12:v]
	strh w1, [x0, :lo12:v]
	ldr s1, [x0, :lo12:v]
	ldr d1, [x0, :lo12:v]
	str q1, [x0, :lo12:v]
	prfm pldl1keep, [x0, :lo12:v]
	ldr x3, v
	adr x3, v
	movz x1, #:abs_g3:v
	movk x1, #:abs_g2_nc:v
	movk x1, #:abs_g1_nc:v
	movk x1, #:abs_g0_nc:v
	movz x1, #:abs_g0_s:v
	movz x1, #:prel_g1:v
	adrp x0, :tlsdesc:tl
	ldr x1, [x0, #:tlsdesc_lo12:tl]
	add x0, x0, :tlsdesc_lo12:tl
	.tlsdesccall tl
	blr x1
	adrp x0, :gottprel:tl
	ldr x0, [x0, :gottprel_lo12:tl]
	add x0, x0, :tprel_hi12:tl
	add x0, x0, :tprel_lo12_nc:tl
	add x0, x0, #:tprel_lo12:tl
	ldr w0, [x0, :tprel_lo12:tl]
	ldrb w0, [x0, :tprel_lo12_nc:tl]
	movz x0, #:tprel_g1:tl
	movk x0, #:tprel_g0_nc:tl
	add x0, x0, :dtprel_hi12:tl, lsl #12
	adrp x0, :tlsgd:tl
	add x0, x0, :tlsgd_lo12:tl
	b.eq v
	cbnz w1, v
	tbnz x1, #40, v
	.text
	.irp	r, x0, x1
	ldr \r, =ext2
	.endr
	.macro push2 a, b
	stp \a, \b, [sp, #-16]!
	.endm
	push2 x29, x30
	b . + 8
	b . - 4
	cbz x0, .
	ldr x0, [x1, #(8*3)] ; ldr x0, [x1, 8*4]	// two on one line
