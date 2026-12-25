// ir_arm64_stubs.c - symbols that test_ir_emit_arm64 links against but does
// not exercise: the IR builder and optimizer, the x86_64 emitter, and the
// old backends that codegen_common.c's dispatch refers to.

#include "ir.h"

__attribute__((weak)) bool opt_exe;   // parse.c has it, where that is linked

IrFunc *ir_build(Obj *fn, const char **why) {
  (void)fn;
  (void)why;
  return NULL;
}

void ir_inline(IrFunc *f, IrLookup lookup, int level) {
  (void)f;
  (void)lookup;
  (void)level;
}
void ir_inline_once(IrFunc *f, IrLookup lookup, int level) {
  (void)f;
  (void)lookup;
  (void)level;
}
void ir_tail_recursion(IrFunc *f, int level) {
  (void)f;
  (void)level;
}
void ir_optimize_early(IrFunc *f, int level) {
  (void)f;
  (void)level;
}

void ir_optimize(IrFunc *f, int level) {
  (void)f;
  (void)level;
}

bool ir_emit_x86_64(IrFunc *f, ObjFile *out) {
  (void)f;
  (void)out;
  return false;
}

void codegen_x86_64(Obj *prog, ObjFile *out) {
  (void)prog;
  (void)out;
  error("codegen_x86_64 is not linked into the arm64 IR test");
}

void codegen_arm64(Obj *prog, ObjFile *out) {
  (void)prog;
  (void)out;
  error("codegen_arm64 is not linked into the arm64 IR test");
}
