// cg_stubs_arm64.c - the parser and x86_64 backend symbols that the aarch64
// encoder test links against. The encoder test only exercises the aarch64
// encoder and label code, so these are never reached.

#include "insn.h"

File **get_input_files(void) {
  return NULL;
}

Obj *find_global(char *name) {
  (void)name;
  return NULL;
}

void codegen_x86_64(Obj *prog, ObjFile *out) {
  (void)prog;
  (void)out;
  error("codegen_x86_64 is not linked into the aarch64 encoder test");
}

// The optimizing backend is not linked into this test: -O0 only.
int opt_level;
bool opt_dump_ir;
bool opt_fast_math;
bool opt_exe;
int opt_cxx_version;
bool ir_compile_function(Obj *fn, ObjFile *out) {
  (void)fn;
  (void)out;
  return false;
}
void ir_compile_module(Obj *prog, ObjFile *out) {
  (void)prog;
  (void)out;
}
bool ir_handled(Obj *fn) {
  (void)fn;
  return false;
}

// parse.c: exact long double literals; the encoder tests use node->fval.
bool ldouble_literal_bits(Node *node, uint64_t *lo, uint64_t *hi) {
  (void)node; (void)lo; (void)hi;
  return false;
}

bool is_flonum(Type *ty) {
  (void)ty;
  return false;
}

// insn.c
void insn_direct_regs(Insn *in, int *reg) { (void)in; (void)reg; }
void insn_emit(ObjFile *o, ObjSection *sec, Insn *in, const int *reg, Token *tok) {
  (void)o; (void)sec; (void)in; (void)reg; (void)tok;
}
