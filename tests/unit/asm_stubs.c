// asm_stubs.c - no assembler for the unit tests that have no asm statements.
#include "../../src/asm.h"

const AsmTarget asm_x86_64, asm_arm64;

Asm *asm_of(ObjFile *obj) {
  (void)obj;
  return NULL;
}

bool asm_used(ObjFile *obj) {
  (void)obj;
  return false;
}

void asm_text(Asm *as, char *text, AsmWhere where) {
  (void)as;
  error("asm_stubs.c: %s", text);
  (void)where;
}

void asm_statement(Asm *as, ObjSection *sec, char *text, AsmWhere where, AsmLabels *labels) {
  (void)sec;
  (void)labels;
  asm_text(as, text, where);
}

void asm_finish(Asm *as) { (void)as; }

// Defined in src/cxx_*.c, which only some of the tests have.
__attribute__((weak)) int opt_cxx_version;
__attribute__((weak)) bool opt_exceptions, opt_non_call_exceptions;
__attribute__((weak)) bool arm64_ret_indirect(Type *ty) { return ty->size > 16; }
