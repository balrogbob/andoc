// far_branch.s - conditional branches to a target out of their range (+-1 MiB).
// The linker sends them through the PLT where the target is visible to other
// objects, and must report the range error where it is hidden.
  .text
  .globl cb
  .type cb,%function
cb:
  cmp x0, #0
  b.eq far_target
  mov w0, #1
  ret
  .size cb, .-cb
  .ifndef HIDDEN
  .globl tb
  .type tb,%function
tb:
  tbz x0, #3, far_target
  mov w0, #1
  ret
  .size tb, .-tb
  .else
  .hidden far_target
  .endif
  .section .text.far,"ax",%progbits
  .space 2*1024*1024
  .globl far_target
  .type far_target,%function
far_target:
  mov w0, #2
  ret
