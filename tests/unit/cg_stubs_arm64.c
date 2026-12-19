// cg_stubs_arm64.c - the parser and x86_64 backend symbols that the aarch64
// encoder test links against. The encoder test only exercises the aarch64
// encoder and label code, so these are never reached.

#include "andoc.h"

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
