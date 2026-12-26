// vec_stubs.c - what src/ir_insn.c and the emitters need of type.c, vector.c and
// insn.c. The tests that link this file build no instruction with a text.
#include <stdlib.h>
#include "insn.h"

Type *ty_int;
bool have_vectors;
Type *vector_of(Type *base, int len, char *name) { (void)base; (void)len; (void)name; abort(); }
Insn *new_insn(InsnKind kind, char *text, Type *ret, Node **args, Token *tok) {
  (void)kind; (void)text; (void)ret; (void)args; (void)tok;
  abort();
}
void insn_emit(ObjFile *o, ObjSection *sec, Insn *in, const int *reg, Token *tok) {
  (void)o; (void)sec; (void)in; (void)reg; (void)tok;
  abort();
}
Insn *insn_vex(Insn *in) { return in; }
