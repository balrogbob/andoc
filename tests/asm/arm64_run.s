// Called by arm64_run.c. Each function uses something that only works if
// assembler and linker agree.
	.text
	.globl sum_words
	.type sum_words, %function
sum_words:				// (int *p, long n)
	mov x2, #0
	cbz x1, 2f
1:	ldrsw x3, [x0], #4
	add x2, x2, x3
	subs x1, x1, #1
	b.ne 1b
2:	mov x0, x2
	ret
	.size sum_words, . - sum_words

	.globl literals
	.type literals, %function
literals:				// 64-bit constant + address of a table + double
	ldr x0, =0x1122334455667788
	ldr w1, =0x9abcdef0
	add x0, x0, x1
	ldr d0, =0x4004000000000000
	fcvtzs x1, d0, #1
	add x0, x0, x1
	ret
	.ltorg

	.globl call_back
	.type call_back, %function
call_back:				// calls c_function(x0 + 1), through the PLT or not
	stp x29, x30, [sp, #-16]!
	mov x29, sp
	add x0, x0, #1
	bl c_function
	ldp x29, x30, [sp], #16
	b.al 1f
	brk #1
1:	ret

	.globl tail
	.type tail, %function
tail:	cmp x0, #0
	b.eq c_function			// a conditional branch to another file
	mov x0, #-1
	ret

	.globl get_data
	.type get_data, %function
get_data:
	adrp x1, :got:c_data
	ldr x1, [x1, :got_lo12:c_data]
	ldr w1, [x1]
	adrp x2, local_data
	ldr w2, [x2, :lo12:local_data]
	ldr x3, pointer_distance
	adr x4, pointer_distance
	add x3, x3, x4
	ldr w3, [x3]
	add w0, w1, w2
	add w0, w0, w3
	ret
	.balign 8
pointer_distance:
	.xword local_data + 4 - .

	.globl bump
	.type bump, %function
bump:					// ++thread_local, local-exec or initial-exec
	mrs x1, tpidr_el0
	adrp x2, :gottprel:counter
	ldr x2, [x2, :gottprel_lo12:counter]
	ldr w0, [x1, x2]
	add w0, w0, #1
	str w0, [x1, x2]
	ret

	.globl peek
	.type peek, %function
peek:	mrs x1, tpidr_el0
	add x1, x1, :tprel_hi12:counter
	ldr w0, [x1, :tprel_lo12_nc:counter]
	ret

	.globl zeros
	.type zeros, %function
zeros:	mrs x0, tpidr_el0
	add x0, x0, :tprel_hi12:zeroed
	add x0, x0, :tprel_lo12_nc:zeroed
	ret

	.globl dispatch
	.type dispatch, %function
dispatch:				// a table of byte offsets, as gcc makes them
	adr x1, .Ltable
	ldrb w1, [x1, w0, uxtw]
	adr x2, .Lbase
	add x1, x2, w1, sxtb #2
	br x1
.Lbase:
	.p2align 3
.L0:	mov w0, #10
	ret
.L1:	mov w0, #20
	ret
.L2:	mov w0, #30
	ret
.Ltable:
	.byte (.L0 - .Lbase) / 4
	.byte (.L1 - .Lbase) / 4
	.byte (.L2 - .Lbase) / 4
	.align 2

	.globl vadd
	.type vadd, %function
vadd:					// float a[4] += b[4] * b[1]
	ld1 {v0.4s}, [x0]
	ldr q1, [x1]
	fmla v0.4s, v1.4s, v1.s[1]
	st1 {v0.4s}, [x0]
	ret

	.data
	.balign 4
local_data:
	.word 1000, 10000

	.section .tdata,"awT",@progbits
	.globl counter
	.type counter, %object
	.size counter, 4
	.balign 4
	.skip 8
counter:
	.word 41

	.section .tbss,"awT",@nobits
	.balign 64			// more than .tdata
zeroed:	.skip 64

	.section .note.GNU-stack,"",@progbits
