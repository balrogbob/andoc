// ir_stubs_x86_64.c - stand-ins for the front end and the other backends, so
// src/ir.c, src/ir_emit_x86_64.c and src/codegen_common.c link into the x86_64
// emitter unit test. The test builds its IR by hand and never calls ir_build,
// ir_optimize or the codegen entry points.
#include "ir.h"

int opt_level;
bool opt_dump_ir;
bool opt_fast_math;
bool opt_exe;
int opt_cxx_version;

Obj *find_global(char *name) {
  (void)name;
  return NULL;
}

File **get_input_files(void) {
  return NULL;
}

IrFunc *ir_build(Obj *fn, const char **why) {
  (void)fn;
  (void)why;
  error("ir_build is not linked into the x86_64 emitter unit test");
}

void ir_inline(IrFunc *f, IrLookup lookup, int level) {
  (void)f;
  (void)lookup;
  (void)level;
}
bool ir_never_inlined(IrFunc *f) {
  return false;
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
  error("ir_optimize is not linked into the x86_64 emitter unit test");
}

bool ir_emit_arm64(IrFunc *f, ObjFile *out) {
  (void)f;
  (void)out;
  error("ir_emit_arm64 is not linked into the x86_64 emitter unit test");
}

void codegen_x86_64(Obj *prog, ObjFile *out) {
  (void)prog;
  (void)out;
  error("codegen_x86_64 is not linked into the x86_64 emitter unit test");
}

void codegen_arm64(Obj *prog, ObjFile *out) {
  (void)prog;
  (void)out;
  error("codegen_arm64 is not linked into the x86_64 emitter unit test");
}
