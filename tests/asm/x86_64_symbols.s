# Relocations of x86_64: what refers to a section and what to a symbol, modifiers,
# jumps to local, global and weak symbols, GOT and TLS.
.data
.long 1+2==3, 3==1+2, 1|2+4, 1<2, 1&&2, 1||0, !5, 7!2, 1+2*3, -1>>4, -8/3, -8%3, ~1+2, 5<>5, 1==1==1, 8>>1+1, 2&&1+1, 'a, 'b'+1, '\n, 0777, 0b11
.fill 2,8,0x1122334455667788
.fill 2,3,-1
.text
foo: 
.globl g
g: call g
call foo
call ext
call foo2
jmp g
jmp foo2
je foo2
je ext
jmp ext
call .Lz
lea foo2(%rip),%rax
lea .Lz(%rip),%rax
mov foo2@GOTPCREL(%rip),%rax
mov .Lz@GOTPCREL(%rip),%rax
call foo2@PLT
movl $foo2,%eax
movq $.Lz,%rax
mov .Lstr+2(%rip),%eax
mov lstr+2(%rip),%eax
mov lstr(%rip),%eax
mov .Lstr(%rip),%eax
.quad .Lstr, .Lstr+2, foo2, foo2-., 5-3
.long foo2-foo
.globl undefd
.weak weakd
.hidden hidd
.type typd,@function
.section .o,"ax"
foo2: .Lz: nop
.section .rodata.str,"aMS",@progbits,1
lstr:
.Lstr: .string "abcdef"
.section .grp,"aG",@progbits,wmsig,comdat
.weak wmsig
wmsig:
.long 1
abssym=77
.globl abssym2
abssym2=78
.L5=9
