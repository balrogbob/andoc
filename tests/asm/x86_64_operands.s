# Addressing, operand sizes, prefixes and relocations of x86_64 instructions.
mov %ds,%ax
mov %ds,%eax
mov %ds,%rax
mov %ds,(%rax)
movw %ds,(%rax)
mov %ax,%ds
mov %eax,%ds
mov %rax,%ds
mov (%rax),%ds
xchg %eax,%eax
xchg %ax,%ax
xchg %rax,%rax
xchg %eax,%ecx
xchg %ecx,%eax
xchg %ecx,%edx
xchg %r8d,%eax
xchg (%rax),%ecx
rep movsw
rep movsw %gs:(%rsi),(%rdi)
lock xchg %ax,%fs:(%eax)
vmovaps %xmm8,%xmm1
vmovaps %xmm8,%xmm9
vaddps %xmm8,%xmm1,%xmm0
vpand %xmm8,%xmm1,%xmm0
vmovdqu %ymm8,%ymm1
vmovss %xmm8,%xmm1,%xmm2
vmovq %xmm8,%xmm1
movq %xmm8,%xmm1
add $0xffffffff,%eax
add $0xffff,%ax
add $0xffffffffffffffff,%rax
add $128,%eax
add $1,%al
add $1000,%eax
add $1000,%rax
mov $1,%rax
mov $0x80000000,%rax
mov $0xffffffff80000000,%rax
movabs $1,%rax
mov $-1,%eax
mov $-1,%al
mov foo,%eax
mov 0x1000,%eax
movabs 0x1000,%eax
mov 0x123456789abc,%eax
movabs %al,foo
mov 0xfffffffffffffff8(%rax),%eax
mov 0xfffffff8(%eax),%ebx
mov foo(%eax),%ebx
mov (,%rax,8),%ecx
mov (,%rax,1),%ecx
mov (%rbp),%ecx
mov (%r13),%ecx
mov (%rsp),%ecx
mov (%r12,%rbp,2),%ecx
mov 1f(%rip),%ecx
movl $1,foo(%rip)
movb $1,foo(%rip)
1:
push $1
push $1000
push $foo
pushw $1
pushw $1000
push %ax
push (%rax)
pushw (%rax)
push %fs
imul $3,%eax
imul $1000,%eax,%ebx
imul $foo,%eax,%ebx
test %eax,(%rax)
test (%rax),%eax
test %ecx,%edx
shl $1,%eax
shl %eax
shl %cl,%eax
shld %eax,%ebx
fsubp
fsubrp %st,%st(3)
fsub %st,%st(3)
fsub %st(3),%st
fsubl (%rax)
fadd
fadds (%rax)
fxch
enter $16,$1
cmpxchg16b (%rax)
movd %rax,%xmm1
movq %rax,%xmm1
movq %xmm1,%rax
movq (%rax),%xmm1
pextrw $1,%xmm1,%eax
pextrw $1,%xmm1,(%rax)
pinsrw $1,%eax,%xmm1
cvtsi2sd %eax,%xmm1
cvtsi2sdq (%rax),%xmm1
crc32b %al,%ebx
crc32b %al,%rbx
crc32q %rax,%rbx
crc32w %ax,%ebx
xlat
in $1,%al
in %dx,%eax
in (%dx),%eax
outb %al,$3
call *foo(%rip)
call *foo@GOTPCREL(%rip)
jmp *foo@GOTPCREL(%rip)
add foo@GOTPCREL(%rip),%eax
addq foo@GOTPCREL(%rip),%r9
addb foo@GOTPCREL(%rip),%r9b
test %rax,foo@GOTPCREL(%rip)
lea foo@GOTPCREL(%rip),%rax
mov foo@GOTPCREL(%rip),%ax
movq foo@GOTPCREL(%rip),%xmm0
mov foo@tpoff(%rax),%eax
mov $foo@tpoff,%rax
mov foo@gottpoff(%rip),%eax
lea foo@tlsgd(%rip),%rdi
lea foo@tlsld(%rip),%rdi
lea foo@tlsdesc(%rip),%rdi
call *foo@tlscall(%rax)
mov %fs:0,%rax
mov %fs:foo@tpoff,%rax
#%rax
movabs $foo@gotoff,%rax
movabs $_GLOBAL_OFFSET_TABLE_-1b,%rax
lea _GLOBAL_OFFSET_TABLE_(%rip),%rbx
mov $foo@size,%eax
mov $foo@size,%rax
.long foo@tpoff,foo@got,foo@gotpcrel,foo@plt,foo@size,foo@dtpoff
.quad foo@tpoff,foo@gotoff,foo@dtpoff,foo@size
jmp 0x1234
call 0x1234
ret $8
jmp *%rax
notrack jmp *%rax
bnd jmp foo
bnd jmp 1b
data16 addr32 rex.w nop
3: loop 3b
jrcxz 3b
jecxz 3b
nop
nopw (%rax)
nopl 0x0(%rax,%rax,1)
cs nopw 0x0(%rax,%rax,1)
bsf %eax,%ebx
movzbl %al,%eax
movzwq %ax,%rax
movsbl (%rax),%eax
movslq %eax,%rax
movsx %al,%ax
movzb %al,%eax
sysretq
iretq
lretq
cmpxchg %eax,(%rdx)
