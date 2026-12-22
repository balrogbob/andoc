// far_branch.s - conditional branch that is out of range (+-1 MiB); the
// linker must report it rather than emit a wrong offset. (To a symbol that
// other modules can replace, the branch would go to the PLT.)
  .text
  .globl cb
  .type cb,%function
cb:
  cmp x0, #0
  b.eq far_target
  mov w0, #1
  ret
  .size cb, .-cb
  .section .text.far,"ax",%progbits
  .space 2*1024*1024
  .globl far_target
  .hidden far_target
  .type far_target,%function
far_target:
  mov w0, #2
  ret
