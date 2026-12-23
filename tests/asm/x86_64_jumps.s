# Short and long jumps to local, global, hidden and weak symbols, with and without
# @PLT, and paddings between them.
.globl g
g: nop
l: jmp g@PLT
jne g@PLT
jmp l@PLT
jne l@PLT
call l@PLT
.weak w
jmp w
w: .hidden h
.globl h
h: jmp h
jmp h@PLT
call h
.globl g2
g2: nop
jmp g2
jne g2
.skip 200
jmp g2
jne g2
jmp k2
.skip 200
jmp k2
.globl k2
k2: call g2
call l2
.skip 200
l2: jmp l2
jne g2+1
# Sizes that depend on each other
je .L24
.L16:
.uleb128 .L18-.L16
.L18:
.skip 122
.p2align 4,,10
jne .L16
.skip 24
.L24: jmp .L30
.p2align 5
.skip 90
.p2align 3
jmp .L18
.L30: ret
