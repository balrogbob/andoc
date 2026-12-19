// elf_stubs.c - test-only definitions of the symbols util.c needs from the
// rest of the compiler (the unit tests link util.c without the front end).
#include "andoc.h"

File **get_input_files(void) {
  return NULL;
}
